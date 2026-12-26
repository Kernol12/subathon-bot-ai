// SPDX-License-Identifier: GPL-3.0-or-later
// http-api-setup-rules-v1, examples Y01–Y14 of the read (#1729) and Z01–Z19 of the dry run (#1730).
// Expected bytes come from the contract, never from the program.
#include "assembly_fixture.hpp"
#include "program/setup_rules.hpp"
#include "program/setup_trial.hpp"
#include <subathon/server/arrival_rule_configuration.hpp>

using namespace assembly;
namespace {
constexpr auto rulesPath = "/api/v1/setup/rules"sv, tryPath = "/api/v1/setup/rules/try"sv;
constexpr auto hundred = R"({"bits":"100"})"sv;

QByteArray readFile(const QString &path) {
    QFile input(path);
    require(input.open(QIODevice::ReadOnly), "read fixture");
    return input.readAll();
}
// Changes one place of a text and nothing else.
QByteArray edit(QByteArray text, const QByteArray &from, const QByteArray &to) {
    require(text.count(from) == 1, "one place to change");
    return text.replace(from, to);
}

const QByteArray sample = readFile(API_009A_SAMPLE);
// The package example: the rules of the sample.
const QByteArray example = readFile(SETUP_EXAMPLES "/setup-rules.json").trimmed();

// The version of the settings in the reply: the file or, after a save, the file with its timer
// value replaced (server_file_configuration.hpp, VERSION).
QByteArray version(const QByteArray &file) {
    return ("server-file/2/" + QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex())
        .toHex();
}
// The example for a file with the same rules.
QByteArray rulesOf(const QByteArray &file) { return edit(example, version(sample), version(file)); }

// Rules are written once, with a mark at each difference between file and reply (contract §2):
// #1# is an integer and @main@ an identifier. Every other byte is the same in both.
QByteArray text(const QByteArray &marked, bool reply) {
    QByteArray out;
    const auto parts = marked.split('@');
    for (qsizetype i = 0; i < parts.size(); ++i)
        out += i % 2 ? '"' + (reply ? parts[i].toHex() : parts[i]) + '"' : parts[i];
    return out.replace("#", reply ? "\"" : "");
}
QByteArray withRules(const QByteArray &definitions) {
    const QByteArray key = "\"definitions\": ";
    return sample.first(sample.indexOf(key) + key.size()) + text(definitions, false) + "}}";
}
QByteArray expected(const QByteArray &definitions) {
    return R"({"configuration_ref":")" + version(withRules(definitions)) +
           R"(","maximum_chain_depth":"32","maximum_generated_events":"256","definitions":)" +
           text(definitions, true) + '}';
}
api_negotiation::Reply shown(const QByteArray &definitions) {
    return pg::setup_rules::reply(
        std::get<ServerFileConfiguration>(decode_server_file(withRules(definitions))));
}
void check(const QByteArray &definitions) {
    const auto reply = shown(definitions);
    QCOMPARE(reply.status, 200);
    QCOMPARE(bytes_of(reply.body), expected(definitions));
}

QByteArray action(const QByteArray &ref, const QByteArray &fixed, bool score = false) {
    return R"({"action_ref":@)" + ref + R"(@,"version_ref":@1@,"delta":{"unit":")" +
           (score ? "micro_points" : "milliseconds") + R"(","target_ref":)" +
           (score ? "@track@" : "@main@") + R"(,"fixed":")" + fixed + "\"}}";
}
QByteArray rule(const QByteArray &ref, const QByteArray &priority, const QByteArray &condition,
                const QByteArray &triggers, const QByteArray &actions) {
    return R"({"rule_ref":@)" + ref + R"(@,"version_ref":@2@,"name":"n","description":"",)" +
           R"("enabled":true,"priority":#)" + priority +
           R"(#,"exclusive_group_ref":null,"excluded_rule_refs":[],"common_condition":[)" +
           condition + R"(],"triggers":[)" + triggers + R"(],"actions":[)" + actions + "]}";
}
const QByteArray cheer = R"({"kind":"cheer","condition":[]})";
const QByteArray escaped = "\"a\\\"b\\\\c\\nd\\u0001é\"";

// The dry run, contract §5. The package example is the sample with 100 Bits.
const QByteArray tried = readFile(SETUP_EXAMPLES "/setup-rules-try.json").trimmed();

// The parts of an expected reply, with the marks of text(). An action is `limited` when it got
// less than it asked for, because only the maximum of the timer cuts one.
QByteArray sums(const QByteArray &matched, const QByteArray &delta, const QByteArray &after,
                bool limited = false, const QByteArray &score = "0") {
    return R"({"matched_rules":#)" + matched + R"(#,"main_delta_ms":#)" + delta +
           R"(#,"main_after_ms":#)" + after + R"(#,"score_delta_micro_points":#)" + score +
           R"(#,"limited":)" + (limited ? "true}" : "false}");
}
QByteArray got(const QByteArray &ref, const QByteArray &asked, const QByteArray &given,
               const QByteArray &unit = "milliseconds") {
    return R"({"action_ref":@)" + ref + R"(@,"unit":")" + unit + R"(","requested":#)" + asked +
           R"(#,"applied":#)" + given + R"(#,"limited":)" + (asked == given ? "false}" : "true}");
}
QByteArray points(const QByteArray &ref, const QByteArray &units) {
    return got(ref, units, units, "micro_points");
}
QByteArray decided(const QByteArray &ref, const QByteArray &decision, const QByteArray &by = "",
                   const QByteArray &actions = "") {
    return R"({"rule_ref":@)" + ref + R"(@,"decision":")" + decision + R"(","blocked_by":)" +
           (by.isEmpty() ? "null" : '@' + by + '@') + R"(,"actions":[)" + actions + "]}";
}
QByteArray ran(const QByteArray &ref, const QByteArray &actions = got("t", "60000", "60000")) {
    return decided(ref, "selected", "", actions);
}

// One run without a server and its expected reply.
struct Try {
    QByteArray file, rules, totals, reason = "null", ties = "", bits = "100";
    std::size_t memory = pg::setup::trial_limits.owned_bytes;

    QByteArray body() const {
        return R"({"simulated":true,"bits":")" + bits + R"(","configuration_ref":")" +
               version(file) + R"(","reason":)" + reason + R"(,"totals":)" + text(totals, true) +
               R"(,"rules":)" + (rules == "null" ? rules : text('[' + rules + ']', true)) +
               R"(,"priority_ties":[)" + text(ties, true) + "]," +
               R"("not_covered":["other_events","live_state","permissions","milestones","providers"]})";
    }
    api_negotiation::Reply run(decltype(pg::setup::try_rules) &view = pg::setup::try_rules) const {
        auto limits = pg::setup::trial_limits;
        limits.owned_bytes = memory;
        return view(std::get<ServerFileConfiguration>(decode_server_file(file)), bits.toUInt(),
                    limits);
    }
};
QByteArray capped(const QByteArray &file, const QByteArray &maximum) {
    return edit(file, R"("maximum_main_ms": null)", R"("maximum_main_ms": )" + maximum);
}
// Rules for every cheer, by default with 60000 ms.
QByteArray plain(const QByteArray &ref, const QByteArray &priority = "0",
                 const QByteArray &actions = action("t", "60000"),
                 const QByteArray &condition = "") {
    return rule(ref, priority, condition, cheer, actions);
}
QByteArray grouped(const QByteArray &ref, const QByteArray &priority = "0") {
    return edit(plain(ref, priority), R"("exclusive_group_ref":null)",
                R"("exclusive_group_ref":@one@)");
}
QByteArray off(const QByteArray &rule) {
    return edit(rule, R"("enabled":true)", R"("enabled":false)");
}

// The runs of the rows Z02 to Z07, each with the numbers of the contract.
std::vector<Try> runs(int row) {
    const auto file = [](const QByteArray &rules) { return withRules('[' + rules + ']'); };
    const auto acts = [&](const QByteArray &actions) { return file(plain("a", "0", actions)); };
    const QByteArray start = "3600000", null = "null",
                     name = R"({"text":{"field":"actor_display_name","op":"equal","value":"v"}})",
                     missing = R"("missing_fact")", unsupported = R"("unsupported_rule")",
                     limit = R"("limit_reached")";
    const auto none = sums("0", "0", start), minute = sums("1", "60000", "3660000");
    if (row == 2)
        return {{sample, decided("sub", "condition_no_match"), none, null, "", "99"}};
    if (row == 3)
        return {{acts(action("p", "9007199254740993", true)),
                 ran("a", points("p", "9007199254740993")),
                 sums("1", "0", start, false, "9007199254740993")},
                {acts(action("p", "0.4", true) + ',' + action("q", "2.5", true) + ',' +
                      action("r", "3.5", true)),
                 ran("a", points("p", "0") + ',' + points("q", "2") + ',' + points("r", "4")),
                 sums("1", "0", start, false, "6")},
                {acts(action("t", "-0.4")), ran("a", got("t", "0", "0")), sums("1", "0", start)},
                {QByteArray(sample).replace("\"main\"", "\"a timer\""),
                 ran("sub", got("add", "60000", "60000")), minute}};
    if (row == 4)
        return {{capped(sample, "3610000"), ran("sub", got("add", "60000", "10000")),
                 sums("1", "10000", "3610000", true)},
                {capped(file(plain("low") + ',' + plain("high", "1")), "3700000"),
                 ran("low", got("t", "60000", "40000")) + ',' + ran("high"),
                 sums("2", "100000", "3700000", true)},
                {capped(acts(action("t", "60000") + ',' + action("u", "17")), "3610000"),
                 ran("a", got("t", "60000", "10000") + ',' + got("u", "17", "0")),
                 sums("1", "10000", "3610000", true)}};
    if (row == 5) {
        const auto unknown = plain("a", "0", action("t", "60000"), name);
        return {{file(unknown + ',' + plain("b")),
                 decided("a", "condition_unknown") + ',' + decided("b", "selected"), null, missing},
                {file(plain("a", "0", action("t", "60000"), R"({"not":#1#},)" + name)),
                 decided("a", "condition_unknown"), null, missing},
                {file(off(unknown)), decided("a", "disabled"), none}};
    }
    if (row == 6) {
        const auto winner = edit(grouped("win", "1"), R"("excluded_rule_refs":[])",
                                 R"("excluded_rule_refs":[@ex@])");
        const auto pair = grouped("a") + ',' + grouped("b");
        return {{file(off(plain("off")) + ',' + plain("ex") + ',' + grouped("lose") + ',' + winner),
                 decided("off", "disabled") + ',' + decided("ex", "excluded", "win") + ',' +
                     decided("lose", "exclusive_group", "win") + ',' + ran("win"),
                 minute},
                {file(grouped("ex") + ',' + winner),
                 decided("ex", "excluded", "win") + ',' + ran("win"), minute},
                {file(pair), ran("a") + ',' + decided("b", "exclusive_group", "a"), minute, null,
                 "[@a@,@b@]"},
                {file(pair + ',' + grouped("c", "1")),
                 decided("a", "exclusive_group", "c") + ',' + decided("b", "exclusive_group", "c") +
                     ',' + ran("c"),
                 minute, null, "[@a@,@b@]"},
                // Two rules block c: a by the group and b, which ranks lower, by exclusion.
                {file(grouped("a", "30") + ',' +
                      edit(plain("b", "20"), R"("excluded_rule_refs":[])",
                           R"("excluded_rule_refs":[@c@])") +
                      ',' + grouped("c", "10")),
                 ran("a") + ',' + ran("b") + ',' + decided("c", "exclusive_group", "a"),
                 sums("2", "120000", "3720000")}};
    }
    const auto chosen = decided("a", "selected");
    return {{acts(action("t", "-60000")), chosen, null, unsupported},
            {acts(action("t", "60000") + ',' + action("u", "-1")), chosen, null, unsupported},
            {file(grouped("a") + ',' + grouped("b")), null, null, limit, "", "100", 1},
            {acts(action("t", "9223372036854775807")), chosen, null, limit}};
}
std::string plainly(const api_negotiation::Reply &reply) {
    return std::to_string(reply.status) + ' ' + reply.body;
}
// Shows a wrong case and goes on, so that one run of a row shows each of them.
bool same(const char *name, const std::string &actual, const std::string &expected) {
    if (actual != expected)
        qInfo("%s: %s\ninstead of: %s", name, actual.c_str(), expected.c_str());
    return actual == expected;
}
bool runAs(const std::vector<Try> &cases) {
    bool good = true;
    for (const auto &t : cases)
        good &= same("run", plainly(t.run()), "200 " + t.body().toStdString());
    return good;
}
QJsonObject members(const std::string &reply) {
    return QJsonDocument::fromJson(bytes_of(reply.substr(reply.find('{')))).object();
}
auto settings(const ServerFileConfiguration &f) {
    std::vector<std::pair<std::string, qint64>> targets;
    for (const auto &target : f.milestones.targets)
        targets.emplace_back(target.milestone_ref, target.target_micro_points);
    const auto &[ref, initial, maximum, timer] = f.timer;
    return std::tuple(f.configuration_ref, f.file_ref, f.rules_document, f.file_document,
                      encode_rule_configuration(f.rules), f.currency, ref, initial, maximum,
                      timer.end_mode, timer.grace_duration_ms, timer.grace_reuse,
                      timer.hard_end_utc_ms, f.streamelements_settlement, f.milestones.track_ref,
                      targets, f.streamelements_channel_id, f.twitch_installation_callback_url);
}

struct RulesRig : AssemblyRig {
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    std::string rules(std::string_view lines) {
        return wire(request("GET", rulesPath, lines)).bytes;
    }
    std::string rules() { return rules(auth()); }
    std::string run(std::string_view lines, std::string_view body = hundred) {
        return wire(post_json(tryPath, body, lines)).bytes;
    }
    std::string run() { return run(auth()); }
    bool runs(const char *name, const QByteArray &body = tried) {
        return same(name, run(), ok_reply(body.toStdString()));
    }
    // The shipped server, a process of its own, on `bytes`.
    bool bootFile(const QByteArray &bytes) {
        file = dir.filePath("rules-" + QString::number(launchIndex) + ".json");
        config = bytes;
        writeOnce(file, config);
        return boot(true, {}, [&] { return diagnostics.contains("Twitch setup unavailable"); });
    }
    void first(const QByteArray &bytes) {
        require(bootFile(bytes) && libraryOwner() && signIn(),
                "signed-in owner of the shipped server");
    }
};
} // namespace

#define REPLY(actual, expected) QCOMPARE(bytes_of(actual), bytes_of(expected))
#define RULES(actual, body) REPLY(actual, ok_reply((body).toStdString()))

class SetupRulesTests final : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void Y01() {
        RulesRig r;
        r.open();
        RULES(r.rules(), example);
    }
    void Y02() {
        const QByteArray condition =
            R"({"all":[#1#,#2#,#3#]},{"any":[#4#,#5#,#6#,#7#]},{"not":#8#},)"
            R"({"any":[#9#,#10#,#11#,#12#,#13#,#14#,#15#,#16#,#17#,#18#,#19#]},)"
            R"({"text":{"field":"provider","op":"equal","value":"twitch"}},)"
            R"({"text":{"field":"source_account","op":"not_equal","value":"7"}},)"
            R"({"text":{"field":"connection_ref","op":"equal","value":"c"}},)"
            R"({"text":{"field":"actor_display_name","op":"equal","value":""}},)"
            R"({"flag":{"field":"paused","op":"not_equal","value":true}},)"
            R"({"integer":{"field":"source_utc_ms","op":"equal","value":#1#}},)"
            R"({"integer":{"field":"arrival_utc_ms","op":"not_equal","value":#2#}},)"
            R"({"integer":{"field":"main_remaining_ms","op":"less","value":#3#}},)"
            R"({"integer":{"field":"grace_remaining_ms","op":"at_most","value":#4#}},)"
            R"({"integer":{"field":"score_micro_points","op":"greater","value":#-5#}},)"
            R"({"actor":{"provider":"p","source_account":"s","actor_id":"a","op":"not_equal"}},)"
            R"({"timer_lifecycle":{"value":"ready","op":"equal"}},)"
            R"({"timer_lifecycle":{"value":"active","op":"not_equal"}},)"
            R"({"timer_lifecycle":{"value":"finished","op":"equal"}},)"
            R"({"countdown_phase":{"value":"main","op":"equal"}},)"
            R"({"countdown_phase":{"value":"grace","op":"not_equal"}})";
        const QByteArray triggers =
            R"({"kind":"subscription","condition":[{"any":[#1#,#2#,#3#]},)"
            R"({"text":{"field":"subscription_tier","op":"equal","value":"1000"}},)"
            R"({"text":{"field":"subscription_classification","op":"equal","value":"new"}},)"
            R"({"money":{"field":"subscription_valuation","op":"at_least","amount":"4","currency":"EUR"}}]},)"
            R"({"kind":"gift_bundle","condition":[{"count":{"field":"gift_count","op":"at_least","value":#5#}}]},)"
            R"({"kind":"cheer","condition":[{"count":{"field":"bits","op":"less","value":#100#}}]},)"
            R"({"kind":"payment_received","condition":[{"all":[#1#,#2#,#3#,#4#,#5#]},)"
            R"({"text":{"field":"payment_kind","op":"equal","value":"tip"}},)"
            R"({"money":{"field":"source_amount","op":"greater","amount":"5","currency":"USD"}},)"
            R"({"payment_evidence":{"value":"unconfirmed","op":"equal"}},)"
            R"({"payment_evidence":{"value":"confirmed","op":"not_equal"}},)"
            R"({"payment_evidence":{"value":"not_applicable","op":"equal"}}]},)"
            R"({"kind":"payment_confirmed","condition":[]},{"kind":"refund","condition":[]},)"
            R"({"kind":"support_aggregate_change","condition":[)"
            R"({"money":{"field":"aggregate_amount","op":"at_most","amount":"6","currency":"EUR"}}]},)"
            R"({"kind":"chat_command","condition":[{"any":[#1#,#2#,#3#,#4#,#5#,#6#]},)"
            R"({"text":{"field":"command_ref","op":"equal","value":"go"}},)"
            R"({"flag":{"field":"chat_broadcaster","op":"equal","value":true}},)"
            R"({"flag":{"field":"chat_moderator","op":"equal","value":false}},)"
            R"({"flag":{"field":"chat_vip","op":"equal","value":true}},)"
            R"({"flag":{"field":"chat_subscriber","op":"equal","value":true}},)"
            R"({"flag":{"field":"chat_unsubscribed","op":"equal","value":true}}]},)"
            R"({"kind":"manual_adjustment","condition":[)"
            R"({"integer":{"field":"adjustment_ms","op":"greater","value":#0#}}]},)"
            R"({"kind":"schedule","condition":[)"
            R"({"text":{"field":"schedule_ref","op":"equal","value":"s"}}]},)"
            R"({"kind":"timer_expiry","condition":[{"any":[#1#,#2#,#3#,#4#,#5#,#6#]},)"
            R"({"timer_transition":{"value":"main_expired","op":"equal"}},)"
            R"({"timer_transition":{"value":"grace_started","op":"equal"}},)"
            R"({"timer_transition":{"value":"grace_expired","op":"equal"}},)"
            R"({"timer_transition":{"value":"confirmation_required","op":"equal"}},)"
            R"({"timer_transition":{"value":"hard_end_reached","op":"equal"}},)"
            R"({"timer_transition":{"value":"finished","op":"equal"}}]},)"
            R"({"kind":"milestone_completion","condition":[)"
            R"({"text":{"field":"milestone_ref","op":"equal","value":"m1"}}]},)"
            R"({"kind":"modifier_activation","condition":[)"
            R"({"text":{"field":"modifier_ref","op":"equal","value":"x"}}]},)"
            R"({"kind":"modifier_expiry","condition":[]},{"kind":"named_event","condition":[)"
            R"({"text":{"field":"event_name","op":"equal","value":"e"}}]})";
        check('[' +
              rule("b", "0", condition, triggers, action("t", "1") + ',' + action("p", "2", true)) +
              ',' + rule("a", "1", "", cheer + ',' + cheer, "") + ']');
    }
    void Y03() {
        const QByteArray count =
            R"({"kind":"cheer","condition":[{"count":{"field":"bits","op":"equal","value":#18446744073709551615#}}]})";
        const QByteArray amount =
            R"({"kind":"refund","condition":[{"money":{"field":"source_amount","op":"equal","amount":"1.50","currency":"EUR"}}]})";
        check('[' +
              rule("low", "-9223372036854775808", "", count,
                   action("x", "-0.4") + ',' + action("y", "0") + ',' +
                       action("z", "9007199254740993", true)) +
              ',' + rule("high", "9223372036854775807", "", amount, "") + ']');
    }
    void Y04() {
        auto off = rule("off", "1", "", cheer, action("t", "1"));
        off = edit(off, "\"n\"", escaped);
        off = edit(off, "\"\"", escaped);
        off = edit(off, R"("enabled":true)", R"("enabled":false)");
        off = edit(off, R"("exclusive_group_ref":null)", R"("exclusive_group_ref":@one@)");
        off = edit(off, R"("excluded_rule_refs":[])", R"("excluded_rule_refs":[@on@])");
        const QByteArray definitions = '[' + off + ',' + rule("on", "0", "", cheer, "") + ']';
        const auto reply = shown(definitions);
        QCOMPARE(reply.status, 200);
        QVERIFY(std::ranges::none_of(reply.body, [](unsigned char c) { return c < 0x20; }));
        const auto parsed = QJsonDocument::fromJson(bytes_of(reply.body));
        QVERIFY(parsed.isObject());
        QCOMPARE(parsed, QJsonDocument::fromJson(expected(definitions)));
    }
    void Y05() { check("[]"); }
    void Y06() {
        QByteArray actions;
        for (int i = 1000; i < 1570; ++i)
            actions += (i > 1000 ? "," : "") + action(QByteArray::number(i), "1");
        const auto filled = [&](qsizetype size) {
            const auto described = '"' + QByteArray(size, 'x') + '"';
            return '[' + edit(rule("r", "0", "", cheer, actions), "\"\"", described) + ']';
        };
        const auto room = 65536 - expected(filled(0)).size();
        QVERIFY2(0 < room && room < 4096, qPrintable(QString::number(room)));
        check(filled(room));
        const auto over = shown(filled(room + 1));
        QCOMPARE(over.status, 503);
        QCOMPARE(over.body, R"({"code":"unavailable","correlation_id":null})");
    }
    void Y07() {
        RulesRig r;
        r.first(sample);
        RULES(r.rules(), example);
        constexpr auto longer =
            R"({"initial_main_ms":"3500000","maximum_main_ms":"3510000","hard_end_utc_ms":null,)"
            R"("end_mode":"grace","grace_duration_ms":"120000","grace_reuse":"fresh",)"
            R"("operation_id":"0a01","expected_revision":"0"})"sv;
        REPLY(r.wire(RulesRig::post_json("/api/v1/setup/time/save", longer, r.auth())).bytes,
              ok_reply(R"({"revision":"1"})"));
        const auto timer =
            r.value("SELECT document FROM subathon_setup_sections").toString().toUtf8();
        const auto inForce = [&](const QByteArray &file) {
            const auto begin = file.indexOf("\"timer\": ") + 9;
            return file.first(begin) + timer + file.sliced(file.indexOf('}', begin) + 1);
        };
        RULES(r.rules(), rulesOf(inForce(sample)));
        // The same values once more: another revision of the timer, the same settings in force.
        const auto again =
            edit(edit(QByteArray::fromStdString(std::string(longer)), "0a01", "0a02"),
                 "revision\":\"0\"", "revision\":\"1\"")
                .toStdString();
        REPLY(r.wire(RulesRig::post_json("/api/v1/setup/time/save", again, r.auth())).bytes,
              ok_reply(R"({"revision":"2"})"));
        RULES(r.rules(), rulesOf(inForce(sample)));
        QVERIFY(r.shutdown());
        r.closeReader();
        const auto changed = edit(sample, "\"60000\"", "\"5000\"");
        QVERIFY(r.bootFile(changed));
        RULES(r.rules(), edit(rulesOf(inForce(changed)), "\"60000\"", "\"5000\""));
        QVERIFY(r.shutdown());
    }
    void Y08() {
        RulesRig r;
        r.open();
        RULES(r.rules(), example);
        QVERIFY(r.startTimer());
        RULES(r.rules(), example);
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(l04)); // the clock stands
        RULES(r.rules(), example);
    }
    void Y09() {
        RulesRig r;
        r.open();
        // A second signed-in account B: its session is the owner's under another token.
        const std::string token(64, 'b');
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(token));
        const auto hex = QByteArray(reinterpret_cast<const char *>(digest.data()), 32).toHex();
        r.exec("INSERT INTO subathon_accounts VALUES(X'49',X'42',1,X'45',X'52')");
        r.exec("INSERT INTO subathon_account_sessions SELECT installation_ref,X'42',X'5342',"
               "installation_epoch_ref,X'45',X'52',digest_format,X'" +
               hex +
               "',state,retention,lifetime_started_utc_ms,authenticated_utc_ms,expires_utc_ms "
               "FROM subathon_account_sessions LIMIT 1");
        REPLY(r.rules(""), unauthorized);
        REPLY(r.rules(bearer(token)), forbidden);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        RULES(r.rules(), example);
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        REPLY(r.rules(), unauthorized);
    }
    void Y10() {
        // Every reply is collected first, so that one run shows all three.
        std::string replies;
        for (const auto &[section, document] : std::vector<std::pair<QString, QByteArray>>{
                 {"rules", "{}"},
                 {"timer", "{}"},
                 {"timer", R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                           R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                           R"("hard_end_utc_ms":null})"}}) {
            RulesRig r;
            r.first(sample);
            RULES(r.rules(), example);
            r.exec("INSERT INTO subathon_setup_sections VALUES(X'49','" + section + "',1,CAST(X'" +
                   document.toHex() + "' AS TEXT),X'41',500)");
            replies += r.rules();
        }
        REPLY(replies, unavailable + unavailable + unavailable);
    }
    void Y11() {
        RulesRig r;
        r.open();
        const auto repeated = [&] {
            const auto db = readFile(r.db), wal = readFile(r.db + "-wal");
            for (int i = 0; i < 3; ++i)
                RULES(r.rules(), example);
            QVERIFY(readFile(r.db) == db && readFile(r.db + "-wal") == wal);
        };
        repeated();
        QVERIFY(r.startTimer());
        repeated();
    }
    void Y12() {
        RulesRig r;
        auto file = edit(sample, "Subscription or cheer", "SecretRule");
        file = edit(file, "\"sub\"", "\"SecretRef\"").replace("\"main\"", "\"SecretTimer\"");
        r.first(file);
        const auto reply = r.rules();
        QVERIFY(r.shutdown());
        auto named = edit(rulesOf(file), "Subscription or cheer", "SecretRule");
        named = edit(named, "\"737562\"", '"' + QByteArray("SecretRef").toHex() + '"');
        named = edit(named, "\"6d61696e\"", '"' + QByteArray("SecretTimer").toHex() + '"');
        RULES(reply, named);
        const auto log = r.diagnostics + r.server.process.readAllStandardError() +
                         r.server.process.readAllStandardOutput();
        QVERIFY(log.contains("listening "));
        for (const auto &marker :
             {QByteArray("Secret"), QByteArray("Secret").toHex(), version(file), bytes_of(r.token)})
            QVERIFY(!log.contains(marker));
    }
    void Y13() {
        const auto offer =
            post("/api/v1/negotiate",
                 R"({"supported_versions":["api.v1"],"required_capabilities":[]})", false);
        {
            RulesRig r;
            r.configure();
            QVERIFY(r.boot(false));
            REPLY(r.wire(offer).bytes,
                  ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            QVERIFY(r.shutdown());
        }
        RulesRig r;
        pending_store(r.db);
        r.open();
        REPLY(r.exchange(RulesRig::get(r.auth())), unavailable); // the pending review
        RULES(r.rules(), example);
        REPLY(
            r.exchange(offer),
            ok_reply(R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1",)"
                     R"("api.timer-lifecycle.v1","api.owner-setup.v1","api.login.v1",)"
                     R"("api.setup-status.v1","api.setup-trial.v1","api.provider-status.v1",)"
                     R"("api.overlay-links.v1","api.twitch-setup.v1",)"
                     R"("api.streamelements-setup.v1","api.contribution-review.v1",)"
                     R"("api.setup-time.v1","api.setup-rules.v1"]})"));
    }
    void Y14() {
        RulesRig r;
        r.open();
        const auto read = [&] { return r.ending(request("GET", rulesPath, r.auth())); };
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(read(), refused_at_once);
        QVERIFY(queue.drain());
        RULES(r.rules(), example);
        r.lose_next_commit();
        QCOMPARE(read(), closed_at_once);
    }

    void Z01() {
        bool good =
            same("direct", plainly(Try{sample, "", ""}.run()), "200 " + tried.toStdString());
        RulesRig r;
        r.open();
        good &= r.runs("route");
        QVERIFY(good);
    }
    void Z02() { QVERIFY(runAs(runs(2))); }
    void Z03() { QVERIFY(runAs(runs(3))); }
    void Z04() { QVERIFY(runAs(runs(4))); }
    void Z05() { QVERIFY(runAs(runs(5))); }
    void Z06() { QVERIFY(runAs(runs(6))); }
    void Z07() { QVERIFY(runAs(runs(7))); }
    void Z08() {
        bool good = true;
        for (int row = 2; row <= 7; ++row)
            for (const auto &t : runs(row)) {
                const auto trial = t.run(pg::setup::trial), dry = t.run();
                const auto seen = members(dry.body);
                auto totals = members(trial.body);
                QCOMPARE(totals["simulated"], true);
                const auto reason = totals["reason"].toString(); // empty with numbers
                for (const auto *key :
                     {"simulated", "bits", "disposition", "reason", "not_covered"})
                    totals.remove(key);
                if (trial.status != 200 || dry.status != 200 ||
                    seen["totals"].toObject() != totals || seen["reason"].toString() != reason ||
                    (!reason.isEmpty() && bytes_of(dry.body).contains("requested"))) {
                    good = false;
                    qInfo("dry run: %s\nand trial: %s", plainly(dry).c_str(),
                          plainly(trial).c_str());
                }
            }
        QVERIFY(good);
    }
    void Z09() {
        const auto filled = [](qsizetype size) {
            QByteArray asked = action("1000", "1"), given = got("1000", "1", "1");
            for (int i = 1001; i <= 1690; ++i) {
                const auto ref = QByteArray::number(i) + QByteArray(i == 1690 ? size : 0, 'x');
                asked += ',' + action(ref, "1");
                given += ',' + got(ref, "1", "1");
            }
            return Try{withRules('[' + plain("r", "0", asked) + ']'), ran("r", given),
                       sums("1", "691", "3600691")};
        };
        // One byte of a reference has two digits.
        auto t = filled((65536 - filled(0).body().size()) / 2);
        QCOMPARE(t.body().size(), 65536);
        bool good = runAs({t});
        t.bits = "1000";
        good &=
            same("over", plainly(t.run()), R"(503 {"code":"unavailable","correlation_id":null})");
        // One long reference that blocks 200 rules, so the reply would have 1.6 MB.
        auto blocked = grouped(QByteArray(4096, 'x'), "1");
        for (int i = 0; i < 200; ++i)
            blocked += ',' + grouped(QByteArray::number(i));
        good &= same("blocked", plainly(Try{withRules('[' + blocked + ']'), "", ""}.run()),
                     R"(503 {"code":"unavailable","correlation_id":null})");
        QVERIFY(good);
    }
    void Z10() {
        bool good = true;
        for (const auto &bytes :
             {sample, edit(sample, R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 0)")}) {
            const auto file = std::get<ServerFileConfiguration>(decode_server_file(bytes));
            const auto before = settings(file);
            good &= same("copy", plainly(pg::setup::try_rules(file, 100)),
                         "200 " + edit(tried, version(sample), version(bytes)).toStdString());
            QVERIFY(settings(file) == before);
        }
        QVERIFY(good);
    }
    void Z11() {
        RulesRig r;
        r.open();
        const auto state = [&] {
            const auto *file = r.program->configuration();
            return std::tuple(r.image("subathon_app_head"), r.count("subathon_app_jobs"),
                              r.count("subathon_receipts"), file, file->configuration_ref,
                              readFile(r.db), readFile(r.db + "-wal"));
        };
        bool good = true;
        const auto repeated = [&](std::string_view timer) {
            REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(timer));
            const auto before = state();
            for (int i = 0; i < 3; ++i)
                good &= r.runs("again");
            QVERIFY(state() == before);
            REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(timer));
        };
        repeated(l01);
        QVERIFY(r.startTimer());
        repeated(l02);
        QVERIFY(good);
    }
    void Z12() {
        bool good = true;
        {
            RulesRig r;
            r.open();
            QVERIFY(r.startTimer());
            r.now = {2000, 3000};
            QVERIFY(r.manual(true, "02") && r.manual(false, "03"));
            good &= r.runs("running");
            QCOMPARE(r.mainTime(false), 3598000);
        }
        RulesRig r;
        r.first(sample);
        good &= r.runs("before the restart");
        r.closeReader();
        QVERIFY(r.shutdown() && r.bootFile(sample));
        QCOMPARE(r.count("subathon_app_head"), 0);
        REPLY(r.wire(RulesRig::get(r.auth())).bytes, ok_reply(l01));
        QVERIFY(r.startTimer());
        const auto ms = r.mainTime(false);
        QVERIFY(good && ms > 0 && ms <= 3600000);
    }
    void Z13() {
        RulesRig r;
        r.first(sample);
        const auto ref = [&] {
            return members(r.rules())["configuration_ref"].toString().toLatin1();
        };
        QCOMPARE(ref(), version(sample));
        bool good = r.runs("before the save");
        constexpr auto shorter =
            R"({"initial_main_ms":"3500000","maximum_main_ms":"3510000","hard_end_utc_ms":null,)"
            R"("end_mode":"grace","grace_duration_ms":"120000","grace_reuse":"fresh",)"
            R"("operation_id":"0a01","expected_revision":"0"})"sv;
        REPLY(r.wire(RulesRig::post_json("/api/v1/setup/time/save", shorter, r.auth())).bytes,
              ok_reply(R"({"revision":"1"})"));
        QVERIFY(ref() != version(sample));
        const Try cut{sample, ran("sub", got("add", "60000", "10000")),
                      sums("1", "10000", "3510000", true)};
        good &= r.runs("after the save", edit(cut.body(), version(sample), ref()));
        QVERIFY(good);
    }
    void Z14() {
        RulesRig r;
        r.open();
        // A second signed-in account B, as in Y09.
        const std::string token(64, 'b');
        const auto digest = std::get<AccountSessionDigest>(prepare_account_session(token));
        const auto hex = QByteArray(reinterpret_cast<const char *>(digest.data()), 32).toHex();
        r.exec("INSERT INTO subathon_accounts VALUES(X'49',X'42',1,X'45',X'52')");
        r.exec("INSERT INTO subathon_account_sessions SELECT installation_ref,X'42',X'5342',"
               "installation_epoch_ref,X'45',X'52',digest_format,X'" +
               hex +
               "',state,retention,lifetime_started_utc_ms,authenticated_utc_ms,expires_utc_ms "
               "FROM subathon_account_sessions LIMIT 1");
        bool good = same("no session", r.run(""), unauthorized);
        good &= same("another account", r.run(bearer(token)), forbidden);
        good &= same("an origin", r.run(r.auth() + origin_line), forbidden);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        good &= r.runs("an old sign-in");
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        good &= same("after logout", r.run(), unauthorized);
        QVERIFY(good);
    }
    void Z15() {
        RulesRig r;
        r.open();
        const auto bad = [](const char *code) { return failure("HTTP/1.1 400 Bad Request", code); };
        std::vector<std::pair<std::string, std::string>> bodies{
            {R"({"bits":"100")", bad("invalid_json")},
            {R"({"bits":"\ud800"})", bad("invalid_encoding")},
            {edit(bytes_of(hundred), "100", QByteArray(513, '1')).toStdString(),
             failure("HTTP/1.1 413 Payload Too Large", "resource_limit")}};
        for (const auto *body : {R"({"bits":"0"})", R"({"bits":"1000001"})", R"({"bits":"01"})",
                                 R"({"bits":100})", "{}", R"({"bits":"100","operation_id":"01"})"})
            bodies.emplace_back(body, bad("invalid_primitive"));
        bool good = true;
        for (const auto &[body, reply] : bodies)
            for (const auto &lines : {r.auth(), std::string()}) // before the credentials
                good &= same(body.c_str(), r.run(lines, body), reply);
        QVERIFY(good);
    }
    void Z16() {
        bool good = true;
        for (const auto &[section, document] : std::vector<std::pair<QString, QByteArray>>{
                 {"rules", "{}"},
                 {"timer", "{}"},
                 {"timer", R"({"timer_ref":"main","initial_main_ms":9000,"maximum_main_ms":null,)"
                           R"("end_mode":"immediate","grace_duration_ms":1,"grace_reuse":"fresh",)"
                           R"("hard_end_utc_ms":null})"}}) {
            RulesRig r;
            r.first(sample);
            RULES(r.rules(), example);
            r.exec("INSERT INTO subathon_setup_sections VALUES(X'49','" + section + "',1,CAST(X'" +
                   document.toHex() + "' AS TEXT),X'41',500)");
            good &= same(document.constData(), r.run(), unavailable);
        }
        QVERIFY(good);
    }
    void Z17() {
        RulesRig r;
        pending_store(r.db);
        r.open();
        REPLY(r.exchange(RulesRig::get(r.auth())), unavailable); // the pending review
        QVERIFY(r.runs("pending"));
    }
    void Z18() {
        RulesRig r;
        r.open();
        const auto run = [&] {
            return r.ending(RulesRig::post_json(tryPath, hundred, r.auth())).toStdString();
        };
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        bool good = same("a full queue", run(), refused_at_once.toStdString());
        QVERIFY(queue.drain());
        r.lose_next_commit();
        good &= same("a lost commit", run(), closed_at_once.toStdString());
        QVERIFY(good);
    }
    void Z19() {
        RulesRig r;
        auto file = edit(sample, "Subscription or cheer", "SecretRule");
        file = edit(file, "\"sub\"", "\"SecretRef\"").replace("\"main\"", "\"SecretTimer\"");
        file = edit(file, "\"track\"", "\"SecretTrack\"");
        r.first(file);
        const auto reply = r.run();
        QVERIFY(r.shutdown());
        const auto log = r.diagnostics + r.server.process.readAllStandardError() +
                         r.server.process.readAllStandardOutput();
        QVERIFY(log.contains("listening "));
        for (const auto &marker :
             {QByteArray("Secret"), QByteArray("Secret").toHex(), version(file),
              QByteArray::fromHex(version(file)), bytes_of(r.token)})
            QVERIFY(!log.contains(marker));
        const auto named = edit(edit(tried, version(sample), version(file)), "737562",
                                QByteArray("SecretRef").toHex());
        QVERIFY(same("names", reply, ok_reply(named.toStdString())));
    }
};
QTEST_GUILESS_MAIN(SetupRulesTests)
#include "setup_rules_tests.moc"
