// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_009a/start_fixture.hpp"
#include "../support/credential_key_fixture.hpp"
#include "../twitch_001/flows.hpp"
#include "fixture.hpp"
#include "program/intake.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QUrlQuery>
#include <iostream>
#include <sys/stat.h>
#include <unistd.h>

using namespace api009ahost;
namespace {
namespace ws = subathon::server::websocket_client;
namespace tt = twitch_test;
using namespace subathon::server;
const std::string first(24, 'x'), second(24, 'y'), secret(20, 'z'), code(12, 'q');
const QString callback = "https://example.test/callback";

bool clean(const std::string &text) {
    for (auto &value : {first, second, secret, code})
        if (text.find(value) != std::string::npos)
            return false;
    return true;
}
bool ownerSocket(const QString &path) {
    struct stat st{};
    return ::lstat(QFile::encodeName(path).constData(), &st) == 0 && S_ISSOCK(st.st_mode) &&
           st.st_uid == ::geteuid() && !(st.st_mode & 0077);
}

struct ConsoleStack : Stack {
    api009a3::StartRig clock;
    QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
    tt::Harness script;
    std::unique_ptr<pg::ProviderConsoles> consoles;
    QStringList args = arguments();
    std::atomic<bool> offWriter{true};
    std::atomic<int> calls{};
    std::function<void(ws::Event)> sink;
    std::vector<char> effects;
    std::uint64_t active{};
    int subscriptions{};
    bool valid = true;
    struct Socket : ws::Port {
        ConsoleStack &r;
        explicit Socket(ConsoleStack &stack) : r(stack) {}
        void execute(const ws::Command &command) override {
            if (auto open = std::get_if<ws::Open>(&command)) {
                r.valid &= r.program->providers().is_open() &&
                           open->url == streamelements_astro_session::endpoint &&
                           r.count("subathon_intake_sources WHERE cut IS NOT NULL") == 1;
                r.active = open->id;
                r.effects.push_back('O');
            } else if (std::holds_alternative<ws::Close>(command)) {
                r.effects.push_back('C');
            } else if (auto sent = std::get_if<ws::Send>(&command)) {
                auto data = QJsonDocument::fromJson(QByteArray::fromStdString(sent->text))
                                .object()["data"]
                                .toObject();
                r.valid &=
                    data["token"].toString().toStdString() == (r.subscriptions++ ? second : first);
            }
        }
    };

    // No edge. Prepare the actual installation, owner and T5 before Host
    // activation. The seeded session drives TimerPorts directly for W1.
    void boot(bool both, bool missing = false) {
        require(keys.isValid(), "private key directory");
        auto path = QFile::encodeName(keys.filePath("synthetic"));
        if (!missing) {
            credential_test_support::KeyFixture::write(path);
            require(std::holds_alternative<CredentialKey>(
                        credential_test_support::provision_path(path)),
                    "synthetic key provisioned");
        }
        clock.db = db;
        clock.bytes = api009a3::edit(clock.bytes, R"("revision": 1)", R"("revision": 2)");
        clock.bytes = api009a3::edit(clock.bytes, R"("streamelements": {)",
                                     R"("streamelements": {"channel_id":"room-1",)");
        if (both)
            clock.bytes = api009a3::edit(
                clock.bytes, R"("providers": {)",
                R"("providers": {"twitch":{"installation_callback_url":"https://example.test/callback"},)");
        clock.prepare();
        args[1] = clock.file;
        auto d = deployment(false);
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        limits.statements_per_batch = 4096;
        limits.result_rows = 8192;
        limits.bound_value_bytes = limits.result_value_bytes = 33554432;
        program = std::make_unique<pg::Program>(clock, clock, clock);
        serving = std::make_unique<pg::Serving>(std::move(d));
        auto writerThread = QThread::currentThread();
        script.http.on_exchange = [this, writerThread](const auto &) {
            if (QThread::currentThread() == writerThread)
                offWriter = false;
            ++calls;
        };
        script.http.reply(tt::Endpoint::token, 200, R"({"access_token":"app-1"})");
        script.http.reply(
            tt::Endpoint::validate, 200,
            R"({"client_id":"cid-A","login":null,"scopes":[],"user_id":null,"expires_in":5011271})");
        tt::link_ok(script, "1001", R"(["bits:read","channel:read:subscriptions"])");
        program->start(
            args, limits,
            [this](const pg::Program::Bound &bound, auto proceed) {
                clock.writer = &bound.writer;
                pg::ProviderIO io{[this](auto receive) {
                                      sink = std::move(receive);
                                      return std::make_unique<Socket>(*this);
                                  },
                                  script.http, [] { return twitch_eventsub_session::Now{0, 1000}; },
                                  [](auto, auto) {}};
                consoles = std::make_unique<pg::ProviderConsoles>(
                    bound, io, rule_chain_state::ChainStoreLimits{});
                serving->start(bound, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            },
            [this](auto status) { startup = std::move(status); });
        require(QTest::qWaitFor([&] { return startup.has_value(); }, 60000) && ready() &&
                    serving->host()->inspect().storage_active && port() &&
                    through_writer("SELECT 1") == 1 && !program->providers().is_open(),
                "active no-edge Host before setup");
        args << "--credential-key" << QFile::decodeName(path);
    }
    pg::ConsoleReport listen() {
        std::optional<pg::ConsoleReport> result;
        consoles->listen(args, [&](auto r) { result = r; });
        require(QTest::qWaitFor([&] { return result.has_value(); }, 10000), "listen completion");
        return *result;
    }
    bool start() {
        pg::TimerPorts ports(*program, api009a3::StartRig::lookup('A'), clock.session_clock);
        timer_lifecycle::Dispatcher dispatcher(true, ports);
        std::optional<api_negotiation::Reply> reply;
        bool done = false;
        dispatcher.execute(static_cast<std::uint32_t>(timer_lifecycle::Route::start),
                           std::as_bytes(std::span(api009a3::start_01)), [&](auto value) {
                               reply = std::move(value);
                               done = true;
                           });
        return QTest::qWaitFor([&] { return done; }, 10000) && reply &&
               reply->body == R"({"disposition":"started"})" &&
               QTest::qWaitFor([&] { return !effects.empty(); }, 10000);
    }
    // Only the command name and runtime directory enter the argument list.
    // Spawn the client entry below with an explicit environment, isolated
    // stdin and captured output. Keep the writer event loop running.
    std::string client(QString name, const std::string &input = {}, int expected = 0) {
        const QStringList command{name, "--runtime-directory", run};
        QProcess process;
        QProcessEnvironment environment;
        for (auto key : {"LD_LIBRARY_PATH", "TMPDIR"})
            environment.insert(key, qEnvironmentVariable(key));
        process.setProcessEnvironment(environment);
        process.start(QCoreApplication::applicationFilePath(), command);
        if (!process.waitForStarted(5000))
            return {};
        auto sent = process.write(input.data(), qint64(input.size()));
        process.closeWriteChannel();
        bool returned =
            QTest::qWaitFor([&] { return process.state() == QProcess::NotRunning; }, 30000);
        auto out = process.readAllStandardOutput().toStdString();
        valid &= sent == qint64(input.size()) && returned && process.exitCode() == expected &&
                 process.exitStatus() == QProcess::NormalExit &&
                 clean(command.join(' ').toStdString()) &&
                 clean(environment.toStringList().join(' ').toStdString()) && clean(out) &&
                 clean(process.readAllStandardError().toStdString()) &&
                 std::ranges::all_of(messages(), clean);
        return valid ? out : std::string();
    }
    bool subscribe() {
        if (!sink)
            return false;
        auto before = subscriptions;
        sink(ws::Opened{active});
        sink(ws::Text{active, R"({"type":"welcome"})"});
        return valid && subscriptions == before + 1;
    }
    ~ConsoleStack() {
        if (consoles) {
            bool drained = false;
            consoles->stop([&] { drained = true; });
            if (!QTest::qWaitFor([&] { return drained; }, 30000))
                std::_Exit(90);
            consoles.reset();
        }
        if (!stop())
            std::_Exit(90);
        serving.reset();
        program.reset();
    }
};
} // namespace

class ConsoleTests final : public QObject {
    Q_OBJECT
  private slots:
    void D05a_twitch() {
        ConsoleStack r;
        r.boot(true);
        QVERIFY(r.listen().state == pg::IntakeState::admitted);
        for (auto name : {"twitch.sock", "streamelements.sock", "identity-console.sock"})
            QVERIFY(ownerSocket(QDir(r.run).filePath(name)));
        QVERIFY(r.client("twitch-application", "cid-A\n" + secret + "\n") == "validated\n");
        auto line = r.client("twitch-link");
        QVERIFY(line.starts_with("authorize: ") && line.ends_with('\n'));
        QUrlQuery query(QUrl(QString::fromStdString(line.substr(11, line.size() - 12))));
        auto state = query.queryItemValue("state");
        QVERIFY(!state.isEmpty() &&
                query.queryItemValue("redirect_uri", QUrl::FullyDecoded) == callback);
        QVERIFY(r.client("twitch-complete", callback.toStdString() + "?code=" + code + "&state=" +
                                                state.toStdString() + "\n") == "linked: caster\n");
        QVERIFY(r.client("twitch-status").find("broadcaster: healthy\nlogin: caster\n") !=
                std::string::npos);
        QVERIFY(r.valid && r.calls >= 4 && r.offWriter && r.effects.empty());
        QCOMPARE(r.through_writer("SELECT count(*) FROM subathon_twitch_management_audit"),
                 std::optional<qint64>(2));
        QVERIFY(r.through_writer("SELECT count(*) FROM subathon_provider_credentials") >= 2);
    }
    void D05b_missing_key() {
        ConsoleStack r;
        r.boot(true, true);
        auto before = r.snapshot();
        auto result = r.listen();
        QVERIFY(result.state == pg::IntakeState::refused && result.reason == pg::IntakeReason::key);
        QVERIFY(!result.loads && !r.calls && r.effects.empty() &&
                r.through_writer("SELECT 1") == 1 && r.snapshot() == before);
    }
    void D05c_rotate() {
        ConsoleStack r;
        r.boot(false);
        QVERIFY(r.listen().state == pg::IntakeState::admitted &&
                r.client("streamelements-jwt", first + "\n") == "stored\n");
        QVERIFY(r.effects.empty() && r.consoles->status().replacements == 1);
        QVERIFY(r.start() && r.subscribe());
        auto before = r.value("SELECT generation FROM subathon_intake_sources").toByteArray();
        QVERIFY(!before.isEmpty() && r.client("streamelements-jwt", second + "\n") == "stored\n");
        QVERIFY(QTest::qWaitFor([&] { return r.effects.size() == 3; }, 10000));
        QVERIFY(r.effects == std::vector<char>({'O', 'C', 'O'}) && r.subscribe());
        QCOMPARE(r.consoles->status().replacements, 2u);
        QCOMPARE(r.value("SELECT generation FROM subathon_intake_sources").toByteArray(), before);
    }
    void D05d_failed_rotation() {
        ConsoleStack r;
        r.boot(false);
        QVERIFY(r.listen().state == pg::IntakeState::admitted &&
                r.client("streamelements-jwt", first + "\n") == "stored\n" && r.start());
        // S5/K10: an unreadable prior record refuses replacement in the writer.
        auto record = r.value("SELECT record FROM subathon_provider_credentials").toByteArray();
        QVERIFY(!record.isEmpty());
        record.back() = char(record.back() ^ 1);
        auto result = qt_test_support::run_work(
            *r.clock.writer,
            [&](SqliteWorkContext ctx) {
                auto s = ctx.begin();
                (void)s.execute({"UPDATE subathon_provider_credentials SET record=?", {record}});
                s.commit();
                return QVariant(1);
            },
            10000);
        QCOMPARE(result.transaction, TransactionOutcome::committed);
        QVERIFY(r.client("streamelements-jwt", second + "\n", 1) == "unavailable\n");
        QVERIFY(r.effects == std::vector<char>{'O'} && r.consoles->status().replacements == 1 &&
                r.subscribe());
        QVERIFY(r.value("SELECT record FROM subathon_provider_credentials").toByteArray() ==
                record);
    }
};
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    auto args = app.arguments().mid(1);
    if (args.contains("--runtime-directory")) {
        auto result = pg::provider_client(args, STDIN_FILENO, std::cout);
        auto rc = std::get_if<std::optional<int>>(&result);
        return rc && *rc ? **rc : 2;
    }
    ConsoleTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "console_tests.moc"
