// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembly_fixture.hpp"
#include "program/setup_trial.hpp"
#include <subathon/server/arrival_rule_configuration.hpp>

using namespace assembly;
namespace setup = pg::setup;
namespace {
constexpr auto trialPath = "/api/v1/setup/trial"sv;
constexpr auto body = R"({"bits":"100"})"sv;

QByteArray readBytes(const QString &path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "read fixture");
    return input.readAll();
}

QByteArray sample() { return readBytes(API_009A_SAMPLE); }
QByteArray example() { return readBytes(SETUP_EXAMPLES "/setup-trial-result.json").trimmed(); }

ServerFileConfiguration decode(const QByteArray &bytes) {
    return std::get<ServerFileConfiguration>(decode_server_file(bytes));
}

QJsonObject firstRule() {
    const auto file = QJsonDocument::fromJson(sample()).object();
    return file["rules"].toObject()["definitions"].toArray().first().toObject();
}

ServerFileConfiguration withTimer(QString key, qint64 value) {
    auto file = QJsonDocument::fromJson(sample()).object();
    auto timer = file["timer"].toObject();
    timer[key] = value;
    file["timer"] = timer;
    return decode(QJsonDocument(file).toJson());
}

ServerFileConfiguration withRules(QJsonArray definitions) {
    auto file = QJsonDocument::fromJson(sample()).object();
    auto rules = file["rules"].toObject();
    rules["definitions"] = definitions;
    file["rules"] = rules;
    return decode(QJsonDocument(file).toJson());
}

QJsonObject action(QString ref, QString fixed, bool score = false) {
    QJsonObject delta{{"unit", score ? "micro_points" : "milliseconds"},
                      {"target_ref", score ? "track" : "main"},
                      {"fixed", fixed}};
    return {{"action_ref", ref}, {"version_ref", "1"}, {"delta", delta}};
}

QJsonObject expected(QString count = "1", QString delta = "60000", QString after = "3660000") {
    auto result = QJsonDocument::fromJson(example()).object();
    result["matched_rules"] = count;
    result["main_delta_ms"] = delta;
    result["main_after_ms"] = after;
    return result;
}

QJsonObject refusal(QString reason) {
    return {{"simulated", true}, {"disposition", "not_simulated"}, {"reason", reason}};
}

void check(const ServerFileConfiguration &file, const QJsonObject &result, unsigned bits = 100,
           const rule_simulator::Limits &limits = setup::trial_limits) {
    const auto reply = setup::trial(file, bits, limits);
    QCOMPARE(reply.status, 200);
    QCOMPARE(QJsonDocument::fromJson(bytes_of(reply.body)), QJsonDocument(result));
}

void unchanged(ServerFileConfiguration file) {
    const auto before = file;
    check(file, expected());
    QCOMPARE(file.configuration_ref, before.configuration_ref);
    QCOMPARE(file.file_ref, before.file_ref);
    QCOMPARE(file.file_document, before.file_document);
    QCOMPARE(file.rules_document, before.rules_document);
    QCOMPARE(encode_rule_configuration(file.rules), before.rules_document);
    QCOMPARE(file.currency, before.currency);
    QCOMPARE(file.timer.timer_ref, before.timer.timer_ref);
    QCOMPARE(file.timer.initial_main_ms, before.timer.initial_main_ms);
    QCOMPARE(file.timer.maximum_main_ms, before.timer.maximum_main_ms);
    QCOMPARE(file.timer.config.end_mode, before.timer.config.end_mode);
    QCOMPARE(file.timer.config.grace_duration_ms, before.timer.config.grace_duration_ms);
    QCOMPARE(file.timer.config.grace_reuse, before.timer.config.grace_reuse);
    QCOMPARE(file.timer.config.hard_end_utc_ms, before.timer.config.hard_end_utc_ms);
    QCOMPARE(file.streamelements_settlement, before.streamelements_settlement);
    QCOMPARE(file.streamelements_channel_id, before.streamelements_channel_id);
    QCOMPARE(file.twitch_installation_callback_url, before.twitch_installation_callback_url);
    QCOMPARE(file.milestones.track_ref, before.milestones.track_ref);
    QCOMPARE(file.milestones.targets.size(), before.milestones.targets.size());
    for (size_t i = 0; i < file.milestones.targets.size(); ++i) {
        const auto &target = file.milestones.targets[i];
        QCOMPARE(target.milestone_ref, before.milestones.targets[i].milestone_ref);
        QCOMPARE(target.target_micro_points, before.milestones.targets[i].target_micro_points);
    }
}

struct TrialRig : AssemblyRig {
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    bool bootFile() {
        return boot(true, {}, [&] { return diagnostics.contains("Twitch setup unavailable"); });
    }
    void launchFile(QByteArray bytes) {
        config = bytes;
        writeOnce(file, config);
        require(bootFile() && libraryOwner() && signIn(), "signed-in owner with custom file");
    }
    Exchange trial(std::string_view json = body) {
        return wire(post_json(trialPath, json, auth()));
    }
    void expect() { QVERIFY(trial().bytes == ok_reply(example().toStdString())); }

    void addAccount(const std::string &other) {
        (void)account_sessions_fixture::run(*writer, [&](SqliteWorkContext c) -> QVariant {
            auto s = c.begin();
            SqliteAccountSessionUnit accounts(s, {});
            const auto epoch = std::get<StoredInstallationFacts>(accounts.read_installation("I"))
                                   .current.session_epoch_ref;
            const auto time = QDateTime::currentMSecsSinceEpoch();
            const auto digest = std::get<AccountSessionDigest>(prepare_account_session(other));
            const AcceptedSessionAuthentication login{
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
            require(accounts.insert_session(record, SessionRetention::normal, login) ==
                        LifecycleWriteResult::staged,
                    "second session");
            s.commit();
            return 1;
        });
    }
};
} // namespace

class SetupTrialTests final : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void T01() { check(decode(sample()), expected()); }
    void T02() {
        auto result = expected("0", "0", "3600000");
        result["bits"] = "99";
        check(decode(sample()), result, 99);
    }
    void T03() {
        auto points = firstRule();
        points["rule_ref"] = "award";
        points["triggers"] = QJsonArray{points["triggers"].toArray().last()};
        points["actions"] = QJsonArray{action("score", "9007199254740993", true)};
        auto result = expected("2");
        result["score_delta_micro_points"] = "9007199254740993";
        check(withRules({firstRule(), points}), result);
    }
    void T04() {
        auto result = expected("1", "10000", "3610000");
        result["limited"] = true;
        check(withTimer("maximum_main_ms", 3610000), result);
    }
    void T05() {
        for (const auto name : {"main", "Main", "timer with spaces"})
            check(decode(sample().replace("\"main\"", QByteArray("\"") + name + "\"")), expected());
    }
    void T06() {
        const auto none = expected("0", "0", "3600000");
        const auto missing = refusal("missing_fact");
        auto rule = firstRule();
        const auto triggers = rule["triggers"].toArray();
        rule["triggers"] = QJsonArray{triggers.first()};
        check(withRules({rule}), none);
        const QJsonObject name{
            {"text",
             QJsonObject{{"field", "actor_display_name"}, {"op", "equal"}, {"value", "viewer"}}}};
        rule["triggers"] = QJsonArray{triggers.last()};
        rule["common_condition"] = QJsonArray{name};
        check(withRules({rule}), missing);
        rule["common_condition"] = QJsonArray{QJsonObject{{"not", 1}}, name};
        check(withRules({rule}), missing);
        rule["common_condition"] = QJsonArray{name};
        rule["enabled"] = false;
        check(withRules({rule}), none);
    }
    void T07() {
        auto disabled = firstRule(), excluded = firstRule(), winner = firstRule(),
             loser = firstRule();
        disabled["rule_ref"] = "disabled";
        disabled["enabled"] = false;
        disabled["actions"] = QJsonArray{action("disabled", "11")};
        excluded["rule_ref"] = "excluded";
        excluded["actions"] = QJsonArray{action("excluded", "31")};
        winner["exclusive_group_ref"] = "one";
        winner["priority"] = 1;
        winner["excluded_rule_refs"] = QJsonArray{"excluded"};
        loser["exclusive_group_ref"] = "one";
        loser["rule_ref"] = "loser";
        loser["actions"] = QJsonArray{action("second", "17")};
        check(withRules({disabled, excluded, loser, winner}), expected());
    }
    void T08() {
        auto rule = firstRule();
        const auto unsupported = refusal("unsupported_rule");
        rule["actions"] = QJsonArray{action("negative", "-60000")};
        check(withRules({rule}), unsupported);
        rule["actions"] = QJsonArray{action("fraction", "-0.4")};
        check(withRules({rule}), expected("1", "0", "3600000"));
        rule["actions"] = QJsonArray{action("first", "60000"), action("last", "-1")};
        check(withRules({rule}), unsupported);
    }
    void T09() {
        auto limits = setup::trial_limits;
        limits.owned_bytes = 1;
        check(decode(sample()), refusal("limit_reached"), 100, limits);
    }
    void T10() {
        auto rule = firstRule();
        rule["actions"] = QJsonArray{action("large", "9223372036854775807")};
        check(withRules({rule}), refusal("limit_reached"));
    }
    void T11() { unchanged(decode(sample())); }
    void T12() {
        for (const auto end : {0LL, 4102444800000LL})
            unchanged(withTimer("hard_end_utc_ms", end));
    }
    void W01() {
        TrialRig r;
        r.open();
        QVERIFY(r.exchange(TrialRig::post_json(trialPath, body, {})) == unauthorized);
        const std::string other(64, 'b');
        r.addAccount(other);
        QVERIFY(r.exchange(TrialRig::post_json(trialPath, body, bearer(other))) == forbidden);
        QVERIFY(r.logout(bearer(other)) == ok_reply("{}"));
        r.expect();
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        QVERIFY(r.trial().bytes == unauthorized);
    }
    void W02() {
        TrialRig r;
        r.open();
        r.expect();
    }
    void W03() {
        TrialRig r;
        r.open();
        QVERIFY(r.startTimer());
        // Commit the two seconds of elapsed time, then resume at the same sample.
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02") && r.manual(false, "03"));
        QCOMPARE(r.mainTime(false), 3598000);
        r.expect();
        QCOMPARE(r.mainTime(false), 3598000);
    }
    void W04() {
        TrialRig r;
        r.open();
        const auto repeat = [&](std::string_view timer) {
            const auto get = TrialRig::get(r.auth());
            QVERIFY(r.exchange(get) == ok_reply(timer));
            for (int i = 0; i < 3; ++i) {
                const auto db = readBytes(r.db);
                const auto wal = readBytes(r.db + "-wal");
                r.expect();
                QVERIFY(readBytes(r.db) == db && readBytes(r.db + "-wal") == wal);
            }
            QVERIFY(r.exchange(get) == ok_reply(timer));
        };
        repeat(l01);
        QVERIFY(r.startTimer());
        repeat(l02);
    }
    void W05() {
        TrialRig r;
        r.launchFile(sample());
        const auto accounts = r.image("subathon_accounts");
        r.expect();
        r.closeReader();
        QVERIFY(r.shutdown());
        QVERIFY(r.bootFile());
        QVERIFY(r.image("subathon_accounts") == accounts);
        QCOMPARE(r.count("subathon_app_head"), qint64(0));
        QVERIFY(r.wire(TrialRig::get(r.auth())).bytes == ok_reply(l01));
        QVERIFY(r.startTimer());
        const auto ms = r.mainTime(false);
        QVERIFY(ms > 0 && ms <= 3600000);
        QVERIFY(r.shutdown());
    }
    void W06() {
        TrialRig r;
        r.open();
        const auto invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
        for (const auto json : {R"({"bits":"0"})", R"({"bits":"1000001"})", R"({"bits":"01"})",
                                R"({"bits":100})", "{}", R"({"bits":"100","operation_id":"01"})"})
            QVERIFY(r.trial(json).bytes == invalid);
    }
    void W07() {
        TrialRig r;
        auto bytes = sample();
        bytes.replace("Subscription or cheer", "PrivateRule");
        bytes.replace("\"main\"", "\"PrivateTimer\"");
        bytes.replace("\"track\"", "\"PrivateTrack\"");
        bytes.replace("\"sub\"", "\"PrivateRef\"");
        r.launchFile(bytes);
        const auto reply = r.trial();
        QVERIFY(r.shutdown());
        const auto log = r.diagnostics + r.server.process.readAllStandardError() +
                         r.server.process.readAllStandardOutput();
        for (const auto &marker : std::vector<std::string>{"PrivateRule", "PrivateTimer",
                                                           "PrivateTrack", "PrivateRef", r.token}) {
            QVERIFY(reply.bytes.find(marker) == std::string::npos);
            QVERIFY(!log.contains(QByteArray::fromStdString(marker)));
        }
        QVERIFY(reply.bytes == ok_reply(example().toStdString()));
    }
    void W08() {
        TrialRig r;
        pending_store(r.db);
        r.open();
        r.expect();
    }
    void W09() {
        const auto offer =
            post("/api/v1/negotiate",
                 R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        {
            TrialRig r;
            r.configure();
            QVERIFY(r.boot(false));
            QVERIFY(r.wire(offer).bytes ==
                    ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
        }
        TrialRig r;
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
QTEST_GUILESS_MAIN(SetupTrialTests)
#include "setup_trial_tests.moc"
