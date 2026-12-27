// SPDX-License-Identifier: GPL-3.0-or-later
// #1306. One disposable store and one immutable configuration across both lifetimes.
// Operator identity mappings are simulated as in #1497. All requests use fresh connections.
#pragma once
#include "timer_fixture.hpp"
#include <QNetworkProxy>
#include <QProcess>
#include <QSqlError>
#include <QSqlRecord>
#include <QTcpServer>
#include <functional>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace assembly {
using namespace api009a3host;
constexpr auto logoutPath = "/api/v1/logout"sv;

struct Child {
    QProcess process;
    ~Child() {
        if (process.state() != QProcess::NotRunning) {
            process.kill();
            if (!process.waitForFinished(5000))
                std::_Exit(90);
        }
    }
    bool exited(int ms) {
        return process.waitForFinished(ms) && process.exitStatus() == QProcess::NormalExit;
    }
};

// How the server ended one exchange (#1694): the fixed 503, no byte or another reply, and
// whether it closed within half of the transport's request limit of 5 s.
const QString refused_at_once = "503, closed at once", closed_at_once = "no byte, closed at once";
inline QString ending(const Exchange &e, qint64 ms) {
    return (e.bytes.empty()          ? QString("no byte")
            : e.bytes == unavailable ? QString("503")
                                     : QString::fromStdString(status_line(e))) +
           (e.closed && ms < 2500 ? ", closed at once" : ", not closed at once");
}

// Keeps the writer's queue full, or at `most` works, because every completion refills it. The
// queued callbacks share its state, so it may end before the rig has drained the writer.
class Filler {
    struct State {
        pg::Program &program;
        qsizetype pending = 0, most = 0;
    };
    std::shared_ptr<State> state;
    static void refill(const std::shared_ptr<State> &s) {
        while (s->pending < s->most && s->program.enqueue(
                                           [](SqliteWorkContext context) {
                                               context.begin().rollback();
                                               return QVariant{};
                                           },
                                           [s](SqliteWorkResult) {
                                               --s->pending;
                                               refill(s);
                                           }) == StorageError::none)
            ++s->pending;
    }

  public:
    explicit Filler(pg::Program &program) : state(new State{program}) {}
    ~Filler() { stop(); }
    qsizetype fill(qsizetype most = 1000) {
        state->most = most;
        refill(state);
        return state->pending;
    }
    void stop() { state->most = 0; }
    bool drain() {
        stop();
        return QTest::qWaitFor([&] { return state->pending == 0; }, 10000);
    }
};

struct AssemblyRig : TimerStack {
    AssemblyRig() {
        require(QFile::setPermissions(run, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                               QFileDevice::ExeOwner),
                "private runtime directory");
    }
    QString file = dir.filePath("config.json");
    QByteArray config;
    quint16 endpoint = 0;
    unsigned launchIndex = 0;
    Child server;
    QByteArray diagnostics;
    const QJsonObject credentials{{"username", QString(8, 'u')}, {"password", QString(12, 'p')}};

    // Select both providers so that even a refusal is a post-clock-entry readiness signal.
    void configure() {
        QFile sample(API_009A_SAMPLE);
        require(sample.open(QIODevice::ReadOnly), "sample");
        auto root = QJsonDocument::fromJson(sample.readAll()).object();
        auto providers = root["providers"].toObject();
        providers["twitch"] = QJsonObject{{"installation_callback_url", "https://example.test/cb"}};
        auto se = providers["streamelements"].toObject();
        se["channel_id"] = "room-1";
        providers["streamelements"] = se;
        root["providers"] = providers;
        auto timer = root["timer"].toObject();
        timer["initial_main_ms"] = 80000;
        root["timer"] = timer;
        auto rules = root["rules"].toObject();
        auto rule = rules["definitions"].toArray().first().toObject();
        rule["triggers"] = QJsonArray{
            QJsonDocument::fromJson(
                R"({"kind":"gift_bundle","condition":[{"count":{"field":"gift_count","op":"equal","value":3}}]})")
                .object()};
        auto action = rule["actions"].toArray().first().toObject();
        auto delta = action["delta"].toObject();
        delta["fixed"] = "5000";
        action["delta"] = delta;
        rule["actions"] = QJsonArray{action};
        rules["definitions"] = QJsonArray{rule};
        root["rules"] = rules;
        config = QJsonDocument(root).toJson();
        writeOnce(file, config);
    }
    static void writeOnce(const QString &path, const QByteArray &bytes) {
        QFile out(path);
        require(out.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                    out.write(bytes) == bytes.size() && out.flush() &&
                    out.setPermissions(QFileDevice::ReadOwner),
                "private input");
    }
    QStringList launchArgs() const {
        auto args = arguments();
        args[1] = file;
        return args;
    }
    // A protected deployment record for this port and public address, in a file of its own.
    QString record(quint16 port, const QByteArray &authority = "timer.example") {
        const auto path = dir.filePath("deployment-" + QString::number(++launchIndex));
        writeOnce(path,
                  "version=1\ninstallation_ref=49\ninstallation=101\nauthority=" + authority +
                      "\nupstream=127.0.0.1:" + QByteArray::number(port) +
                      "\npeer=127.0.0.1\nfoundation=202\nnative_abi=303\nnative_artifact=404\n"
                      "artifact_sha256=" SESSION_003_ARTIFACT_SHA256
                      "\nprofile=505\nprofile_sha256=" SESSION_003_PROFILE_SHA256
                      "\nedge_artifact=606\nedge_config=707\nforwarding_grammar=808\n"
                      "logging=909\nisolation=1001\nnormalization=1102\nconfiguration="
                      "synthetic-launch\n");
        return path;
    }
    bool boot(bool deployed = true, const QString &key = {},
              const std::function<bool()> &ready = {}) {
        QFile input(file);
        if (!input.open(QIODevice::ReadOnly) || input.readAll() != config)
            return false;
        auto args = launchArgs();
        if (deployed) {
            QTcpServer candidate;
            candidate.setProxy(QNetworkProxy::NoProxy);
            if (!candidate.listen(QHostAddress::LocalHost, 0))
                return false;
            endpoint = candidate.serverPort();
            args << "--deployment" << record(endpoint);
        }
        if (!key.isEmpty())
            args << "--credential-key" << key;
        auto &p = server.process;
        diagnostics.clear();
        p.start(API_009A_HOST_SERVER, args);
        if (!p.waitForStarted(5000) ||
            !QTest::qWaitFor(
                [&] {
                    diagnostics += p.readAllStandardError();
                    if (ready)
                        return ready();
                    return (diagnostics.contains("providers.unavailable") &&
                            diagnostics.endsWith('\n')) ||
                           p.state() == QProcess::NotRunning;
                },
                60000) ||
            p.state() != QProcess::Running)
            return false;
        auto m = QRegularExpression("(?m)^listening 127\\.0\\.0\\.1:(\\d+)$")
                     .match(QString::fromUtf8(diagnostics));
        const auto actual = m.captured(1).toUShort();
        if (!actual || (deployed && actual != endpoint))
            return false;
        endpoint = actual;
        return true;
    }
    bool shutdown() {
        server.process.terminate();
        return server.exited(30000) && server.process.exitCode() == 0;
    }
    ~AssemblyRig() {
        if (server.process.state() == QProcess::Running)
            (void)shutdown();
    }

    struct Reply {
        int status;
        std::string output;
        bool quiet;
    };
    Reply issue() {
        Child cli;
        auto &p = cli.process;
        p.setWorkingDirectory(run);
        p.start(API_009A_HOST_SERVER, {"issue-setup-code", "--runtime-directory", run});
        // Hold stdin open without sending anything. Reading a password would block.
        require(p.waitForStarted(5000) && cli.exited(40000), "CLI normal exit");
        const auto error = p.readAllStandardError();
        if (error.contains("Expected --configuration"))
            qInfo("CLI received server argument rejection");
        return {p.exitCode(), p.readAllStandardOutput().toStdString(), error.isEmpty()};
    }
    Exchange wire(std::string_view text) { return round_trip(endpoint ? endpoint : port(), text); }
    // One timed exchange; its reply also goes to `replies`.
    QString ending(std::string_view text, std::vector<std::string> *replies = nullptr) {
        QElapsedTimer clock;
        clock.start();
        const auto e = wire(text);
        if (replies)
            replies->push_back(e.bytes);
        return assembly::ending(e, clock.elapsed());
    }
    void lose_next_commit() {
        using namespace subathon::server::testing;
        require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *writer, WorkControlFault::lose_next_commit_ack) == StorageError::none,
                "FIXTURE: lost acknowledgement");
    }
    std::string loginRequest() const {
        return post(login_path,
                    QJsonDocument(credentials).toJson(QJsonDocument::Compact).toStdString());
    }
    bool enrollCode(const std::string &code) {
        if (code.empty())
            return false;
        auto fields = credentials;
        fields["setup_code"] = QString::fromStdString(code);
        auto e = wire(
            post(setup_path, QJsonDocument(fields).toJson(QJsonDocument::Compact).toStdString()));
        return status_line(e) == "HTTP/1.1 200 OK" &&
               QRegularExpression(
                   R"(^\{"recovery_codes":\[("[0-9A-HJKMNP-TV-Z]{26}",){7}"[0-9A-HJKMNP-TV-Z]{26}"\]\}$)")
                   .match(QString::fromStdString(payload(e)))
                   .hasMatch() &&
               !QByteArray::fromStdString(e.bytes).toLower().contains("set-cookie:") &&
               count("subathon_account_sessions") == 0 && audit("initial_owner_enrolled") == 1;
    }
    bool libraryOwner() {
        auto [rc, out] = console();
        return rc == 0 && enrollCode(code_of(out));
    }
    bool signIn() {
        auto e = wire(loginRequest());
        auto m = QRegularExpression(R"re(^\{"session_token":"([0-9a-f]{64})"\}$)re")
                     .match(QString::fromStdString(payload(e)));
        if (status_line(e) != "HTTP/1.1 200 OK" || !m.hasMatch())
            return false;
        token = m.captured(1).toStdString();
        return QTest::qWaitFor([&] { return audit("owner_permissions_provisioned") == 1; }, 5000);
    }
    bool startTimer() {
        return wire(post_json(start_path, start_body, auth())).bytes ==
               ok_reply(R"({"disposition":"started"})");
    }
    bool manual(bool on, const char *operation) {
        const auto body = std::string(R"({"operation_id":")") + operation + R"(","paused":)" +
                          (on ? "true}" : "false}");
        return wire(post_json(pause_path, body, auth())).bytes ==
               ok_reply(R"({"disposition":"applied"})");
    }
    std::string logout(std::string_view lines) {
        auto reply = wire(post_json(logoutPath, "{}", lines));
        if (reply.bytes == fixed_400)
            qInfo("Logout received the no-route 400");
        return reply.bytes;
    }
    // TL L02/L04. UTC may change across observations, including a frozen restart.
    qint64 mainTime(bool paused) {
        auto e = wire(get(auth()));
        auto body = QJsonDocument::fromJson(QByteArray::fromStdString(payload(e))).object();
        bool valid = false;
        const auto ms = body["main_ms"].toString().toLongLong(&valid);
        return status_line(e) == "HTTP/1.1 200 OK" && valid && body["lifecycle"] == "active" &&
                       body["phase"] == "main" && body["grace_ms"] == "120000" &&
                       body["awaiting_confirmation"] == false &&
                       body["observed_utc_ms"].isString() && body["pause_reasons"].isArray() &&
                       body["pause_reasons"].toArray() ==
                           (paused ? QJsonArray{"manual"} : QJsonArray{})
                   ? ms
                   : -1;
    }
    QList<QVariantList> image(const QString &table) {
        QSqlQuery query(sql());
        require(query.exec("SELECT * FROM " + table), "read durable image");
        QList<QVariantList> rows;
        while (query.next()) {
            QVariantList row;
            for (int i = 0; i < query.record().count(); ++i)
                row.append(query.value(i));
            rows.append(row);
        }
        require(query.lastError().type() == QSqlError::NoError, "read durable image to its end");
        return rows;
    }
    auto control() {
        return image("subathon_identity_enrollment_control ORDER BY installation_ref");
    }
    auto history() {
        return image("subathon_identity_security_audit ORDER BY installation_ref,ordinal");
    }
    void closeReader() {
        if (QSqlDatabase::contains("api009ahost"))
            QSqlDatabase::database("api009ahost").close();
    }
};
} // namespace assembly
