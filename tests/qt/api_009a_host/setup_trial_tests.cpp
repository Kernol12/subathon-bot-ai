// SPDX-License-Identifier: GPL-3.0-or-later
#include "assembly_fixture.hpp"
#include "expected_capabilities.hpp"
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

// One sample of http-api-setup-trial-v1 §1, written by hand: the members of its request and the
// numbers of its reply.
struct Sample {
    std::string members, count, delta, after, score;
    bool limited = false;
    std::string request() const { return '{' + members + '}'; }
    std::string reply() const {
        const bool tip = members.starts_with(R"("kind":"tip")");
        return ok_reply(R"({"simulated":true,)" + members +
                        (tip ? R"(,"reporting_currency":"EUR")" : "") + R"(,"matched_rules":")" +
                        count + R"(","main_delta_ms":")" + delta + R"(","main_after_ms":")" +
                        after + R"(","score_delta_micro_points":")" + score + R"(","limited":)" +
                        (limited ? "true" : "false") +
                        R"(,"not_covered":["other_events","live_state","permissions",)"
                        R"("milestones","providers"]})");
    }
};
Sample missed(std::string members) { return {std::move(members), "0", "0", "3600000", "0"}; }

// The sample file with one rule that tests all of `facts`, and a first target of one point.
QByteArray ruleFile(QString kind, QJsonArray facts, QJsonArray actions, QJsonValue maximum = {}) {
    auto file = QJsonDocument::fromJson(sample()).object();
    QJsonArray nodes;
    for (qsizetype i = 1; i <= facts.size(); ++i)
        nodes.append(i);
    facts.prepend(QJsonObject{{"all", nodes}});
    auto rule = firstRule();
    rule["triggers"] = QJsonArray{QJsonObject{{"kind", kind}, {"condition", facts}}};
    rule["actions"] = actions;
    auto rules = file["rules"].toObject();
    rules["definitions"] = QJsonArray{rule};
    file["rules"] = rules;
    auto timer = file["timer"].toObject();
    timer["maximum_main_ms"] = maximum;
    file["timer"] = timer;
    auto milestones = file["milestones"].toObject();
    auto targets = milestones["targets"].toArray();
    targets[0] = QJsonObject{{"milestone_ref", "m1"}, {"target_points", "1"}};
    milestones["targets"] = targets;
    file["milestones"] = milestones;
    return QJsonDocument(file).toJson();
}
QJsonObject text(QString field, QString value) {
    return {{"text", QJsonObject{{"field", field}, {"op", "equal"}, {"value", value}}}};
}
// The rule of W13 and W16: a confirmed tip of at least 4.20 in `currency`.
QByteArray tipFile(QString currency) {
    const QJsonObject money{
        {"field", "source_amount"}, {"op", "at_least"}, {"amount", "4.20"}, {"currency", currency}},
        evidence{{"value", "confirmed"}, {"op", "equal"}};
    return ruleFile("payment_received",
                    {text("provider", "streamelements"), text("payment_kind", "tip"),
                     QJsonObject{{"payment_evidence", evidence}}, QJsonObject{{"money", money}}},
                    {action("time", "5000"), action("score", "2500000", true)});
}
std::string bundle(std::string_view tier, std::string_view count) {
    return R"("kind":"gift_bundle","tier":")" + std::string(tier) + R"(","gift_count":")" +
           std::string(count) + "\"";
}
std::string tip(std::string_view amount) {
    return R"("kind":"tip","amount":")" + std::string(amount) + "\"";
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
    // The scripted server on a file of its own, as in setup_rules_tests.cpp.
    void openFile(const QByteArray &bytes) {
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
                "signed-in owner with an own file");
    }
    std::string progress() {
        return exchange(request("GET", "/api/v1/milestones/progress", auth()));
    }
    // One trial: the whole reply, no byte of the store changed, the same timer and progress.
    void quiet(const std::string &json, const std::string &reply) {
        const auto time = exchange(get(auth())), points = progress();
        const auto store = readBytes(db), log = readBytes(db + "-wal");
        const auto actual = trial(json).bytes;
        const auto storeAfter = readBytes(db), logAfter = readBytes(db + "-wal");
        QCOMPARE(bytes_of(actual), bytes_of(reply));
        QVERIFY(storeAfter == store && logAfter == log);
        QVERIFY(exchange(get(auth())) == time && progress() == points);
    }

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

#define REPLY(actual, expected) QCOMPARE(bytes_of(actual), bytes_of(expected))

// W10–W13. Every sample on the same rule, then the first one again: before the Start and twice on
// the paused timer.
void tries(const QByteArray &file, const std::vector<Sample> &samples) {
    TrialRig r;
    r.openFile(file);
    for (const auto &one : samples)
        REPLY(r.trial(one.request()).bytes, one.reply());
    const auto request = samples.front().request(), reply = samples.front().reply();
    r.quiet(request, reply);
    QVERIFY(!QTest::currentTestFailed() && r.startTimer());
    r.now = {2000, 3000};
    QVERIFY(r.manual(true, "02"));
    for (int i = 0; i < 2; ++i) {
        QCOMPARE(r.mainTime(true), 3598000);
        r.quiet(request, reply);
        QVERIFY(!QTest::currentTestFailed());
        const auto shown = r.progress();
        const auto points =
            QJsonDocument::fromJson(bytes_of(shown.substr(shown.find("\r\n\r\n") + 4))).object();
        QCOMPARE(points["score_micro_points"].toString(), "0");
        QCOMPARE(points["completed_count"].toString(), "0");
    }
    QCOMPARE(r.mainTime(true), 3598000);
}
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
        QVERIFY(r.exchange(offer) == ok_reply(expected_offer::body()));
    }
    // #1680. The four samples beside the Bits.
    void W10() {
        tries(ruleFile("subscription",
                       {text("provider", "twitch"), text("subscription_tier", "1000"),
                        text("subscription_classification", "new")},
                       {action("time", "60000")}),
              {{R"("kind":"new_subscription","tier":"1000")", "1", "60000", "3660000", "0"},
               missed(R"("kind":"new_subscription","tier":"3000")")});
    }
    // Each fixed effect rounds on its own, half to even: 1500.5 down and 2500001.5 up.
    void W11() {
        tries(ruleFile("subscription",
                       {text("provider", "twitch"), text("subscription_tier", "3000"),
                        text("subscription_classification", "resub")},
                       {action("time", "1500.5"), action("score", "2500001.5", true)}),
              {{R"("kind":"reported_resub","tier":"3000")", "1", "1500", "3601500", "2500002"},
               missed(R"("kind":"reported_resub","tier":"1000")")});
    }
    void W12() {
        const QJsonObject five{{"field", "gift_count"}, {"op", "at_least"}, {"value", 5}};
        tries(ruleFile("gift_bundle",
                       {text("provider", "twitch"), text("subscription_tier", "3000"),
                        QJsonObject{{"count", five}}},
                       {action("time", "5000"), action("score", "2500000", true)}, 3600000),
              {{bundle("3000", "5"), "1", "0", "3600000", "2500000", true},
               missed(bundle("3000", "4")),
               missed(bundle("1000", "5")),
               {bundle("3000", "1000000"), "1", "0", "3600000", "2500000", true}});
    }
    void W13() {
        const auto met = [](std::string_view amount) {
            return Sample{tip(amount), "1", "5000", "3605000", "2500000"};
        };
        // The last amount is the largest one: 256 digits at the exponent 256.
        tries(tipFile("EUR"), {met("4.20"), missed(tip("4.19999999999999999999")), met("420e-2"),
                               met(std::string(256, '9') + "e+256")});
    }
    void W16() {
        TrialRig r;
        r.openFile(tipFile("CAD"));
        const auto unknown =
            ok_reply(R"({"simulated":true,"disposition":"not_simulated","reason":"missing_fact"})");
        REPLY(r.trial('{' + tip("4.20") + '}').bytes, unknown);
        for (int i = 0; i < 2; ++i) {
            r.quiet('{' + tip("4.20") + '}', unknown);
            QVERIFY(!QTest::currentTestFailed());
        }
    }
    void W17() {
        TrialRig r;
        r.open();
        const std::string good = R"({"kind":"gift_bundle","tier":"3000","gift_count":"5"})",
                          other(64, 'b');
        const auto send = [&](const std::string &json, std::string_view lines = {}) {
            return r.exchange(TrialRig::post_json(trialPath, json, lines));
        };
        REPLY(send(good), unauthorized);
        r.addAccount(other);
        REPLY(send(good, bearer(other)), forbidden);
        REPLY(send(good, r.auth() + origin_line), forbidden);
        QVERIFY(r.logout(r.auth()) == ok_reply("{}"));
        REPLY(send(good, r.auth()), unauthorized);

        // Everything below is refused or accepted before the credentials count.
        const auto paid = [](const std::string &amount) { return '{' + tip(amount) + '}'; };
        for (const auto &json :
             {std::string(R"({"kind":"new_subscription","tier":"2000"})"),
              std::string(R"({"kind":"gift_bundle","tier":"3000","gift_count":"1"})"),
              paid("1e" + std::string(510, '0')), paid(std::string(256, '9') + "e+256")})
            REPLY(send(json), unauthorized);
        REPLY(send(paid("1e" + std::string(511, '0'))),
              failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));

        std::vector<QJsonObject> bad;
        const auto gifts = QJsonDocument::fromJson(bytes_of(good)).object();
        const QJsonObject tipped{{"kind", "tip"}, {"amount", "4.20"}};
        for (const auto &whole :
             {QJsonObject{{"kind", "new_subscription"}, {"tier", "1000"}},
              QJsonObject{{"kind", "reported_resub"}, {"tier", "1000"}}, gifts, tipped})
            for (const auto &key : whole.keys()) {
                auto one = whole;
                one.remove(key);
                bad.push_back(one);
                for (const auto &value : {QJsonValue(QJsonValue::Null), QJsonValue(5)}) {
                    one[key] = value;
                    bad.push_back(one);
                }
            }
        const auto with = [&](QJsonObject whole, const char *key,
                              std::initializer_list<const char *> values) {
            for (const auto *value : values) {
                whole[key] = value;
                bad.push_back(whole);
            }
        };
        with(gifts, "kind", {"renewal", "gift_recipient", "foreign_tip", "Gift_Bundle"});
        with(gifts, "tier", {"Prime", "01000", "4000"});
        with(gifts, "gift_count", {"0", "01", "1000001", "-1", "1.5"});
        const std::string nines(257, '9');
        with(tipped, "amount",
             {"0", "-1", "01", "1,5", "1.", "1e", "1e+257", "1e-257", nines.c_str()});
        with(gifts, "bits", {"100"});
        with(gifts, "scope", {"live"});
        with(gifts, "amount", {"1"});
        with(gifts, "operation_id", {"01"});
        with(tipped, "currency", {"EUR"});
        with(tipped, "rate", {"1"});
        const auto invalid = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
        for (const auto &one : bad) {
            const auto json = QJsonDocument(one).toJson(QJsonDocument::Compact);
            QVERIFY2(send(json.toStdString()) == invalid, json.constData());
        }
        // The dry run of Rules keeps its Bits.
        REPLY(r.exchange(TrialRig::post_json("/api/v1/setup/rules/try", good, {})), invalid);
    }
    void W18() {
        TrialRig r;
        r.open();
        QVERIFY(r.startTimer());
        // The end of Main and then of Grace, each on the wake that is armed for it.
        for (const auto &[at, grace] : {std::pair{3600000, "120000"}, {3720000, "0"}}) {
            QVERIFY(r.wake);
            r.now = {at, at + 1000};
            std::exchange(r.wake, {})();
            const auto stored =
                QString("subathon_clock_checkpoint WHERE main_ms=0 AND grace_ms=") + grace;
            QVERIFY(QTest::qWaitFor([&] { return r.count(stored) == 1; }, 10000));
        }
        const auto over = ok_reply(R"({"lifecycle":"finished","phase":"grace","main_ms":"0",)"
                                   R"("grace_ms":"0","awaiting_confirmation":false,)"
                                   R"("pause_reasons":[],"observed_utc_ms":"3721000"})");
        REPLY(r.exchange(TrialRig::get(r.auth())), over);
        const Sample one{R"("kind":"new_subscription","tier":"1000")", "1", "60000", "3660000",
                         "0"};
        r.quiet(one.request(), one.reply());
        QVERIFY(!QTest::currentTestFailed());
        REPLY(r.exchange(TrialRig::get(r.auth())), over);
    }
};
QTEST_GUILESS_MAIN(SetupTrialTests)
#include "setup_trial_tests.moc"
