// SPDX-License-Identifier: GPL-3.0-or-later
// #1467 (API-009a-2) rig: the real Program brings a disposable file store to the current head
// (the head the program verifies, never a literal) and its production entry starts the real
// Serving composition: production Host, shipping transport over loopback, real SQL. With
// `edge`, the trusted facts are the SESSION-003 rig's synthetic reference facts (identities 1);
// requests then carry that rig's edge vector. Expected values come from the specification,
// the contracts and the rulings 1306.4/1467.3 (case-table-map.md), never from the program.
// One process per row: the native profile and the Drogon application install once.
#pragma once
#include "../session_003/fixture.hpp"
#include "identity_console.hpp"
#include "program/host.hpp"

#include <QDateTime>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <sstream>

namespace api009ahost {
using namespace session003;
namespace pg = subathon::server::program;
namespace sd = subathon::server::detail;
using pg::Serve;
using pg::Status;

constexpr auto setup_path = "/api/v1/owner-setup"sv, login_path = "/api/v1/login"sv;
constexpr auto password = "aaaaaaaa"sv; // IE U3: at least 8 characters

// One POST with a JSON body on the SESSION-003 request head (edge vector unless `edge` false).
inline std::string post(std::string_view target, std::string_view body, bool edge = true) {
    return request("POST", target,
                   "Content-Type: application/json\r\nContent-Length: " +
                       std::to_string(body.size()) + "\r\n",
                   edge) +
           std::string(body);
}
inline std::string setup_body(std::string_view code, std::string_view user) {
    return R"({"setup_code":")" + std::string(code) + R"(","username":")" + std::string(user) +
           R"(","password":")" + std::string(password) + R"("})";
}
inline std::string login_body() {
    return R"({"username":"streamer","password":")" + std::string(password) + R"("})";
}
inline std::string status_line(const Exchange &e) { return e.bytes.substr(0, e.bytes.find('\r')); }
inline std::string payload(const Exchange &e) {
    const auto at = e.bytes.find("\r\n\r\n");
    return at == std::string::npos ? std::string() : e.bytes.substr(at + 4);
}
// sqlite-permission-graph-v1 l.107: the head revision, U64 big-endian.
inline QByteArray be(std::uint64_t n) {
    QByteArray out(8, '\0');
    for (int i = 7; i >= 0; --i, n >>= 8)
        out[i] = char(n & 0xff);
    return out;
}

// Every Qt message of the process, for the named log lines of the composition.
inline std::vector<std::string> &messages() {
    static std::vector<std::string> all;
    return all;
}
inline bool logged(std::string_view prefix) {
    for (const auto &m : messages())
        if (m.rfind(prefix, 0) == 0)
            return true;
    return false;
}

struct Stack {
    QTemporaryDir dir;
    QString db = dir.filePath("store"), run = dir.filePath("run");
    SystemReferenceClockSampler sampler;
    OsReferenceEntropy entropy;
    sd::QtLiveScheduler scheduler;
    std::unique_ptr<pg::Program> program;
    std::unique_ptr<pg::Serving> serving;
    std::optional<pg::Startup> startup;
    std::optional<std::pair<Serve, std::string>> served;
    bool active_at_ready = false, stopped = false;

    Stack() {
        require(dir.isValid() && QDir().mkpath(run), "FIXTURE: disposable directories");
        static const bool installed = [] {
            static const auto previous = qInstallMessageHandler(nullptr);
            qInstallMessageHandler([](QtMsgType t, const QMessageLogContext &c, const QString &m) {
                messages().push_back(m.toStdString());
                if (previous)
                    previous(t, c, m);
            });
            return true;
        }();
        (void)installed;
    }
    QStringList arguments() const {
        return {"--configuration",     API_009A_SAMPLE,
                "--database",          db,
                "--installation",      "I",
                "--runtime-directory", run};
    }
    pg::Deployment deployment(bool edge) const {
        pg::Deployment d;
        d.listeners.scratch_parent = QDir(dir.path()).canonicalPath().toStdString();
        d.origin = std::string(origin);
        if (edge)
            d.edge = pg::EdgeDeployment{reference_facts(), admitted(), {1, 1, 1}};
        return d;
    }
    // The production entry: the writer gets the Host's limits plus a background reserve of 8.
    void launch(pg::Deployment d) {
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        program = std::make_unique<pg::Program>(sampler, entropy, scheduler);
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            arguments(), limits,
            [this](const pg::Program::Bound &bound, std::function<void(bool)> proceed) {
                serving->start(bound, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            },
            [this](pg::Startup s) {
                active_at_ready = serving->host() && serving->host()->inspect().storage_active;
                startup = std::move(s);
            });
        require(QTest::qWaitFor([this] { return startup.has_value(); }, 60000),
                "FIXTURE: startup completion");
    }
    bool ready() const { return startup && startup->status == Status::ready; }
    std::uint16_t port() const {
        const auto e = serving ? serving->endpoints() : std::nullopt;
        return e ? e->http_port : 0;
    }
    Exchange send(std::string_view text) { return round_trip(port(), text); }
    // Serving's ordered stop when it serves, else the program's own.
    bool stop() {
        if (stopped)
            return true;
        stopped = true;
        auto done = std::make_shared<bool>(false);
        if (ready())
            serving->stop([done] { *done = true; });
        else if (program)
            program->stop([done] { *done = true; });
        else
            return true;
        return QTest::qWaitFor([done] { return *done; }, 30000);
    }
    ~Stack() {
        if (!stop())
            std::_Exit(90); // fixture: no fabricated shutdown
        QSqlDatabase::removeDatabase("api009ahost");
    }

    // A side connection for seeding and reading back (never the product's writer).
    QSqlDatabase sql() {
        auto c = QSqlDatabase::contains("api009ahost")
                     ? QSqlDatabase::database("api009ahost")
                     : QSqlDatabase::addDatabase("QSQLITE", "api009ahost");
        c.setDatabaseName(db);
        c.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
        require(c.isOpen() || c.open(), "FIXTURE: side connection");
        return c;
    }
    QVariant value(const QString &statement) {
        QSqlQuery q(sql());
        require(q.exec(statement), "FIXTURE: readback");
        return q.next() ? q.value(0) : QVariant();
    }
    qint64 count(const QString &from) { return value("SELECT count(*) FROM " + from).toLongLong(); }
    void exec(const QString &statement) {
        QSqlQuery q(sql());
        require(q.exec(statement), "FIXTURE: seed");
    }
    // Row count of every table plus the permission head: "no state effect" compares two.
    std::map<QString, qint64> snapshot() {
        std::map<QString, qint64> out;
        QSqlQuery q(sql());
        require(q.exec("SELECT name FROM sqlite_master WHERE type='table'"), "FIXTURE: tables");
        while (q.next())
            out[q.value(0).toString()] = count(q.value(0).toString());
        out["head"] = qHash(value("SELECT revision FROM subathon_permission_head").toByteArray());
        return out;
    }
    QByteArray head() {
        return value("SELECT revision FROM subathon_permission_head").toByteArray();
    }
    qint64 audit(std::string_view category) {
        return count("subathon_identity_security_audit WHERE category='" +
                     QString::fromLatin1(category.data(), qsizetype(category.size())) + "'");
    }
    // Queued after everything already on the writer: FIFO makes it a barrier for earlier work.
    std::optional<qint64> through_writer(const QString &statement) {
        auto out = std::make_shared<std::optional<qint64>>();
        auto done = std::make_shared<bool>(false);
        const auto admitted = program->enqueue(
            [statement](SqliteWorkContext context) -> QVariant {
                auto s = context.begin();
                const auto rows = s.execute({statement, {}});
                s.commit();
                return rows.value(0).value(0);
            },
            [out, done](SqliteWorkResult r) {
                if (r.transaction == TransactionOutcome::committed && r.value)
                    *out = r.value->toLongLong();
                *done = true;
            });
        if (admitted != StorageError::none || !QTest::qWaitFor([done] { return *done; }, 10000))
            return std::nullopt;
        return *out;
    }

    // C8: the CLI client against the composed console socket, outside the Qt thread.
    std::pair<int, std::string> console() {
        std::ostringstream out;
        std::atomic<int> code{-100};
        std::thread client([&] {
            code = subathon::server::identity::run_console_client(
                QDir(run).filePath(pg::console_socket_name), out);
        });
        (void)QTest::qWaitFor([&] { return code != -100; }, 20000);
        client.join();
        return {code, out.str()};
    }
    static std::string code_of(const std::string &console_output) {
        const auto m = QRegularExpression("^setup code: ([0-9A-HJKMNP-TV-Z]{26})\n")
                           .match(QString::fromStdString(console_output));
        return m.hasMatch() ? m.captured(1).toStdString() : std::string();
    }
    // M4 then M1 through the composition: true on the 200 of owner setup.
    bool enroll() {
        const auto code = code_of(console().second);
        return !code.empty() && status_line(send(post(setup_path, setup_body(code, "streamer")))) ==
                                    "HTTP/1.1 200 OK";
    }
    Exchange login() { return send(post(login_path, login_body())); }
};
} // namespace api009ahost
