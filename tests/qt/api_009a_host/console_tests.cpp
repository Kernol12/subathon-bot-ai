// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_009a/start_fixture.hpp"
#include "../support/credential_key_fixture.hpp"
#include "../twitch_001/flows.hpp"
#include "fixture.hpp"
#include "program/intake.hpp"
#ifdef WRITER_PROFILE_889_HOST
#include "program/writer_profile.hpp"
#include <sys/socket.h>
#include <sys/un.h>
#endif
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSqlError>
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
    qsizetype StorageLimits::*shortBy{};
    bool supplyChain = true;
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
        if (shortBy)
            --(limits.*shortBy);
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
                    bound, io, supplyChain ? std::optional{rule_chain_state::ChainStoreLimits{}}
                                           : std::nullopt);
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
#ifdef WRITER_PROFILE_889_HOST
bool connects(const QString &path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    auto name = QFile::encodeName(path);
    if (!ownerSocket(path) || name.size() >= qsizetype(sizeof(address.sun_path)))
        return false;
    std::copy(name.begin(), name.end(), address.sun_path);
    int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    bool ok = ::connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0;
    ::close(fd);
    return ok;
}

// When the text was seen. Its last byte decides, so a split read counts too. This is the time of
// the read, not the time at which the child wrote.
const char *seen(const QByteArray &log, qsizetype stop, const QByteArray &text) {
    const auto first = log.indexOf(text), last = log.lastIndexOf(text), limit = stop - text.size();
    return first < 0       ? "never"
           : first > limit ? "after the stop"
           : last > limit  ? "before and after the stop"
                           : "before the stop";
}

// A fresh child never has a grant or receives Start. Connect locally without sending a command.
void shipped(bool tw, bool se, bool key = true) {
    Stack r;
    api009a3::StartRig settings;
    auto root = QJsonDocument::fromJson(settings.bytes).object();
    root["revision"] = 2;
    auto providers = root["providers"].toObject();
    if (tw)
        providers["twitch"] = QJsonObject{{"installation_callback_url", callback}};
    if (se) {
        auto lane = providers["streamelements"].toObject();
        lane["channel_id"] = "room-1";
        providers["streamelements"] = lane;
    }
    root["providers"] = providers;
    settings.bytes = QJsonDocument(root).toJson();
    auto parsed = settings.settings();
    QVERIFY2(bool(parsed.twitch_installation_callback_url) == tw, "wrong Twitch callback setting");
    QVERIFY2(bool(parsed.streamelements_channel_id) == se, "wrong StreamElements channel setting");
    api009a3::Rig::write(settings.file, settings.bytes);
    auto args = r.arguments();
    args[1] = settings.file;
    QTemporaryDir keys{QStringLiteral(API_009A_KEY_PARENT "/keys-XXXXXX")};
    QVERIFY2(keys.isValid(), "no private key directory");
    if (key) {
        auto path = QFile::encodeName(keys.filePath("synthetic"));
        credential_test_support::KeyFixture::write(path);
        auto provisioned = credential_test_support::provision_path(path);
        QVERIFY2(std::holds_alternative<CredentialKey>(provisioned), "synthetic key refused");
        args << "--credential-key" << QFile::decodeName(path);
    }
    const auto twitchPath = QDir(r.run).filePath("twitch.sock");
    const auto astroPath = QDir(r.run).filePath("streamelements.sock");
    const auto identity = QDir(r.run).filePath("identity-console.sock");
    QProcess child;
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(API_009A_HOST_SERVER, args);
    QVERIFY2(child.waitForStarted(10000), "server did not start");
    QByteArray log;
    bool complete = QTest::qWaitFor([&] {
        log += child.readAll();
        if (child.state() == QProcess::NotRunning)
            return true;
        if (!log.contains("listening 127.0.0.1:") || !ownerSocket(identity))
            return false;
        return log.contains("providers.unavailable") ||
               (key && (!tw || ownerSocket(twitchPath)) && (!se || ownerSocket(astroPath)) &&
                (tw || se || log.contains("Twitch setup unavailable")));
    }, 60000);
    const bool running = child.state() == QProcess::Running, identityOpen = ownerSocket(identity),
               listening = log.contains("listening 127.0.0.1:");
    const char *missing = !key                             ? "wait: no provider warning"
                          : tw && !ownerSocket(twitchPath) ? "wait: no Twitch socket"
                          : se && !ownerSocket(astroPath)  ? "wait: no StreamElements socket"
                                                           : "wait: no Twitch setup line";
    const bool twitchOpen = connects(twitchPath), astroOpen = connects(astroPath);
    const bool twitchGone = !QFileInfo::exists(twitchPath),
               astroGone = !QFileInfo::exists(astroPath);
    child.waitForReadyRead(0); // takes what is already in the pipe, without a wait
    log += child.readAll();
    const auto stop = log.size();
    child.terminate();
    const bool finished = child.waitForFinished(30000);
    log += child.readAll();
    const QByteArray warning = "providers.unavailable";
    const auto limited = warning + " (resource limits unqualified)";
    qInfo("provider warning: %s, resource limits: %s", seen(log, stop, warning),
          seen(log, stop, limited));
    QVERIFY2(running, "server not running before the stop");
    QVERIFY2(listening, "no listening line before the stop");
    QVERIFY2(identityOpen, "no identity socket before the stop");
    QVERIFY2(complete, missing);
    QVERIFY2(finished, "server did not end after the stop");
    QVERIFY2(child.exitStatus() == QProcess::NormalExit, "server crashed");
    QVERIFY2(!child.exitCode(), "exit code not zero");
    for (auto table : {"subathon_provider_credentials", "subathon_intake_sources",
                       "subathon_clock_checkpoint", "subathon_twitch_management_audit"})
        QVERIFY2(!r.count(table), table);
    const bool limits = log.contains(limited), none = !key || (!tw && !se);
    if (limits || none) {
        QVERIFY2(twitchGone, "a Twitch socket path exists");
        QVERIFY2(astroGone, "a StreamElements socket path exists");
    }
    QVERIFY2(!limits, "resource limits unqualified, both provider sockets absent");
    if (none) {
        QVERIFY2(log.split('\n').contains(warning) == !key, "bare provider warning and key differ");
        return;
    }
    QVERIFY2(!log.contains(warning), "provider warning of a healthy configuration");
    QVERIFY2(twitchOpen == tw, "Twitch socket: connection and setting differ");
    QVERIFY2(astroOpen == se, "StreamElements socket: connection and setting differ");
}

void guarded(qsizetype StorageLimits::*shortBy, bool chain = true, bool rejectedKey = false) {
    ConsoleStack r;
    r.shortBy = shortBy;
    r.supplyChain = chain;
    r.boot(true, rejectedKey);
    auto before = r.clock.image();
    auto report = r.listen();
    if (shortBy || !chain) {
        auto reason = rejectedKey ? pg::IntakeReason::key : pg::IntakeReason::limits;
        QVERIFY(report.state == pg::IntakeState::refused && report.reason == reason);
        QVERIFY(!QFileInfo::exists(QDir(r.run).filePath("twitch.sock")) &&
                !QFileInfo::exists(QDir(r.run).filePath("streamelements.sock")) &&
                !report.loads && !report.replacements && !r.calls && r.effects.empty() &&
                !r.sink && r.through_writer("SELECT 1") == 1 && r.clock.image() == before);
    } else {
        QVERIFY(report.state == pg::IntakeState::admitted && report.reason == pg::IntakeReason::none &&
                ownerSocket(QDir(r.run).filePath("twitch.sock")) &&
                ownerSocket(QDir(r.run).filePath("streamelements.sock")) && !r.calls &&
                r.effects.empty());
    }
    // Match the independent scripted adapter control against the actual production handoff.
    QCOMPARE(pg::production_chain_limits(*r.clock.writer).has_value(), shortBy == nullptr);
}

// #2099: `events` lists reports, stop and drain in their order. It outlives the stack, whose
// teardown still delivers.
auto reportTo(QString &events) {
    return [&events](const pg::ConsoleReport &report) {
        events += report.state != pg::IntakeState::refused     ? " not refused"
                  : report.reason == pg::IntakeReason::key     ? " refused/key"
                  : report.reason == pg::IntakeReason::storage ? " refused/storage"
                                                               : " refused/other";
    };
}
bool drains(ConsoleStack &r, QString &events) {
    events += " stop";
    r.consoles->stop([&events] { events += " drain"; });
    return QTest::qWaitFor([&] { return events.contains("drain"); }, 30000);
}
bool noEffects(ConsoleStack &r) {
    const auto status = r.consoles->status();
    return r.through_writer("SELECT 1") == 1 && !status.loads && !status.replacements && !r.calls &&
           r.effects.empty() && !r.sink &&
           !QFileInfo::exists(QDir(r.run).filePath("streamelements.sock"));
}

// Start both services, then stop. A directory at the Twitch path makes that start fail. Unless
// `reportFirst`, the stop comes in the same Qt turn, before a queued result can arrive.
void stoppedStart(bool blocked, bool reportFirst, const QString &expected) {
    QString events = "early stop:";
    ConsoleStack r;
    r.boot(true);
    const auto twitch = QDir(r.run).filePath("twitch.sock");
    QVERIFY2(noEffects(r) && !QFileInfo::exists(twitch), "early stop: paths not free");
    QVERIFY2(!blocked || QDir().mkdir(twitch), "early stop: no directory at the Twitch path");
    r.consoles->listen(r.args, reportTo(events));
    QCOMPARE(events, "early stop:");
    QVERIFY2(ownerSocket(QDir(r.run).filePath("streamelements.sock")), "early stop: no listener");
    if (reportFirst) {
        (void)QTest::qWaitFor([&] { return events.contains("refused"); }, 10000);
        QCOMPARE(events, "early stop: refused/storage");
        QVERIFY2(noEffects(r), "early stop: listener open or effects while running");
    }
    QVERIFY2(drains(r, events), "early stop: no drain");
    QVERIFY2(r.consoles->status().state == pg::IntakeState::stopped, "early stop: not stopped");
    QVERIFY2(noEffects(r), "early stop: admission or effects");
    QVERIFY2(QFileInfo(twitch).isDir() == blocked, "early stop: directory changed");
    QCOMPARE(events, "early stop: " + expected);
}

// The stop ended the consoles before the program asks them to listen.
void listenAfterStop() {
    QString events = "late listen:";
    ConsoleStack r;
    r.boot(true);
    const bool drained = drains(r, events);
    const auto before = r.clock.image();
    r.consoles->listen(r.args, reportTo(events));
    const bool idle = noEffects(r) && r.clock.image() == before &&
                      !QFileInfo::exists(QDir(r.run).filePath("twitch.sock"));
    const auto state = r.consoles->status().state;
    events += state == pg::IntakeState::stopped ? ", stopped" : ", not stopped";
    r.consoles.reset(); // first, because the teardown waits for a drain that `refused` never has
    QVERIFY2(drained, "late listen: no drain");
    QVERIFY2(idle, "late listen: admission or effects");
    QCOMPARE(events, "late listen: stop drain, stopped");
}
#endif
} // namespace

class ConsoleTests final : public QObject {
    Q_OBJECT
  private slots:
#ifdef WRITER_PROFILE_889_HOST
    void C1_twitch() {
        shipped(true, false);
        if (!QTest::currentTestFailed())
            stoppedStart(true, false, "stop refused/storage drain");
    }
    void C1_astro() {
        shipped(false, true);
        if (!QTest::currentTestFailed())
            listenAfterStop();
    }
    void C1_both() {
        shipped(true, true);
        if (!QTest::currentTestFailed())
            stoppedStart(false, false, "stop drain");
    }
    void C2_settings() {
        shipped(false, false);
        if (!QTest::currentTestFailed())
            shipped(true, true);
        if (!QTest::currentTestFailed())
            stoppedStart(true, true, "refused/storage stop drain");
    }
    void C2_key() {
        shipped(true, true, false);
        if (!QTest::currentTestFailed())
            guarded(nullptr, false, true);
    }
    void C2_missing() { guarded(nullptr, false); }
    void C3_qualified() {
        const auto defaults = api_host::Options{}.writer_limits;
        QVERIFY(defaults.pending_batches == 128 && defaults.statements_per_batch == 64 &&
                defaults.statement_utf8_bytes == 65536 && defaults.bound_value_bytes == 1048576 &&
                defaults.result_rows == 1024 && defaults.result_value_bytes == 1048576);
        guarded(nullptr);
    }
    void C3_statements() { guarded(&StorageLimits::statements_per_batch); }
    void C3_width() { guarded(&StorageLimits::statement_utf8_bytes); }
    void C3_binds() { guarded(&StorageLimits::bound_value_bytes); }
    void C3_rows() { guarded(&StorageLimits::result_rows); }
    void C3_bytes() { guarded(&StorageLimits::result_value_bytes); }
#endif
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
    // #1688: a second entry that finds no ordinal, or a damaged record.
    void D05e_no_ordinal() {
        refused_entry("INSERT INTO subathon_identity_security_audit "
                      "VALUES(X'49',9223372036854775807,'synthetic',X'01',NULL,NULL,NULL,0)");
    }
    void D05f_damaged_record() {
        refused_entry("UPDATE subathon_provider_credentials SET record=zeroblob(length(record))");
    }

  private:
    // One good entry, then `change`, then an entry that must leave everything as it is.
    void refused_entry(const QString &change) {
        ConsoleStack r;
        r.boot(false);
        QVERIFY(r.listen().state == pg::IntakeState::admitted &&
                r.client("streamelements-jwt", first + "\n") == "stored\n" && r.start());
        const auto changed = qt_test_support::run_work(
            *r.clock.writer,
            [&](SqliteWorkContext ctx) {
                auto s = ctx.begin();
                (void)s.execute({change, {}});
                s.commit();
                return QVariant(1);
            },
            10000);
        QCOMPARE(changed.transaction, TransactionOutcome::committed);
        // The credential record, then the eight columns of each audit row. Each value is a text of
        // its own, and quote() tells NULL from an empty value. The category is read as a BLOB,
        // because quote() ends a text at its first NUL.
        const auto stored = [&] {
            QStringList cells{
                r.value("SELECT quote(record) FROM subathon_provider_credentials").toString()};
            QSqlQuery rows(r.sql());
            require(rows.exec("SELECT quote(installation_ref),quote(ordinal),"
                              "quote(CAST(category AS BLOB)),"
                              "quote(operation_ref),quote(actor_ref),quote(target_ref),"
                              "quote(subject_ref),quote(utc_ms) "
                              "FROM subathon_identity_security_audit "
                              "ORDER BY installation_ref,ordinal"),
                    "FIXTURE: audit rows");
            while (rows.next())
                for (int i = 0; i < 8; ++i)
                    cells.append(rows.value(i).toString());
            require(rows.lastError().type() == QSqlError::NoError, "FIXTURE: audit rows end");
            return cells;
        };
        const auto before = stored();
        QVERIFY(r.client("streamelements-jwt", second + "\n", 1) == "unavailable\n");
        const auto after = stored();
        QVERIFY(before.size() > 1 && !before[0].isEmpty());
        QCOMPARE(after.size(), before.size());
        // A failure names the place and never shows the value.
        QVERIFY2(after[0] == before[0], "the credential record changed");
        for (qsizetype i = 1; i < after.size(); ++i)
            QVERIFY2(
                after[i] == before[i],
                qPrintable(QString("row %1, column %2 changed").arg((i + 7) / 8).arg((i - 1) % 8)));
        const QString rows = "subathon_identity_security_audit WHERE category";
        QCOMPARE(r.count(rows + " LIKE 'streamelements_token_%'"), 1);
        QCOMPARE(r.count(rows + "='streamelements_token_entered' AND actor_ref IS NULL"), 1);
        QVERIFY(r.effects == std::vector<char>{'O'} && r.consoles->status().replacements == 1 &&
                r.subscribe());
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
