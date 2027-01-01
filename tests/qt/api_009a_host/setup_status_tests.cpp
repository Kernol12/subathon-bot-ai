// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembly_fixture.hpp"
#include "program/setup_status.hpp"
#include <algorithm>
#include <limits>

using namespace assembly;
namespace setup = pg::setup;
namespace {
using Reason = sd::LiveUnavailable;
using Time = std::optional<std::int64_t>;

QByteArray readFile(const QString &path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "read fixture");
    return input.readAll();
}

QJsonObject example(QString name = "before") {
    return QJsonDocument::fromJson(readFile(SETUP_EXAMPLES "/setup-status-" + name + ".json"))
        .object();
}

QJsonObject sampleFile() { return QJsonDocument::fromJson(readFile(API_009A_SAMPLE)).object(); }

void setField(QJsonObject &file, QString section, QString key, QJsonValue value) {
    auto object = file[section].toObject();
    object[key] = value;
    file[section] = object;
}

QJsonObject emptyFile() {
    auto file = sampleFile();
    setField(file, "rules", "definitions", QJsonArray{});
    setField(file, "milestones", "targets", QJsonArray{});
    return file;
}

void state(QJsonObject &expected, int index, QString value) {
    auto steps = expected["steps"].toArray();
    auto step = steps[index].toObject();
    step["state"] = value;
    steps[index] = step;
    expected["steps"] = steps;
}

QJsonObject emptyStatus() {
    auto expected = example();
    state(expected, 7, "open");
    state(expected, 8, "open");
    expected["rule_count"] = "0";
    expected["milestone_count"] = "0";
    return expected;
}

void configured(QJsonObject &expected, bool twitch, bool se) {
    state(expected, 5, "not_available");
    expected["providers"] = QJsonArray{
        QJsonObject{{"provider", "twitch"}, {"configured", twitch}, {"linked", QJsonValue::Null}},
        QJsonObject{
            {"provider", "streamelements"}, {"configured", se}, {"linked", QJsonValue::Null}}};
}

ServerFileConfiguration decode(const QJsonObject &file) {
    return std::get<ServerFileConfiguration>(decode_server_file(QJsonDocument(file).toJson()));
}

void check(const ServerFileConfiguration &file, const QJsonObject &expected,
           setup::Observation facts = {}, Time now = {}) {
    const auto reply = setup::project(file, facts, {}, now);
    QCOMPARE(reply.status, 200);
    QCOMPARE(QJsonDocument::fromJson(bytes_of(reply.body)), QJsonDocument(expected));
}

std::string statusRequest(std::string_view fields) {
    return request("GET", "/api/v1/setup/status", fields);
}

struct SetupRig : AssemblyRig {
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    Exchange status() { return wire(statusRequest(auth())); }
    void expect(const QJsonObject &expected) {
        const auto reply = status();
        QCOMPARE(status_line(reply), "HTTP/1.1 200 OK");
        QVERIFY(reply.bytes == ok_reply(payload(reply)));
        QCOMPARE(QJsonDocument::fromJson(bytes_of(payload(reply))), QJsonDocument(expected));
    }

    // TimerStack's scripted sampler with a row-specific server file.
    void custom(const QByteArray &bytes) {
        writeOnce(file, bytes);
        auto d = deployment(true);
        auto limits = d.host.writer_limits;
        limits.pending_batches += 8;
        program = std::make_unique<pg::Program>(static_cast<ReferenceClockSampler &>(*this),
                                                entropy, static_cast<sd::LiveScheduler &>(*this));
        serving = std::make_unique<pg::Serving>(std::move(d));
        program->start(
            launchArgs(), limits,
            [this](const pg::Program::Bound &bound, auto proceed) {
                serving->start(bound, [this, proceed](Serve s, std::string reason) {
                    served.emplace(s, std::move(reason));
                    proceed(s == Serve::serving);
                });
            },
            [this](pg::Startup s) { startup = std::move(s); });
        require(QTest::qWaitFor([this] { return startup.has_value(); }, 60000) && ready() &&
                    owner(),
                "signed-in owner with custom file");
    }

    void commit(std::function<void(const SqliteWorkSession &)> change) {
        (void)account_sessions_fixture::run(*writer, [change](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            change(s);
            s.commit();
            return 1;
        });
    }
};
} // namespace

class SetupStatusTests final : public QObject {
    Q_OBJECT
  private slots:
    void P01() { check(decode(emptyFile()), emptyStatus()); }
    void P02() {
        for (auto [twitch, se] : {std::pair{true, false}, {false, true}, {true, true}}) {
            auto file = decode(emptyFile());
            if (twitch)
                file.twitch_installation_callback_url = "https://example.test/cb";
            if (se)
                file.streamelements_channel_id = "channel";
            auto expected = emptyStatus();
            configured(expected, twitch, se);
            check(file, expected);
        }
    }
    void P03() {
        auto file = decode(emptyFile());
        const auto sample = decode(sampleFile());
        auto rules = sample;
        rules.milestones.targets.clear();
        auto expected = emptyStatus();
        state(expected, 7, "done");
        expected["rule_count"] = "1";
        check(rules, expected);
        auto milestones = file;
        milestones.milestones.targets = {sample.milestones.targets.front()};
        expected = emptyStatus();
        state(expected, 8, "done");
        expected["milestone_count"] = "1";
        check(milestones, expected);
        expected = emptyStatus();
        state(expected, 11, "done");
        check(file, expected, {.started = true});
    }
    void P04() {
        auto file = decode(sampleFile());
        check(file, example());
        file.timer.maximum_main_ms = std::numeric_limits<std::int64_t>::max();
        auto expected = example();
        expected["timer_maximum_ms"] = "9223372036854775807";
        check(file, expected);
    }
    void P05() {
        auto file = decode(sampleFile());
        check(file, example(), {}, 1000);
        file.timer.config.hard_end_utc_ms = 1000;
        check(file, example(), {}, 999);
        auto blocked = example();
        blocked["start_blockers"] = QJsonArray{"hard_end_reached"};
        check(file, blocked, {}, 1000);
        check(file, blocked, {}, 1001);
    }
    void P06() {
        auto file = decode(sampleFile());
        check(file, example("after"), {.started = true, .denied = true});
        file.timer.config.hard_end_utc_ms = 1000;
        check(file, example("after"), {.started = true}, 1001);
    }
    void P07() {
        auto file = decode(sampleFile());
        file.timer.config.hard_end_utc_ms = 1000;
        auto expected = example();
        expected["start_blockers"] = QJsonArray{"hard_end_reached", "start_not_permitted"};
        check(file, expected, {.denied = true}, 1000);
    }
    void P08() {
        using pg::milestone::Access;
        StoredPermissionGraph graph{};
        graph.owner = {subathon::core::PermissionOwnerState::present, "A"};
        QCOMPARE(setup::owner(nullptr, "A"), Access::unavailable);
        QCOMPARE(setup::owner(&graph, "A"), Access::permit);
        QCOMPARE(setup::owner(&graph, "B"), Access::denied);
    }
    void P09() {
        const auto file = decode(sampleFile());
        QCOMPARE(setup::project(file, {}, {}, {}).status, 200);
        QCOMPARE(setup::project(file, {}, Reason::not_started, {}).status, 200);
        for (auto reason : {Reason::entering, Reason::review_pending, Reason::unqualified,
                            Reason::reanchor_required, Reason::configuration, Reason::stopped})
            QCOMPARE(setup::project(file, {}, reason, {}).status, 503);
    }
    void P10() {
        auto file = decode(sampleFile());
        check(file, example());
        file.timer.config.hard_end_utc_ms = 1000;
        QCOMPARE(setup::project(file, {}, Reason::not_started, {}).status, 503);
    }
    void H01() {
        SetupRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        QVERIFY(r.exchange(statusRequest({})) == unauthorized);
    }
    void H02() {
        SetupRig r;
        r.open();
        r.expect(example());
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        QVERIFY(r.status().bytes == unauthorized);
    }
    void H03() {
        SetupRig r;
        r.open();
        // Synthetic accepted authentication for B. Keep the enrolled owner and grants intact.
        const std::string other(64, 'b');
        r.commit([&](const SqliteWorkSession &s) {
            SqliteAccountSessionUnit accounts(s, {});
            const auto epoch = std::get<StoredInstallationFacts>(accounts.read_installation("I"))
                                   .current.session_epoch_ref;
            const auto time = QDateTime::currentMSecsSinceEpoch();
            const auto digest = std::get<AccountSessionDigest>(prepare_account_session(other));
            const AcceptedSessionAuthentication auth{
                "I",      "B",        "attempt",
                epoch,    "epoch",    "revision",
                "source", "accepted", AcceptedSignInMethod::verified_twitch,
                time};
            const SessionRecordFacts record{
                "I",     "B",      "session",    epoch,
                "epoch", "record", digest,       SessionRecordState::active,
                time,    time,     time + 600000};
            require(accounts.insert_account({{"I", "B", "epoch", true}, "revision"}) ==
                        LifecycleWriteResult::staged,
                    "second account");
            require(accounts.insert_session(record, SessionRetention::normal, auth) ==
                        LifecycleWriteResult::staged,
                    "second session");
        });
        QVERIFY(r.exchange(statusRequest(bearer(other))) == forbidden);
        QVERIFY(r.logout(bearer(other)) == ok_reply("{}")); // the session was current
    }
    void H04() {
        SetupRig r;
        r.open();
        r.expect(example());
    }
    void H05() {
        SetupRig r;
        r.open();
        QVERIFY(r.startTimer());
        r.expect(example("after"));
    }
    void H06() {
        SetupRig r;
        auto boot = [&] {
            return r.boot(true, {},
                          [&] { return r.diagnostics.contains("Twitch setup unavailable"); });
        };
        r.config = readFile(API_009A_SAMPLE);
        SetupRig::writeOnce(r.file, r.config);
        QVERIFY(boot() && r.libraryOwner() && r.signIn());
        auto shipped = example();
        configured(shipped, true, false); // the deployment makes the callback address (#1844)
        r.expect(shipped);
        r.closeReader();
        QVERIFY(r.shutdown());
        auto file = emptyFile();
        setField(file, "timer", "maximum_main_ms", 7200000);
        auto se = file["providers"].toObject()["streamelements"].toObject();
        se["channel_id"] = "channel";
        setField(file, "providers", "streamelements", se);
        r.file = r.dir.filePath("changed.json");
        r.config = QJsonDocument(file).toJson();
        SetupRig::writeOnce(r.file, r.config);
        QVERIFY(boot());
        auto expected = emptyStatus();
        configured(expected, true, true);
        expected["timer_maximum_ms"] = "7200000";
        r.expect(expected);
        QVERIFY(r.shutdown());
    }
    void H07() {
        SetupRig r;
        pending_store(r.db);
        r.open();
        QVERIFY(r.status().bytes == unavailable);
    }
    void H08() {
        // Each native listener needs its own process. Each child has a fresh store.
        for (auto row : {"before", "at", "after"}) {
            Child child;
            child.process.setProcessChannelMode(QProcess::ForwardedChannels);
            child.process.start(QCoreApplication::applicationFilePath(),
                                {QString("boundary:") + row});
            QVERIFY(child.process.waitForStarted() && child.exited(70000));
            QCOMPARE(child.process.exitCode(), 0);
        }
    }
    void boundary_data() {
        QTest::addColumn<int>("utc");
        QTest::newRow("before") << 999;
        QTest::newRow("at") << 1000;
        QTest::newRow("after") << 1001;
    }
    void boundary() {
        QFETCH(int, utc);
        SetupRig r;
        auto file = sampleFile();
        setField(file, "timer", "hard_end_utc_ms", 1000);
        r.now = {0, utc};
        r.custom(QJsonDocument(file).toJson());
        auto expected = example();
        if (utc >= 1000)
            expected["start_blockers"] = QJsonArray{"hard_end_reached"};
        r.expect(expected);
        const auto result = r.exchange(SetupRig::post_json(start_path, start_body, r.auth()));
        QVERIFY(result == ok_reply(utc == 999 ? R"({"disposition":"started"})"
                                              : R"({"disposition":"deadline_reached"})"));
    }
    void H09() {
        SetupRig r;
        r.open();
        r.commit([](const SqliteWorkSession &s) {
            const auto trust = combined_permission_graph_trust();
            SqlitePermissionGraphUnit graph(s, "I", trust);
            auto stored = std::get<StoredPermissionGraph>(graph.load());
            std::size_t removed = 0;
            for (auto &account : stored.use.accounts)
                removed += std::erase_if(account.individual_entries, [](const auto &entry) {
                    return entry.operation == "timer.start";
                });
            require(removed == 1 && graph.replace_use(stored.revision, stored.use) ==
                                        PermissionGraphWrite::staged,
                    "remove Start");
        });
        auto expected = example();
        expected["start_blockers"] = QJsonArray{"start_not_permitted"};
        r.expect(expected);
        QVERIFY(r.exchange(SetupRig::post_json(start_path, start_body, r.auth())) == forbidden);
    }
    void H10() {
        SetupRig r;
        r.open();
        auto repeated = [&](QString phase, std::string_view timer) {
            const auto get = SetupRig::get(r.auth());
            QVERIFY(r.exchange(get) == ok_reply(timer));
            const auto db = readFile(r.db);
            const auto wal = readFile(r.db + "-wal");
            for (int i = 0; i < 3; ++i)
                r.expect(example(phase));
            QVERIFY(readFile(r.db) == db && readFile(r.db + "-wal") == wal);
            QVERIFY(r.exchange(get) == ok_reply(timer));
        };
        repeated("before", l01);
        QVERIFY(r.startTimer());
        repeated("after", l02);
    }
    void H11() {
        SetupRig r;
        auto file = readFile(API_009A_SAMPLE);
        file.replace("Subscription or cheer", "SecretRule");
        file.replace("m1", "SecretGoal");
        file.replace("\"main\"", "\"SecretTimer\"");
        file.replace("\"settlement_policy\"", R"("channel_id":"SecretRoom","settlement_policy")");
        r.custom(file);
        const auto first = messages().size();
        const auto reply = r.status();
        QVERIFY(status_line(reply) == "HTTP/1.1 200 OK");
        for (auto marker : std::vector<std::string>{"SecretRule", "SecretGoal", "SecretTimer",
                                                    "SecretRoom", r.token, std::string(origin)}) {
            QVERIFY(reply.bytes.find(marker) == std::string::npos);
            for (auto i = first; i < messages().size(); ++i)
                QVERIFY(messages()[i].find(marker) == std::string::npos);
        }
    }
    void H12() {
        const auto offer =
            post("/api/v1/negotiate",
                 R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        {
            SetupRig r;
            r.configure();
            QVERIFY(r.boot(false));
            QVERIFY(r.wire(offer).bytes ==
                    ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
        }
        SetupRig r;
        r.launch_scripted(r.deployment(true));
        QVERIFY(r.ready());
        QVERIFY(
            r.exchange(offer) ==
            ok_reply(
                R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1",)"
                R"("api.timer-lifecycle.v1","api.owner-setup.v1","api.login.v1",)"
                R"("api.setup-status.v1","api.setup-trial.v1","api.provider-status.v1",)"
                R"("api.overlay-links.v1","api.twitch-setup.v1","api.streamelements-setup.v1","api.contribution-review.v1","api.setup-time.v1","api.setup-rules.v1","api.milestone-details.v1","api.setup-milestones.v1","api.backup-status.v1","api.backup-settings.v1","api.backup-now.v1","api.timer-adjustment.v1","api.credited-support.v1","api.timer-debt.v1"]})"));
    }
};
QTEST_GUILESS_MAIN(SetupStatusTests)
#include "setup_status_tests.moc"
