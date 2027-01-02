// SPDX-License-Identifier: GPL-3.0-or-later
// http-api-setup-rules-v1, examples Y01–Y14 of the read (#1729), Z01–Z19 of the dry run (#1730) and
// RD01–RD18 of one change that is not saved (#1760), RS01 and RS02 with saved rules (#1774) and
// RS03–RS16 of one change that is saved (#1761). S1 is the milestone name (#1793) and MS01–MS16 are
// the milestones that the owner saves (#1834, http-api-setup-milestones-v1). RA01–RA03 leave out
// the target of an action (#1837). LR01–LR13 try and save rules while the event runs (#1944).
// Expected bytes come from the contract, never from the program.
#include "assembly_fixture.hpp"
#include "expected_capabilities.hpp"
#include "program/setup_rules.hpp"
#include "program/setup_trial.hpp"
#include "program/timer_ports.hpp"
#include <QTcpSocket>
#include <subathon/server/arrival_rule_configuration.hpp>

using namespace assembly;
namespace {
constexpr auto rulesPath = "/api/v1/setup/rules"sv, tryPath = "/api/v1/setup/rules/try"sv,
               draftPath = "/api/v1/setup/rules/draft"sv, savePath = "/api/v1/setup/rules/save"sv,
               timePath = "/api/v1/setup/time"sv, timeSavePath = "/api/v1/setup/time/save"sv,
               goalsPath = "/api/v1/setup/milestones"sv,
               goalSavePath = "/api/v1/setup/milestones/save"sv;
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

// The version of the settings in the reply: the file or, after a save, the file with the saved
// values in place of its own (server_file_configuration.hpp, VERSION).
QByteArray version(const QByteArray &file) {
    const auto revision = file.sliced(file.indexOf("\"revision\": ") + 12, 1);
    return ("server-file/" + revision + '/' +
            QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex())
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

// One change that is not saved, contract §6. A definition has the marks of text(). Its versions 1
// and 2 are left out of a request, because the server gives them; a version 3 is a pasted one.
const QByteArray sub =
    R"({"rule_ref":@sub@,"version_ref":@1@,"name":"Subscription or cheer",)"
    R"("description":"One minute per qualifying event","enabled":true,"priority":#0#,)"
    R"("exclusive_group_ref":null,"excluded_rule_refs":[],"common_condition":[],"triggers":[)"
    R"({"kind":"subscription","condition":[{"text":{"field":"subscription_tier","op":"equal","value":"1000"}}]},)"
    R"({"kind":"cheer","condition":[{"count":{"field":"bits","op":"at_least","value":#100#}}]}],)"
    R"("actions":[{"action_ref":@add@,"version_ref":@1@,)"
    R"("delta":{"unit":"milliseconds","target_ref":@main@,"fixed":"60000"}}]})";
// The package example: `sub` with 1500 ms and 100 Bits.
const QByteArray shorter = edit(sub, "60000", "1500");
const QByteArray drafted = readFile(SETUP_EXAMPLES "/setup-rules-draft-result.json").trimmed();

QByteArray bare(QByteArray rule) {
    return rule.replace(R"("version_ref":@1@,)", "").replace(R"("version_ref":@2@,)", "");
}
// The rule in the changed settings: a new version last in each object, or in place after a move.
QByteArray stamped(const QByteArray &rule) {
    static const QRegularExpression action("(\"fixed\":\"[^\"]*\"\\})\\}");
    auto out =
        QString::fromUtf8(bare(rule)).replace(action, R"(\1,"version_ref":@setup/1/0@})").toUtf8();
    out.chop(1);
    return out + R"(,"version_ref":@setup/1/0@})";
}
QByteArray moved(QByteArray rule) {
    const auto at = rule.indexOf(R"("version_ref":@)") + 15;
    return rule.replace(at, rule.indexOf('@', at) - at, "setup/1/0");
}
QByteArray excluding(const QByteArray &rule, const QByteArray &refs) {
    return edit(rule, R"("excluded_rule_refs":[])", R"("excluded_rule_refs":[)" + refs + ']');
}
// `file` with other rules: only the value of its last key is new.
QByteArray changed(const QByteArray &file, const QByteArray &rules) {
    return file.first(file.indexOf("\"rules\": ") + 9) +
           R"({"maximum_chain_depth":32,"maximum_generated_events":256,"definitions":[)" +
           text(rules, false) + "]}" +
           file.sliced(file.lastIndexOf('}', file.lastIndexOf('}') - 1) + 1);
}
// `last` is the definition or, for a move, `to`.
QByteArray draft(const QByteArray &file, const QByteArray &kind, const QByteArray &index,
                 const QByteArray &last = "", const QByteArray &bits = "100") {
    // A raw string with an odd number of quotes can hide the test class from moc.
    const auto quoted = [](const QByteArray &value) -> QByteArray { return '"' + value + '"'; };
    QByteArray member;
    if (last.startsWith('{'))
        member = R"(,"definition":)" +
                 quoted(text(bare(last), true).replace('\\', "\\\\").replace('"', "\\\""));
    else if (!last.isEmpty())
        member = R"(,"to":)" + quoted(last);
    return R"({"bits":)" + quoted(bits) + R"(,"configuration_ref":)" + quoted(version(file)) +
           R"(,"kind":)" + quoted(kind) + R"(,"index":)" + quoted(index) + member + '}';
}
std::string accepted(const Try &run, bool versioned = true) {
    const auto tag = versioned ? '"' + QByteArray("setup/1/0").toHex() + '"' : QByteArray("null");
    return ok_reply((R"({"accepted":true,"revision":"0","version_ref":)" + tag + R"(,"trial":)" +
                     run.body() + '}')
                        .toStdString());
}
std::string refusal(const std::string &code, const std::string &place,
                    const std::string &detail = "") {
    return ok_reply(R"({"accepted":false,"code":")" + code + R"(","place":")" + place +
                    R"(","detail":)" + (detail.empty() ? "null" : '"' + detail + '"') + '}');
}
std::string in(int rule, const std::string &rest = "") {
    return "rules.definitions[" + std::to_string(rule) + ']' + rest;
}
const std::string conflict = failure("HTTP/1.1 409 Conflict", "conflict");
struct Draft {
    const char *name;
    QByteArray body;
    std::string reply;
};
// A saved timer that cuts 60000 ms to 10000 ms.
constexpr auto cutTimer =
    R"({"initial_main_ms":"3500000","maximum_main_ms":"3510000","hard_end_utc_ms":null,)"
    R"("end_mode":"grace","grace_duration_ms":"120000","grace_reuse":"fresh",)"
    R"("operation_id":"0a01","expected_revision":"0"})"sv;
// The same timer as it is stored, and a file with it.
const QByteArray cut =
    R"({"end_mode":"grace","grace_duration_ms":120000,"grace_reuse":"fresh","hard_end_utc_ms":null,)"
    R"("initial_main_ms":3500000,"maximum_main_ms":3510000,"timer_ref":"main"})";
QByteArray withTimer(const QByteArray &file, const QByteArray &timer = cut) {
    const auto begin = file.indexOf("\"timer\": ") + 9;
    return file.first(begin) + timer + file.sliced(file.indexOf('}', begin) + 1);
}

// One change that is saved, contract §7: the request of draft() without the Bits.
QByteArray keep(const QByteArray &file, const QByteArray &kind, const QByteArray &index,
                const QByteArray &last = "", const QByteArray &seen = "0",
                const QByteArray &id = "01") {
    return edit(draft(file, kind, index, last), R"("bits":"100",)", "").chopped(1) +
           R"(,"operation_id":")" + id + R"(","expected_revision":")" + seen + "\"}";
}
// #1837: `rule` as a request may write it, without the target of any action.
QByteArray untargeted(const QByteArray &rule) {
    static const QRegularExpression target(R"("target_ref":@[^@]*@,)");
    return QString::fromUtf8(rule).remove(target).toUtf8();
}
// The sample with another track, and points for it.
const QByteArray pooled = edit(sample, R"("track_ref": "track")", R"("track_ref": "pool")");
QByteArray pool(const QByteArray &fixed) {
    return edit(action("p", fixed, true), "@track@", "@pool@");
}
std::string saved(const QByteArray &next, const QByteArray &revision, const QByteArray &tag) {
    return ok_reply((R"({"accepted":true,"revision":")" + revision + R"(","configuration_ref":")" +
                     version(next) + R"(","version_ref":)" +
                     (tag.isEmpty() ? "null" : '"' + tag.toHex() + '"') + '}')
                        .toStdString());
}
// A rule as it is stored and as the read shows it, which has every version second.
struct Kept {
    QByteArray stored, shown;
};
Kept as(const QByteArray &rule) { return {rule, rule}; }
Kept fresh(const QByteArray &rule, const QByteArray &tag = "setup/1/0") {
    auto shown = rule;
    for (const auto *old : {"@1@", "@2@"})
        shown.replace("\"version_ref\":" + QByteArray(old), "\"version_ref\":@" + tag + '@');
    return {stamped(rule).replace("setup/1/0", tag), shown};
}
// `file` once these rules are saved: the settings in force, the row and the read.
struct After {
    QByteArray file, section, shown;
};
After after(const QByteArray &file, const std::vector<Kept> &rules) {
    QByteArray stored, shown;
    for (const auto &rule : rules) {
        stored += (stored.isEmpty() ? "" : ",") + rule.stored;
        shown += (shown.isEmpty() ? "" : ",") + rule.shown;
    }
    shown = '[' + shown + ']';
    const auto next = changed(file, stored);
    return {next,
            R"({"maximum_chain_depth":32,"maximum_generated_events":256,"definitions":[)" +
                text(stored, false) + "]}",
            edit(expected(shown), version(withRules(shown)), version(next))};
}

// #1834. One milestone as the file and as the reply write it. An empty name is none.
struct Goal {
    QByteArray ref, points, micro, name = "";
};
QByteArray quoted(QByteArray value) {
    return '"' + value.replace('\\', "\\\\").replace('"', "\\\"") + '"';
}
QByteArray flag(bool value) { return value ? "true" : "false"; }
// The settings in force with their milestones, and what the server says and stores about them.
struct Goals {
    QByteArray file = sample;
    std::vector<Goal> list{{"m1", "100", "100000000"}, {"m2", "250.5", "250500000"}};
    QByteArray revision = "0";

    // The value of the key, without spaces.
    QByteArray stored() const {
        QByteArrayList targets;
        for (const auto &[ref, points, micro, name] : list)
            targets += R"({"milestone_ref":)" + quoted(ref) + R"(,"target_points":)" +
                       quoted(points) + (name.isEmpty() ? "" : R"(,"name":)" + quoted(name)) + '}';
        return R"({"track_ref":"track","targets":[)" + targets.join(',') + "]}";
    }
    QByteArray shown(bool editable = true) const {
        QByteArrayList targets;
        for (const auto &[ref, points, micro, name] : list)
            targets += R"({"milestone_ref":)" + quoted(ref.toHex()) + R"(,"target_micro_points":)" +
                       quoted(micro) + R"(,"name":)" + (name.isEmpty() ? "null" : quoted(name)) +
                       '}';
        return R"({"configuration_ref":)" + quoted(version(file)) + R"(,"revision":)" +
               quoted(revision) + R"(,"editable":)" + flag(editable) +
               R"(,"track_ref":"747261636b","targets":[)" + targets.join(',') + "]}";
    }
    // The file with this list in place of its own.
    Goals in(QByteArray bytes, char number = '3') const {
        const auto begin = bytes.indexOf("\"milestones\": ") + 14;
        bytes.replace(begin, bytes.indexOf(",\n  \"rules\"") - begin, stored());
        bytes[bytes.indexOf("\"revision\": ") + 12] = number;
        return {bytes, list, revision};
    }
    // After a save that gives this list.
    Goals with(std::vector<Goal> next) const {
        return Goals{file, std::move(next), QByteArray::number(revision.toInt() + 1)}.in(file);
    }
    QByteArray request(const char *kind, const QByteArray &ref, const QByteArray &rest) const {
        return R"({"operation_id":"01","configuration_ref":)" + quoted(version(file)) +
               R"(,"expected_revision":)" + quoted(revision) + R"(,"kind":)" + quoted(kind) +
               R"(,"milestone_ref":)" + quoted(ref.toHex()) + rest + '}';
    }
    QByteArray set(const Goal &goal) const {
        return request("set", goal.ref,
                       R"(,"target_micro_points":)" + quoted(goal.micro) + R"(,"name":)" +
                           (goal.name.isEmpty() ? "null" : quoted(goal.name)));
    }
    QByteArray remove(const QByteArray &ref) const { return request("remove", ref, ""); }
    // The reply of the save that led here.
    std::string saved() const {
        return ok_reply((R"({"accepted":true,"revision":)" + quoted(revision) +
                         R"(,"configuration_ref":)" + quoted(version(file)) + '}')
                            .toStdString());
    }
};
const Goal firstGoal{"m1", "1.5", "1500000", "First"}, secondGoal{"m2", "250.5", "250500000"};
std::string wrongGoal(const std::string &code, const std::string &place) {
    return ok_reply(R"({"accepted":false,"code":")" + code + R"(","place":")" + place + "\"}");
}

// #1944, contract §§6–7. The same request for the running event.
QByteArray live(const QByteArray &body) { return R"({"scope":"live",)" + body.sliced(1); }
// One change from the rules of `file` with the revision `seen`. `last` as in draft().
struct Change {
    QByteArray file, kind, index, last = "", seen = "0", id = "01";
};
// The trial of a change that starts from this revision. An empty tag is null.
std::string previewed(const Try &run, const QByteArray &revision = "0",
                      const QByteArray &tag = "setup/1/0") {
    return ok_reply((R"({"accepted":true,"revision":)" + quoted(revision) + R"(,"version_ref":)" +
                     (tag.isEmpty() ? QByteArray("null") : quoted(tag.toHex())) + R"(,"trial":)" +
                     run.body() + '}')
                        .toStdString());
}
// The reply of the setup trial, which has the totals of the same run.
std::string guided(const Try &run) {
    return ok_reply((R"({"simulated":true,"bits":)" + quoted(run.bits) + ',' +
                     text(run.totals, true).sliced(1).chopped(1) +
                     R"(,"not_covered":["other_events","live_state","permissions","milestones",)" +
                     R"("providers"]})")
                        .toStdString());
}
// The sample as it is, and with `shorter` or another time in place of its only rule.
const Try startRun{sample, ran("sub", got("add", "60000", "60000")), sums("1", "60000", "3660000")};
struct Timed {
    QByteArray rule;
    After next;
    Try run;
};
Timed timed(const QByteArray &ms, const QByteArray &file = sample,
            const QByteArray &tag = "setup/1/0") {
    const auto rule = edit(sub, "60000", ms);
    const auto next = after(file, {fresh(rule, tag)});
    return {rule, next,
            Try{next.file, ran("sub", got("add", ms, ms)),
                sums("1", ms, QByteArray::number(3600000 + ms.toInt()))}};
}

struct RulesRig : AssemblyRig {
    std::string draftRequest(const QByteArray &body) {
        return post_json(draftPath, body.toStdString(), auth());
    }
    // Every reply first, then each wrong one.
    bool drafts(const std::vector<Draft> &cases) {
        std::vector<std::string> replies;
        for (const auto &one : cases)
            replies.push_back(wire(draftRequest(one.body)).bytes);
        bool good = true;
        for (std::size_t i = 0; i < cases.size(); ++i)
            good &= same(cases[i].name, replies[i], cases[i].reply);
        return good;
    }
    std::string save(const QByteArray &body, std::string_view lines) {
        return wire(post_json(savePath, body.toStdString(), lines)).bytes;
    }
    std::string save(const QByteArray &body) { return save(body, auth()); }
    bool saves(const std::vector<Draft> &cases) {
        bool good = true;
        for (const auto &one : cases)
            good &= same(one.name, save(one.body), one.reply);
        return good;
    }
    // The newest saved rules with their revision, and the read.
    bool holds(const After &next, const QByteArray &revision) {
        const auto row = value("SELECT revision||' '||document FROM subathon_setup_sections WHERE "
                               "section='rules' ORDER BY revision DESC LIMIT 1");
        return same("row", row.toString().toStdString(),
                    (revision + ' ' + next.section).toStdString()) &&
               same("read", rules(), ok_reply(next.shown.toStdString()));
    }
    // A save that is accepted: the reply, then what it left. An empty tag is null.
    bool keeps(const QByteArray &body, const After &next, const QByteArray &revision = "1",
               const QByteArray &tag = "setup/1/0") {
        return same("save", save(body), saved(next.file, revision, tag)) && holds(next, revision);
    }
    // The setup status of the sample with another number of rules and of milestones, and with the
    // timer of cutTimer. The shipped server makes the Twitch callback address itself (#1844).
    bool counts(const QByteArray &number, const QByteArray &milestones = "2", bool timed = false,
                bool shipped = false) {
        auto body = readFile(SETUP_EXAMPLES "/setup-status-before.json");
        body.replace(" ", "").replace("\n", "");
        body = edit(body, R"("rule_count":"1")", R"("rule_count":")" + number + "\"");
        if (number == "0")
            body = edit(body, R"("rules","state":"done")", R"("rules","state":"open")");
        body = edit(body, R"("milestone_count":"2")", R"("milestone_count":)" + quoted(milestones));
        if (milestones == "0")
            body = edit(body, R"("milestones","state":"done")", R"("milestones","state":"open")");
        if (timed)
            body = edit(
                edit(body, R"("timer_initial_ms":"3600000")", R"("timer_initial_ms":"3500000")"),
                R"("timer_maximum_ms":null)", R"("timer_maximum_ms":"3510000")");
        if (shipped)
            body = edit(
                edit(body, R"("services","state":"open")", R"("services","state":"not_available")"),
                R"("twitch","configured":false)", R"("twitch","configured":true)");
        return same("status", wire(request("GET", "/api/v1/setup/status", auth())).bytes,
                    ok_reply(body.toStdString()));
    }
    std::string saveTime(const QByteArray &body = bytes_of(cutTimer)) {
        return wire(post_json(timeSavePath, body.toStdString(), auth())).bytes;
    }
    std::string time() { return wire(request("GET", timePath, auth())).bytes; }
    // Nothing of this process that a refused save could change.
    auto kept() {
        return std::tuple(image("subathon_setup_sections"), program->configuration()->file_document,
                          head(), history(), image("subathon_app_head"));
    }
    // #1837: the trial and the save of a rule without targets both give `run`, whose rules have
    // them. The save is sent also after a wrong trial.
    bool fills(const QByteArray &from, const QByteArray &kind, const QByteArray &rule,
               const After &next, const Try &run) {
        const auto asked = untargeted(rule);
        const auto state = kept();
        const bool trial = drafts({{"trial", draft(from, kind, "0", asked), accepted(run)}});
        const bool unchanged = kept() == state;
        const bool stored = keeps(keep(from, kind, "0", asked), next);
        return trial && unchanged && stored && count("subathon_setup_sections") == 1;
    }
    std::string goals(std::string_view lines) {
        return wire(request("GET", goalsPath, lines)).bytes;
    }
    std::string goals() { return goals(auth()); }
    std::string saveGoal(const QByteArray &body, std::string_view lines) {
        return wire(post_json(goalSavePath, body.toStdString(), lines)).bytes;
    }
    std::string saveGoal(const QByteArray &body) { return saveGoal(body, auth()); }
    // The newest saved milestones with their revision, and the read.
    bool holds(const Goals &next, bool editable = true) {
        const auto row = value("SELECT revision||' '||document FROM subathon_setup_sections WHERE "
                               "section='milestones' ORDER BY revision DESC LIMIT 1");
        return same("row", row.toString().toStdString(),
                    (next.revision + ' ' + next.stored()).toStdString()) &&
               same("read", goals(), ok_reply(next.shown(editable).toStdString()));
    }
    // A save that is accepted: the reply, then what it left.
    bool keeps(const QByteArray &body, const Goals &next) {
        return same("save", saveGoal(body), next.saved()) && holds(next);
    }
    bool goalSaves(const std::vector<Draft> &cases, std::string_view lines) {
        bool good = true;
        for (const auto &one : cases)
            good &= same(one.name, saveGoal(one.body, lines), one.reply);
        return good;
    }
    // Saves that store nothing. Only for the scripted server.
    bool refuses(const std::vector<Draft> &cases, std::string_view lines) {
        const auto before = kept();
        return goalSaves(cases, lines) && kept() == before;
    }
    bool refuses(const std::vector<Draft> &cases) { return refuses(cases, auth()); }
    // The row that a save at this server would have written.
    void saveSection(const QString &section, const QByteArray &document, const QString &revision) {
        exec("INSERT INTO subathon_setup_sections VALUES(X'49','" + section + "'," + revision +
             ",CAST(X'" + document.toHex() + "' AS TEXT),X'41',500)");
    }
    // Everything that this process wrote, once it has ended.
    QByteArray logged() {
        return diagnostics + server.process.readAllStandardError() +
               server.process.readAllStandardOutput();
    }
    // The scripted server on a file of its own, as in setup_status_tests.cpp.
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
    // Takes one right of the owner away in one channel. The other channel must still have it.
    bool revoke(const std::string &operation, bool grant) {
        auto done = std::make_shared<std::optional<bool>>();
        const auto admitted = program->enqueue(
            [operation, grant](SqliteWorkContext context) -> QVariant {
                auto s = context.begin();
                const auto trust = combined_permission_graph_trust();
                SqlitePermissionGraphUnit graph(s, "I", trust);
                auto stored = std::get<StoredPermissionGraph>(graph.load());
                const auto entries = [&](auto &channel) -> auto & {
                    return std::ranges::find(channel.accounts, stored.owner.account,
                                             &subathon::core::PermissionEditableAccount::account)
                        ->individual_entries;
                };
                const auto named = [&](const auto &e) { return e.operation == operation; };
                const auto removed =
                    std::erase_if(entries(grant ? stored.grant : stored.use), named);
                if (removed != 1 ||
                    std::ranges::count_if(entries(grant ? stored.use : stored.grant), named) != 1 ||
                    (grant ? graph.replace_grant_from_owner(stored.revision, stored.grant)
                           : graph.replace_use(stored.revision, stored.use)) !=
                        PermissionGraphWrite::staged)
                    return {};
                s.commit();
                return 1;
            },
            [done](SqliteWorkResult w) {
                *done = w.transaction == TransactionOutcome::committed && w.value;
            });
        return admitted == StorageError::none &&
               QTest::qWaitFor([done] { return done->has_value(); }, 10000) && **done;
    }
    // #1944: one change of the running event, tried and then saved. Both replies show.
    std::string tryLive(const Change &c) {
        return wire(draftRequest(live(draft(c.file, c.kind, c.index, c.last)))).bytes;
    }
    std::string saveLive(const Change &c) {
        return save(live(keep(c.file, c.kind, c.index, c.last, c.seen, c.id)));
    }
    bool changes(const Change &c, const std::string &trial, const std::string &stored) {
        const bool first = same("live trial", tryLive(c), trial);
        return same("live save", saveLive(c), stored) && first;
    }
    // The newest live row with its time and its account, which is the only one, and the read.
    bool inForce(const After &next, const QByteArray &revision, const QByteArray &utc) {
        const QString newest = " FROM subathon_setup_sections WHERE section='live_rules' ORDER BY "
                               "revision DESC LIMIT 1";
        const auto row = value("SELECT revision||' '||saved_utc_ms||' '||document" + newest);
        bool stored = same("live row", row.toString().toStdString(),
                           (revision + ' ' + utc + ' ' + next.section).toStdString());
        // No message shows an account.
        if (value("SELECT hex(account_ref)" + newest).toByteArray() !=
            value("SELECT hex(account_ref) FROM subathon_accounts").toByteArray()) {
            qInfo("live row: a different account");
            stored = false;
        }
        return same("read", rules(), ok_reply(next.shown.toStdString())) && stored;
    }
    // The dry run and the setup trial of 100 Bits.
    bool trials(const Try &run) {
        const bool one = runs("dry run", run.body());
        return same("setup trial", wire(post_json("/api/v1/setup/trial", hundred, auth())).bytes,
                    guided(run)) &&
               one;
    }
    // The setup status of the sample after the Start, with this number of rules.
    bool started(const QByteArray &number) {
        auto body = readFile(SETUP_EXAMPLES "/setup-status-after.json");
        body = body.replace(" ", "").replace("\n", "");
        body = edit(body, R"("rule_count":"1")", R"("rule_count":)" + quoted(number));
        if (number == "0")
            body = edit(body, R"("rules","state":"done")", R"("rules","state":"open")");
        return same("status", wire(request("GET", "/api/v1/setup/status", auth())).bytes,
                    ok_reply(body.toStdString()));
    }
    // The time and the milestones, which no change of the rules touches.
    std::string others() { return time() + goals(); }
    // Every table that a save during the event leaves alone, and the file of the Start.
    auto beside() {
        std::map<QString, QList<QVariantList>> all;
        for (const auto &row : image("sqlite_schema WHERE type='table'"))
            if (const auto name = row[1].toString();
                name != "subathon_setup_sections" && !name.startsWith("subathon_retained_con"))
                all[name] = image(name);
        return std::tuple(all, readFile(file), program->configuration()->file_document);
    }
    void open() {
        launch_scripted(deployment(true));
        require(ready() && owner(), "signed-in owner");
    }
    // The rules of the file, saved once more as they are.
    void saveRules(const QByteArray &document, qint64 revision) {
        exec("INSERT INTO subathon_setup_sections VALUES(X'49','rules'," +
             QString::number(revision) + ",CAST(X'" + document.toHex() + "' AS TEXT),X'41',500)");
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
// #1774: the sample with compact rules, whose action already has a version of saved revision 2.
const QByteArray numbered = edit(sub, R"("action_ref":@add@,"version_ref":@1@)",
                                 R"("action_ref":@add@,"version_ref":@setup/2/0@)");
const QByteArray compactRules =
    R"({"maximum_chain_depth":32,"maximum_generated_events":256,"definitions":[)" +
    text(numbered, false) + "]}";
const QByteArray compactFile = changed(sample, numbered);
const QByteArray compactReply = edit(
    expected('[' + numbered + ']'), version(withRules('[' + numbered + ']')), version(compactFile));
// The replies of a server on `file`, by default the scripted one.
bool drafts(const std::vector<Draft> &cases, const QByteArray &file = sample) {
    RulesRig r;
    file == sample ? r.open() : r.first(file);
    return r.drafts(cases);
}
} // namespace

#define REPLY(actual, expected) QCOMPARE(bytes_of(actual), bytes_of(expected))
#define RULES(actual, body) REPLY(actual, ok_reply((body).toStdString()))

// MS02. One process can start only one Host, so each case is a test of its own.
void readsTwice(bool pending) {
    RulesRig r;
    if (pending)
        pending_store(r.db);
    r.open();
    const auto wanted = Goals{}.shown(!pending);
    const auto before = r.kept();
    for (int i = 0; i < 2; ++i)
        RULES(r.goals(), wanted);
    QVERIFY(r.kept() == before);
}

// LR03 and LR04. The Main time has run out, and the Grace period goes on or is paused.
void savesInGrace(bool paused) {
    RulesRig r;
    r.openFile(sample);
    QVERIFY(r.startTimer() && r.wake);
    r.now = {3602000, 3603000};
    std::exchange(r.wake, {})();
    QVERIFY(QTest::qWaitFor(
        [&] { return r.count("subathon_clock_checkpoint WHERE main_ms=0 AND grace_ms=118000"); },
        10000));
    QVERIFY(!paused || r.manual(true, "02"));
    const auto grace =
        ok_reply(std::string(R"({"lifecycle":"active","phase":"grace","main_ms":"0",)"
                             R"("grace_ms":"118000","awaiting_confirmation":false,)") +
                 R"("pause_reasons":[)" + (paused ? "\"manual\"" : "") +
                 R"(],"observed_utc_ms":"3603000"})");
    REPLY(r.exchange(RulesRig::get(r.auth())), grace);
    const auto brief = timed("1500");
    const auto beside = r.beside();
    bool good = r.changes({sample, "replace", "0", brief.rule}, previewed(brief.run),
                          saved(brief.next.file, "1", "setup/1/0"));
    good &= r.inForce(brief.next, "1", "3603000") && r.trials(brief.run);
    QVERIFY(good);
    QVERIFY(r.beside() == beside);
    REPLY(r.exchange(RulesRig::get(r.auth())), grace);
}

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
        // Every reply is collected first, so that one run shows all six.
        std::string replies;
        for (const auto &[section, document] : std::vector<std::pair<QString, QByteArray>>{
                 {"a", "{}"},
                 {"s", "{}"},
                 {"z", "{}"},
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
        REPLY(replies,
              unavailable + unavailable + unavailable + unavailable + unavailable + unavailable);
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
        REPLY(r.exchange(offer), ok_reply(expected_offer::body()));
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
                 {"a", "{}"},
                 {"s", "{}"},
                 {"z", "{}"},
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

    void RD01() {
        const auto next = changed(sample, stamped(shorter));
        const auto request = draft(sample, "replace", "0", shorter);
        const auto reply =
            accepted({next, ran("sub", got("add", "1500", "1500")), sums("1", "1500", "3601500")});
        QCOMPARE(request, readFile(SETUP_EXAMPLES "/setup-rules-draft.json").trimmed());
        REPLY(reply, ok_reply(drafted.toStdString()));
        QVERIFY(drafts({{"100 Bits", request, reply},
                        {"99 Bits", draft(sample, "replace", "0", shorter, "99"),
                         accepted({next, decided("sub", "condition_no_match"),
                                   sums("0", "0", "3600000"), "null", "", "99"})}}));
    }
    void RD02() {
        const auto b = plain("b", "0", action("t", "17"));
        const auto one = ran("b", got("t", "17", "17")),
                   other = ran("sub", got("add", "60000", "60000"));
        const auto both = sums("2", "60017", "3660017");
        QVERIFY(drafts(
            {{"first", draft(sample, "new", "0", b),
              accepted({changed(sample, stamped(b) + ',' + sub), one + ',' + other, both})},
             {"last", draft(sample, "new", "1", b),
              accepted({changed(sample, sub + ',' + stamped(b)), other + ',' + one, both})}}));
    }
    void RD03() {
        QVERIFY(drafts({{"no rule", draft(sample, "remove", "0"),
                         accepted({changed(sample, ""), "", sums("0", "0", "3600000")}, false)}}));
    }
    void RD04() {
        const auto a = grouped("a"), b = grouped("b"), file = withRules('[' + a + ',' + b + ']');
        QVERIFY(drafts({{"moved", draft(file, "move", "1", "0"),
                         accepted({changed(file, moved(b) + ',' + a),
                                   ran("b") + ',' + decided("a", "exclusive_group", "b"),
                                   sums("1", "60000", "3660000"), "null", "[@b@,@a@]"})}},
                       file));
    }
    void RD05() {
        const auto file = withRules('[' + excluding(plain("a"), "@b@") + ',' + plain("b") + ']');
        const auto edge = ".excluded_rule_refs[0]";
        QVERIFY(drafts({{"removed", draft(file, "remove", "1"),
                         refusal("invalid_value", in(0, edge), "no such rule")},
                        {"moved", draft(file, "move", "1", "0"),
                         refusal("invalid_value", in(1, edge), in(0, " does not rank lower"))},
                        {"raised", draft(file, "replace", "1", plain("b", "1")),
                         refusal("invalid_value", in(0, edge), in(1, " does not rank lower"))}},
                       file));
    }
    void RD06() {
        const auto edge = in(1, ".excluded_rule_refs[0]");
        const auto b = excluding(plain("b"), "@sub@");
        QVERIFY(drafts({{"itself", draft(sample, "new", "1", off(excluding(plain("b"), "@b@"))),
                         refusal("invalid_value", edge, in(1, " does not rank lower"))},
                        {"absent", draft(sample, "new", "1", off(excluding(plain("b"), "@c@"))),
                         refusal("invalid_value", edge, "no such rule")},
                        {"valid", draft(sample, "new", "0", b),
                         accepted({changed(sample, stamped(b) + ',' + sub),
                                   ran("b") + ',' + decided("sub", "excluded", "b"),
                                   sums("1", "60000", "3660000")})}}));
    }
    void RD07() {
        QVERIFY(drafts(
            {{"twice", draft(sample, "new", "1", sub),
              refusal("invalid_value", in(1, ".rule_ref"))},
             {"renamed", draft(sample, "replace", "0", plain("b")),
              refusal("invalid_value", in(0, ".rule_ref"))},
             {"past the end", draft(sample, "remove", "1"), refusal("invalid_value", "index")},
             {"not moved", draft(sample, "move", "0", "0"), refusal("invalid_value", "to")}}));
    }
    void RD08() {
        const auto row = [](const char *name, const QByteArray &rule, const char *code,
                            const std::string &rest) {
            return Draft{name, draft(sample, "replace", "0", rule), refusal(code, in(0, rest))};
        };
        const std::string delta = ".actions[0].delta";
        const auto points = edit(edit(sub, R"("unit":"milliseconds","target_ref":@main@)",
                                      R"("unit":"micro_points","target_ref":@track@)"),
                                 "60000", "-1");
        const QByteArray name = R"("name":"Subscription or cheer",)",
                         action = R"("action_ref":@add@,)", version = R"("version_ref":@3@,)";
        // An index of a node is 1 to 4095 (§2), and that is step 7.
        const auto common = [](const QByteArray &node) {
            return edit(shorter, R"("common_condition":[])",
                        R"("common_condition":[)" + node + ']');
        };
        const std::string first = ".common_condition[0]";
        const auto zero = common(R"({"not":#0#})");
        QVERIFY(drafts(
            {row("unknown key", edit(sub, "\"unit\"", R"("pasted":"x","unit")"), "unknown_key",
                 delta),
             row("no name", edit(sub, name, ""), "missing_key", ".name"),
             row("target", edit(sub, "@main@", "@other@"), "invalid_value", delta + ".target_ref"),
             row("negative points", points, "unsupported_value", delta + ".fixed"),
             row("rule version", edit(sub, name, version + name), "unknown_key", ""),
             row("action version", edit(sub, action, action + version), "unknown_key",
                 ".actions[0]"),
             row("the root", zero, "invalid_value", first + ".not"),
             row("past 4095", common(R"({"not":#4096#})"), "invalid_value", first + ".not"),
             row("in all", common(R"({"all":[#1#,#0#]})"), "invalid_value", first + ".all[1]"),
             row("in any", edit(shorter, R"([{"text")", R"([{"any":[#1#,#2#,#4096#]},{"text")"),
                 "invalid_value", ".triggers[0].condition[0].any[2]"),
             row("before the identity", edit(zero, "@sub@", "@other@"), "invalid_value",
                 first + ".not"),
             row("no such node", common(R"({"not":#4095#})"), "invalid_value", "")}));
    }
    void RD09() {
        const auto unknown = edit(
            sub, R"("common_condition":[])",
            R"("common_condition":[{"not":#1#},{"text":{"field":"actor_display_name","op":"equal","value":"v"}}])");
        auto ends =
            edit(edit(sub, "#0#", "#-9223372036854775808#"), "#100#", "#18446744073709551615#");
        ends = edit(ends, "\"Subscription", "\"\ufeffSubscription");
        QVERIFY(
            drafts({{"unknown fact", draft(sample, "replace", "0", unknown),
                     accepted({changed(sample, stamped(unknown)),
                               decided("sub", "condition_unknown"), "null", R"("missing_fact")"})},
                    {"ends", draft(sample, "replace", "0", ends),
                     accepted({changed(sample, stamped(ends)), decided("sub", "condition_no_match"),
                               sums("0", "0", "3600000")})}}));
    }
    void RD10() {
        RulesRig r;
        r.first(sample);
        REPLY(r.wire(RulesRig::post_json("/api/v1/setup/time/save", cutTimer, r.auth())).bytes,
              ok_reply(R"({"revision":"1"})"));
        const auto timer =
            r.value("SELECT document FROM subathon_setup_sections").toString().toUtf8();
        const auto begin = sample.indexOf("\"timer\": ") + 9;
        const auto saved =
            sample.first(begin) + timer + sample.sliced(sample.indexOf('}', begin) + 1);
        QVERIFY(r.drafts(
            {{"old", draft(sample, "replace", "0", sub), conflict},
             {"fresh", draft(saved, "replace", "0", sub),
              accepted({changed(saved, stamped(sub)), ran("sub", got("add", "60000", "10000")),
                        sums("1", "10000", "3510000", true)})}}));
        QCOMPARE(r.count("subathon_setup_sections WHERE section='rules'"), 0);
    }
    void RD11() {
        const auto told = [](const QByteArray &ref, qsizetype size) {
            return edit(plain(ref, "0", ""), "\"\"", '"' + QByteArray(size, 'x') + '"');
        };
        const auto edges = QByteArray("@b@,").repeated(4092).chopped(1);
        QByteArray eight = told("0", 3800);
        for (int i = 1; i < 8; ++i)
            eight += ',' + told(QByteArray::number(i), 3800);
        bool good = true;
        for (const auto &[rules, index, rule, place] :
             std::vector<std::tuple<QByteArray, const char *, QByteArray, const char *>>{
                 {excluding(plain("a", "0", ""), edges) + ',' + plain("b", "0", ""), "2",
                  plain("c", "0", ""), "rules.definitions"},
                 {eight, "8", told("8", 2500), "rules"}}) {
            const auto file = withRules('[' + rules + ']');
            RulesRig r;
            r.first(file);
            RULES(r.rules(), expected('[' + rules + ']'));
            good &= r.drafts(
                {{place, draft(file, "new", index, rule), refusal("resource_limit", place)}});
        }
        QVERIFY(good);
    }
    void RD12() {
        const auto b = edit(plain("b", "0", ""), "\"\"", '"' + QByteArray(2500, 'x') + '"');
        const auto full = sample + QByteArray(262144 - sample.size(), ' ');
        bool good = true;
        for (const auto &file : {full, sample}) {
            RulesRig r;
            r.first(file);
            const auto body = draft(file, "new", "1", b);
            QVERIFY(r.draftRequest(body).size() <= 4096);
            good &= r.drafts({{"room", body,
                               file == full ? refusal("resource_limit", "rules")
                                            : accepted({changed(file, sub + ',' + stamped(b)),
                                                        ran("sub", got("add", "60000", "60000")) +
                                                            ',' + ran("b", ""),
                                                        sums("2", "60000", "3660000")})}});
        }
        // Without whitespace of its own a request has method + target + 12 + H + body bytes.
        RulesRig r;
        r.open();
        auto body = draft(sample, "replace", "0", edit(sub, "One minute", QByteArray(500, 'x')));
        const auto pad = [&](qsizetype size) {
            body += QByteArray(size - qsizetype(r.draftRequest(body).size()), ' ');
            QCOMPARE(qsizetype(r.draftRequest(body).size()), size);
            QVERIFY(body.size() < 4096);
        };
        pad(4096);
        good &= same("4096", r.wire(r.draftRequest(body)).bytes.substr(0, 15), "HTTP/1.1 200 OK");
        pad(4097);
        good &= same("4097", r.wire(r.draftRequest(body)).bytes, header_limit);
        QVERIFY(good);
    }
    void RD13() {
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
        const auto body = draft(sample, "remove", "0").toStdString();
        const auto run = [&](std::string_view lines) {
            return r.wire(RulesRig::post_json(draftPath, body, lines)).bytes;
        };
        bool good = same("no session", run(""), unauthorized);
        good &= same("another account", run(bearer(token)), forbidden);
        good &= same("an origin", run(r.auth() + origin_line), forbidden);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        good &= same("an old sign-in", run(r.auth()),
                     accepted({changed(sample, ""), "", sums("0", "0", "3600000")}, false));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        good &= same("after logout", run(r.auth()), unauthorized);
        QVERIFY(good);
    }
    void RD14() {
        RulesRig r;
        r.open();
        const auto bad = [](const char *code) { return failure("HTTP/1.1 400 Bad Request", code); };
        const auto removal = draft(sample, "remove", "0");
        const auto primitive = bad("invalid_primitive");
        const std::vector<Draft> bodies{
            {"extra", edit(removal, "{", R"({"operation_id":"01",)"), primitive},
            {"no definition", draft(sample, "replace", "0"), primitive},
            {"to on remove", draft(sample, "remove", "0", "1"), primitive},
            {"odd hex", edit(removal, version(sample), "5"), primitive},
            {"a number", edit(removal, R"("index":"0")", R"("index":0)"), primitive},
            {"no Bits", draft(sample, "remove", "0", "", "0"), primitive},
            {"cut", removal.chopped(1), bad("invalid_json")},
            {"surrogate", draft(sample, "remove", "0", "", R"(\ud800)"), bad("invalid_encoding")},
            {"too long", draft(sample, "remove", "0", "", QByteArray(513, '1')),
             failure("HTTP/1.1 413 Payload Too Large", "resource_limit")}};
        bool good = r.drafts(bodies);
        for (const auto &[name, body, reply] : bodies) // before the credentials
            good &= same(name, r.wire(RulesRig::post_json(draftPath, body.toStdString(), "")).bytes,
                         reply);
        const auto twice = edit(sub, R"("enabled":true)", R"("enabled":true,"enabled":true)");
        // The rule is level 1. The file has three levels above it and allows 16.
        const auto nested = [](qsizetype levels) {
            const auto arrays = QByteArray(levels - 1, '[') + QByteArray(levels - 1, ']');
            return draft(sample, "replace", "0",
                         edit(sub, R"("common_condition":[])", R"("common_condition":)" + arrays));
        };
        good &= r.drafts(
            {{"a key twice", draft(sample, "replace", "0", twice),
              refusal("invalid_syntax", "definition")},
             {"13 levels", nested(13), refusal("invalid_value", in(0, ".common_condition[0]"))},
             {"14 levels", nested(14), refusal("resource_limit", "definition")}});
        QVERIFY(good);
    }
    void RD15() {
        const auto p = plain("p", "0", action("s", "1", true)),
                   b = plain("b", "0", action("t", "1", true)),
                   file = withRules('[' + sub + ',' + p + ']');
        RulesRig r;
        r.openFile(file);
        const auto tried = [&](const std::vector<Draft> &cases) {
            const auto head = r.head();
            const auto history = r.history();
            bool good = true;
            for (const auto &one : cases) {
                good &= r.drafts({one});
                good &= r.head() == head && r.history() == history;
            }
            return good;
        };
        const auto time = ran("sub", got("add", "60000", "60000")),
                   score = ran("p", points("s", "1"));
        const auto use = refusal("author_use", in(1, ".actions[0].delta")),
                   grant = refusal("author_grant", in(0, ".actions[0].delta"));
        QVERIFY(r.revoke("rule.delta.micro_points", false));
        bool good = tried(
            {{"new", draft(file, "new", "1", b), use},
             {"new and off", draft(file, "new", "1", off(b)), use},
             {"move", draft(file, "move", "0", "1"),
              accepted({changed(file, p + ',' + moved(sub)), score + ',' + time,
                        sums("2", "60000", "3660000", false, "1")})},
             {"remove sub", draft(file, "remove", "0"),
              accepted({changed(file, p), score, sums("1", "0", "3600000", false, "1")}, false)},
             {"remove p", draft(file, "remove", "1"),
              accepted({changed(file, sub), time, sums("1", "60000", "3660000")}, false)}});
        QVERIFY(r.revoke("rule.delta.milliseconds", true));
        good &= tried({{"replace", draft(file, "replace", "0", shorter), grant},
                       {"replace and off", draft(file, "replace", "0", off(shorter)), grant}});
        QVERIFY(good);
    }
    void RD16() {
        RulesRig r;
        r.open();
        const auto state = [&] {
            const auto *file = r.program->configuration();
            return std::tuple(r.image("subathon_app_head"), r.count("subathon_app_jobs"),
                              r.count("subathon_receipts"), file, file->configuration_ref,
                              readFile(r.db), readFile(r.db + "-wal"));
        };
        const auto request = draft(sample, "replace", "0", shorter);
        const auto reply = ok_reply(drafted.toStdString());
        bool good = true;
        const auto unchanged = [&](const std::vector<Draft> &cases, std::string_view timer) {
            const auto before = state();
            good &= r.drafts(cases);
            QVERIFY(state() == before);
            REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(timer));
            RULES(r.rules(), example);
            QVERIFY(r.runs("dry run"));
        };
        unchanged({{"1", request, reply}, {"2", request, reply}, {"3", request, reply}}, l01);
        QVERIFY(r.startTimer());
        unchanged({{"running", request, conflict}}, l02);
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        unchanged({{"paused", request, conflict}}, l04);
        QVERIFY(good);
    }
    void RD17() {
        RulesRig r;
        r.first(sample);
        auto named = edit(edit(sub, "Subscription or cheer", "SecretRule"), "@add@", "@SecretRef@");
        const auto next = changed(sample, stamped(named));
        const auto request = draft(sample, "replace", "0", named);
        bool good = r.drafts(
            {{"names", request,
              accepted({next, ran("sub", got("SecretRef", "60000", "60000")),
                        sums("1", "60000", "3660000")})},
             {"unknown key",
              draft(sample, "replace", "0", edit(named, "\"unit\"", R"("SecretKey":"x","unit")")),
              refusal("unknown_key", in(0, ".actions[0].delta"))}});
        r.exec("INSERT INTO subathon_setup_sections VALUES(X'49','timer',1,'{}',X'41',500)");
        good &= r.drafts({{"damaged timer", request, unavailable}});
        QVERIFY(r.shutdown());
        const auto log = r.diagnostics + r.server.process.readAllStandardError() +
                         r.server.process.readAllStandardOutput();
        QVERIFY(log.contains("listening "));
        for (const auto &marker :
             {QByteArray("Secret"), QByteArray("Secret").toHex(), version(next),
              QByteArray::fromHex(version(next)), version(sample), bytes_of(r.token)})
            QVERIFY(!log.contains(marker));
        QVERIFY(good);
    }
    void RD18() {
        RulesRig r;
        r.open();
        const auto run = [&] {
            return r.ending(r.draftRequest(draft(sample, "remove", "0"))).toStdString();
        };
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        bool good = same("a full queue", run(), refused_at_once.toStdString());
        QVERIFY(queue.drain());
        r.lose_next_commit();
        good &= same("a lost commit", run(), closed_at_once.toStdString());
        QVERIFY(good);
    }
    // Saved rules with the bytes of the file are in force, so only their revision counts.
    void RS01() {
        RulesRig r;
        r.openFile(compactFile);
        r.saveRules(compactRules, 1);
        RULES(r.rules(), compactReply);
        // Revision 2 comes next, and the list already has its first version.
        const auto next = changed(sample, stamped(shorter).replace("setup/1/0", "setup/2/1"));
        auto reply = bytes_of(
            accepted({next, ran("sub", got("add", "1500", "1500")), sums("1", "1500", "3601500")}));
        reply = edit(reply, R"("revision":"0")", R"("revision":"1")");
        reply = edit(reply, QByteArray("setup/1/0").toHex(), QByteArray("setup/2/1").toHex());
        QVERIFY(r.drafts(
            {{"replaced", draft(compactFile, "replace", "0", shorter), reply.toStdString()}}));
        REPLY(r.wire(request("GET", "/api/v1/setup/time", r.auth())).bytes,
              ok_reply(readFile(SETUP_EXAMPLES "/setup-time.json").trimmed().toStdString()));
    }
    void RS02() {
        RulesRig r;
        r.openFile(compactFile);
        r.saveRules(compactRules, std::numeric_limits<qint64>::max());
        const auto rows = r.image("subathon_setup_sections");
        RULES(r.rules(), compactReply);
        bool good = r.runs("dry run", edit(tried, version(sample), version(compactFile)));
        good &= r.drafts({{"remove", draft(compactFile, "remove", "0"), unavailable},
                          {"replace", draft(compactFile, "replace", "0", shorter), unavailable}});
        QVERIFY(good);
        QVERIFY(r.image("subathon_setup_sections") == rows);
        QCOMPARE(r.program->configuration()->file_document, compactFile);
    }

    // #1761. The package example, after its trial: one row, in force without a restart.
    void RS03() {
        RulesRig r;
        r.openFile(sample);
        const auto next = after(sample, {fresh(shorter)});
        const Try run{next.file, ran("sub", got("add", "1500", "1500")),
                      sums("1", "1500", "3601500")};
        QVERIFY(r.drafts({{"preview", draft(sample, "replace", "0", shorter), accepted(run)}}));
        const auto body = keep(sample, "replace", "0", shorter);
        QCOMPARE(body, readFile(SETUP_EXAMPLES "/setup-rules-save.json").trimmed());
        RULES(saved(next.file, "1", "setup/1/0"),
              readFile(SETUP_EXAMPLES "/setup-rules-saved.json").trimmed());
        const auto before = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(r.keeps(body, next));
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto rows = r.image("subathon_setup_sections");
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0], (QVariantList{
                              QByteArray("I"), QString("rules"), 1, QString::fromUtf8(next.section),
                              r.value("SELECT account_ref FROM subathon_accounts"), rows[0][5]}));
        QVERIFY(before <= rows[0][5].toLongLong() && rows[0][5].toLongLong() <= now);
        QCOMPARE(r.count("subathon_setup_sections WHERE typeof(document)='text'"), 1);
        QCOMPARE(readFile(r.file), sample);
        QVERIFY(r.runs("dry run", run.body()));
        const auto trial = edit(edit(readFile(SETUP_EXAMPLES "/setup-trial-result.json").trimmed(),
                                     "\"60000\"", "\"1500\""),
                                "3660000", "3601500");
        RULES(r.wire(RulesRig::post_json("/api/v1/setup/trial", hundred, r.auth())).bytes, trial);
    }
    void RS04() {
        RulesRig r;
        r.open();
        QVERIFY(r.counts("1"));
        const auto b = plain("b", "0", action("t", "17"));
        const auto next = after(sample, {fresh(b), as(sub)});
        QVERIFY(r.keeps(keep(sample, "new", "0", b), next));
        QVERIFY(r.runs("dry run", Try{next.file,
                                      ran("b", got("t", "17", "17")) + ',' +
                                          ran("sub", got("add", "60000", "60000")),
                                      sums("2", "60017", "3660017")}
                                      .body()));
        QVERIFY(r.counts("2"));
    }
    // Moving and removing need no right for the credit of a rule.
    void RS05() {
        const auto a = grouped("a"), b = grouped("b"), file = withRules('[' + a + ',' + b + ']');
        RulesRig r;
        r.openFile(file);
        QVERIFY(r.revoke("rule.delta.milliseconds", false));
        const auto both = after(file, {as(moved(b)), as(a)});
        QVERIFY(r.keeps(keep(file, "move", "1", "0"), both));
        QVERIFY(r.runs("tie", Try{both.file, ran("b") + ',' + decided("a", "exclusive_group", "b"),
                                  sums("1", "60000", "3660000"), "null", "[@b@,@a@]"}
                                  .body()));
        const auto one = after(both.file, {as(moved(b))});
        QVERIFY(r.keeps(keep(both.file, "remove", "1", "", "1"), one, "2", ""));
        QVERIFY(r.runs("alone", Try{one.file, ran("b"), sums("1", "60000", "3660000")}.body()));
    }
    void RS06() {
        RulesRig r;
        r.open();
        const auto none = after(sample, {});
        QVERIFY(r.keeps(keep(sample, "remove", "0"), none, "1", ""));
        QVERIFY(r.counts("0"));
        QVERIFY(r.runs("no rule", Try{none.file, "", sums("0", "0", "3600000")}.body()));
        const auto again = after(none.file, {fresh(shorter, "setup/2/0")});
        QVERIFY(r.keeps(keep(none.file, "new", "0", shorter, "1"), again, "2", "setup/2/0"));
        QVERIFY(r.counts("1"));
        QVERIFY(r.runs("one rule", Try{again.file, ran("sub", got("add", "1500", "1500")),
                                       sums("1", "1500", "3601500")}
                                       .body()));
    }
    // The time and the rules in both orders end in the same settings, at once and after a restart
    // on a file with other valid rules.
    void RS07() {
        const auto both = after(withTimer(sample), {fresh(sub)});
        const Try run{both.file, ran("sub", got("add", "60000", "10000")),
                      sums("1", "10000", "3510000", true)};
        for (const bool timeFirst : {true, false}) {
            RulesRig r;
            r.first(sample);
            const auto once = ok_reply(R"({"revision":"1"})");
            if (timeFirst) {
                REPLY(r.saveTime(), once);
                REPLY(r.save(keep(sample, "replace", "0", sub)), conflict);
                QVERIFY(r.keeps(keep(withTimer(sample), "replace", "0", sub), both));
            } else {
                QVERIFY(r.keeps(keep(sample, "replace", "0", sub), after(sample, {fresh(sub)})));
                REPLY(r.saveTime(), once);
            }
            const auto inForce = [&] {
                return r.holds(both, "1") && r.runs("dry run", run.body()) &&
                       r.count("subathon_setup_sections") == 2;
            };
            QVERIFY(inForce());
            QVERIFY(r.shutdown());
            r.closeReader();
            QVERIFY(r.bootFile(edit(sample, "\"60000\"", "\"5000\"")));
            QVERIFY(inForce());
            QVERIFY(r.shutdown());
        }
    }
    // #1793: both saves keep a file of revision 3 with its name, also in the settings of the Start.
    void S1() {
        const auto named =
            edit(edit(sample, "\"revision\": 2", "\"revision\": 3"), R"("target_points": "100")",
                 R"("target_points": "100", "name": "Karaoke")");
        QVERIFY(std::holds_alternative<ServerFileConfiguration>(decode_server_file(named)));
        const auto digest = [](const QByteArray &file) -> QByteArray {
            return "server-file/3/" +
                   QCryptographicHash::hash(file, QCryptographicHash::Sha256).toHex();
        };
        const auto timed = withTimer(named);
        const auto both = after(timed, {fresh(sub)});
        QCOMPARE(version(both.file), digest(both.file).toHex());
        RulesRig r;
        r.first(named);
        REPLY(r.saveTime(), ok_reply(R"({"revision":"1"})"));
        REPLY(r.save(keep(timed, "replace", "0", sub)), saved(both.file, "1", "setup/1/0"));
        QVERIFY(r.holds(both, "1") && r.count("subathon_setup_sections") == 2);
        QVERIFY(r.shutdown());
        r.closeReader();
        QVERIFY(r.bootFile(named));
        QVERIFY(r.holds(both, "1") && r.startTimer());
        const auto reference = digest(both.file);
        QCOMPARE(r.value("SELECT configuration_ref FROM subathon_app_states").toByteArray(),
                 reference);
        QCOMPARE(r.count("subathon_retained_configurations WHERE reference=CAST('" + reference +
                         "/file' AS BLOB) AND document=X'" + both.file.toHex() + "'"),
                 1);
        REPLY(r.wire(request("GET", "/api/v1/milestones/details", r.auth())).bytes,
              ok_reply(R"({"completed_count":"0","deficit_micro_points":"0","interval":null,)"
                       R"("milestones":[{"milestone_ref":"6d31","name":"Karaoke",)"
                       R"("reached_utc_ms":null,"target_micro_points":"100000000"},)"
                       R"({"milestone_ref":"6d32","name":null,"reached_utc_ms":null,)"
                       R"("target_micro_points":"250500000"}],)"
                       R"("remaining_micro_points":"100000000","score_micro_points":"0",)"
                       R"("track_ref":"747261636b"})"));
        QVERIFY(r.shutdown());
    }
    void RS08() {
        RulesRig r;
        r.open();
        const auto body = keep(sample, "replace", "0", shorter);
        const auto one = after(sample, {fresh(shorter)}),
                   two = after(one.file, {fresh(shorter, "setup/2/0")}),
                   three = after(two.file, {fresh(shorter, "setup/3/0")});
        const QString rows = "subathon_setup_sections ORDER BY revision";
        QVERIFY(r.keeps(body, one));
        const auto first = r.image(rows);
        REPLY(r.save(body), conflict);
        REPLY(r.save(keep(one.file, "replace", "0", shorter)), conflict); // the old revision
        QVERIFY(r.image(rows) == first && r.holds(one, "1"));
        QVERIFY(r.keeps(keep(one.file, "replace", "0", shorter, "1"), two, "2", "setup/2/0"));
        const auto second = r.image(rows);
        QCOMPARE(second.size(), 2);
        QCOMPARE(second[0], first[0]);
        auto reply = bytes_of(accepted(
            {three.file, ran("sub", got("add", "1500", "1500")), sums("1", "1500", "3601500")}));
        reply = edit(reply, R"("revision":"0")", R"("revision":"2")");
        reply = edit(reply, QByteArray("setup/1/0").toHex(), QByteArray("setup/3/0").toHex());
        QVERIFY(
            r.drafts({{"next", draft(two.file, "replace", "0", shorter), reply.toStdString()}}));
    }
    void RS09() {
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
        const auto body = keep(sample, "remove", "0");
        const auto before = r.kept();
        REPLY(r.save(body, ""), unauthorized);
        REPLY(r.save(body, bearer(token)), forbidden);
        REPLY(r.save(body, r.auth() + origin_line), forbidden);
        QVERIFY(r.kept() == before);
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        const auto none = after(sample, {});
        QVERIFY(r.keeps(body, none, "1", ""));
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        REPLY(r.save(keep(none.file, "new", "0", sub, "1")), unauthorized);
        QCOMPARE(r.count("subathon_setup_sections"), 1);
    }
    void RS10() {
        RulesRig r;
        r.open();
        const auto bad = [](const char *code) { return failure("HTTP/1.1 400 Bad Request", code); };
        const auto primitive = bad("invalid_primitive");
        const auto removal = keep(sample, "remove", "0");
        const auto with = [&](const QByteArray &seen, const QByteArray &id = "01") {
            return keep(sample, "remove", "0", "", seen, id);
        };
        const std::vector<Draft> bodies{
            {"Bits", edit(removal, "{", R"({"bits":"100",)"), primitive},
            {"no id", edit(removal, R"("operation_id":"01",)", ""), primitive},
            {"odd id", with("0", "0"), primitive},
            {"upper-case id", with("0", "0A"), primitive},
            {"revision 01", with("01"), primitive},
            {"revision -1", with("-1"), primitive},
            {"revision over the range", with("9223372036854775808"), primitive},
            {"to on remove", keep(sample, "remove", "0", "1"), primitive},
            {"a number", edit(removal, R"("index":"0")", R"("index":0)"), primitive},
            {"cut", removal.chopped(1), bad("invalid_json")},
            {"surrogate", with("0", R"(\ud800)"), bad("invalid_encoding")},
            {"long id", with("0", QByteArray(513, 'f')),
             failure("HTTP/1.1 413 Payload Too Large", "resource_limit")}};
        const auto before = r.kept();
        bool good = r.saves(bodies);
        for (const auto &[name, body, reply] : bodies) // before the credentials
            good &= same(name, r.save(body, ""), reply);
        QVERIFY(good);
        QVERIFY(r.kept() == before);
        // The whole request counts, also the digits of its Content-Length. So fill it twice.
        const auto padded = [&](QByteArray body, qsizetype size) {
            const auto whole = [&] {
                return qsizetype(
                    RulesRig::post_json(savePath, body.toStdString(), r.auth()).size());
            };
            for (const auto goal : {size - 100, size})
                body += QByteArray(goal - whole(), ' ');
            require(whole() == size, "a request of this size");
            return body;
        };
        const auto none = after(sample, {});
        QVERIFY(r.keeps(padded(removal, 4096), none, "1", ""));
        const auto next = keep(none.file, "new", "0", sub, "1");
        REPLY(r.save(padded(next, 4097)), header_limit);
        QVERIFY(r.holds(none, "1"));
    }
    void RS11() {
        const auto a = excluding(plain("SecretA"), "@SecretB@"), b = plain("SecretB");
        const auto file = withRules('[' + a + ',' + b + ']');
        const auto id = QByteArray("SecretId").toHex();
        const auto body = [&](const char *kind, const char *index, const QByteArray &last = "") {
            return keep(file, kind, index, last, "0", id);
        };
        RulesRig r;
        r.first(file);
        bool good = r.saves(
            {{"removed", body("remove", "1"),
              refusal("invalid_value", in(0, ".excluded_rule_refs[0]"), "no such rule")},
             {"moved", body("move", "1", "0"),
              refusal("invalid_value", in(1, ".excluded_rule_refs[0]"),
                      in(0, " does not rank lower"))},
             {"unknown key", body("replace", "0", edit(a, "\"unit\"", R"("SecretKey":"x","unit")")),
              refusal("unknown_key", in(0, ".actions[0].delta"))},
             {"position first", body("replace", "2", "{\"Secret"),
              refusal("invalid_value", "index")},
             {"a key twice",
              body("replace", "0",
                   edit(a, R"("enabled":true)", R"("enabled":true,"enabled":true)")),
              refusal("invalid_syntax", "definition")}});
        QCOMPARE(r.count("subathon_setup_sections"), 0);
        RULES(r.rules(), expected('[' + a + ',' + b + ']'));
        QVERIFY(r.shutdown());
        const auto log = r.diagnostics + r.server.process.readAllStandardError() +
                         r.server.process.readAllStandardOutput();
        QVERIFY(log.contains("listening "));
        for (const auto &marker :
             {QByteArray("Secret"), QByteArray("Secret").toHex(), version(file),
              QByteArray::fromHex(version(file)), bytes_of(r.token)})
            QVERIFY(!log.contains(marker));
        QVERIFY(good);
    }
    // Each right is there for the trial and missing for the save.
    void RS12() {
        const auto p = plain("p", "0", action("s", "1", true)),
                   b = plain("b", "0", action("t", "1", true)),
                   file = withRules('[' + sub + ',' + p + ']');
        const auto score = ran("p", points("s", "1"));
        RulesRig r;
        r.openFile(file);
        const auto refused = [&](const char *kind, const char *index, const QByteArray &rule,
                                 const char *code, int at) {
            const auto before = r.kept();
            const auto reply = refusal(code, in(at, ".actions[0].delta"));
            return r.saves({{"on", keep(file, kind, index, rule), reply},
                            {"off", keep(file, kind, index, off(rule)), reply}}) &&
                   r.kept() == before;
        };
        QVERIFY(r.drafts({{"new", draft(file, "new", "1", b),
                           accepted({changed(file, sub + ',' + stamped(b) + ',' + p),
                                     ran("sub", got("add", "60000", "60000")) + ',' +
                                         ran("b", points("t", "1")) + ',' + score,
                                     sums("3", "60000", "3660000", false, "2")})}}));
        QVERIFY(r.revoke("rule.delta.micro_points", false));
        QVERIFY(refused("new", "1", b, "author_use", 1));
        QVERIFY(r.drafts({{"replace", draft(file, "replace", "0", shorter),
                           accepted({changed(file, stamped(shorter) + ',' + p),
                                     ran("sub", got("add", "1500", "1500")) + ',' + score,
                                     sums("2", "1500", "3601500", false, "1")})}}));
        QVERIFY(r.revoke("rule.delta.milliseconds", true));
        QVERIFY(refused("replace", "0", shorter, "author_grant", 0));
        const auto rights = std::tuple(r.head(), r.history());
        QVERIFY(r.keeps(keep(file, "remove", "1"), after(file, {as(sub)}), "1", ""));
        QVERIFY(std::tuple(r.head(), r.history()) == rights);
    }
    void RS13() {
        RulesRig r;
        r.open();
        const auto refused = [&](std::string_view timer) {
            const auto before = r.kept();
            REPLY(r.save(keep(sample, "replace", "0", shorter)), conflict);
            QVERIFY(r.kept() == before);
            QCOMPARE(r.count("subathon_setup_sections"), 0);
            REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(timer));
            RULES(r.rules(), example);
        };
        QVERIFY(r.startTimer());
        refused(l02);
        if (QTest::currentTestFailed())
            return;
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        refused(l04);
    }
    void RS14() {
        RulesRig r;
        r.open();
        const auto run = [&] {
            return r.ending(RulesRig::post_json(
                savePath, keep(sample, "replace", "0", shorter).toStdString(), r.auth()));
        };
        Filler queue(*r.program);
        QVERIFY(queue.fill() > 0);
        QCOMPARE(run(), refused_at_once);
        QVERIFY(queue.drain());
        QCOMPARE(r.count("subathon_setup_sections"), 0);
        r.lose_next_commit();
        QCOMPARE(run(), closed_at_once);
        QCOMPARE(r.image("subathon_setup_sections").value(0).value(3).toString().toUtf8(),
                 after(sample, {fresh(shorter)}).section);
        QCOMPARE(r.count("subathon_setup_sections"), 1);
        QCOMPARE(r.program->configuration()->file_document, sample);
        REPLY(r.rules(), unavailable);
    }
    // Every save names a rule that does not exist, so the refusals come before the change.
    void RS15() {
        bool good = true;
        for (const auto &[name, file, section, document] :
             std::vector<std::tuple<const char *, QByteArray, QString, QByteArray>>{
                 {"damaged rules", sample, "rules", "{}"},
                 {"other rules", sample, "rules", after(sample, {}).section},
                 {"one more space", compactFile, "rules", edit(compactRules, "32,", "32 ,")},
                 {"damaged timer", sample, "timer", "{}"}}) {
            RulesRig r;
            r.first(file);
            r.exec("INSERT INTO subathon_setup_sections VALUES(X'49','" + section + "',1,CAST(X'" +
                   document.toHex() + "' AS TEXT),X'41',500)");
            good &= same(name, r.save(keep(file, "remove", "9", "", "1")) + r.time() + r.saveTime(),
                         unavailable + unavailable + unavailable);
            good &= r.count("subathon_setup_sections") == 1;
        }
        const QByteArray largest = "9223372036854775807";
        RulesRig r;
        r.first(compactFile);
        r.saveRules(compactRules, largest.toLongLong());
        good &=
            r.saves({{"stale", keep(compactFile, "remove", "9"), conflict},
                     {"largest", keep(compactFile, "remove", "0", "", largest), unavailable},
                     {"no such rule", keep(compactFile, "remove", "9", "", largest), unavailable}});
        good &= r.count("subathon_setup_sections") == 1;
        QVERIFY(good);
    }
    // 1774.2: the time is saved while saved rules are in force. The file has other rules and room
    // for exactly this maximum.
    void RS16() {
        const auto room = [](const QByteArray &file) { return 262144 - file.size(); };
        const auto whole = changed(withTimer(sample), numbered);
        const auto file = withTimer(changed(sample, ""), edit(cut, "3510000", "null")) +
                          QByteArray(room(whole), ' ');
        const auto both = after(whole + QByteArray(room(whole), ' '), {as(numbered)});
        QCOMPARE(both.file.size(), 262144);
        const Try run{both.file, ran("sub", got("add", "60000", "10000")),
                      sums("1", "10000", "3510000", true)};
        RulesRig r;
        r.first(sample);
        QVERIFY(r.shutdown());
        r.saveRules(compactRules, 1);
        r.closeReader();
        QVERIFY(r.bootFile(file));
        REPLY(r.saveTime(), ok_reply(R"({"revision":"1"})"));
        const QString rows = "subathon_setup_sections ORDER BY section";
        const auto stored = r.image(rows);
        QCOMPARE(stored.size(), 2);
        QCOMPARE(stored[1][3].toString().toUtf8(), cut);
        const auto inForce = [&] {
            return r.holds(both, "1") && r.runs("dry run", run.body()) && r.image(rows) == stored;
        };
        QVERIFY(inForce());
        REPLY(r.saveTime(edit(edit(bytes_of(cutTimer), "3510000", "35100000"), R"(revision":"0")",
                              R"(revision":"1")")),
              unavailable);
        QVERIFY(inForce());
        QVERIFY(r.shutdown());
        r.closeReader();
        QVERIFY(r.bootFile(file));
        QVERIFY(inForce());
        QVERIFY(r.shutdown());
    }

    // #1837, §6.1: the server fills in a target that is left out, and nothing else.
    void RA01() {
        RulesRig r;
        r.openFile(sample);
        const auto other = edit(shorter, "@main@", "@other@"),
                   unitless = edit(shorter, R"("unit":"milliseconds",)", ""),
                   unknown = edit(shorter, "milliseconds", "whole_count");
        const auto delta = [](const std::string &member) {
            return in(0, ".actions[0].delta." + member);
        };
        std::vector<Draft> tries, saves;
        const auto wrong = [&](const char *name, const QByteArray &rule, const std::string &reply) {
            tries.push_back({name, draft(sample, "replace", "0", rule), reply});
            saves.push_back({name, keep(sample, "replace", "0", rule), reply});
        };
        wrong("wrong target", other, refusal("invalid_value", delta("target_ref")));
        wrong("no unit", unitless, refusal("missing_key", delta("unit")));
        wrong("neither", untargeted(unitless), refusal("missing_key", delta("unit")));
        wrong("unknown unit", unknown, refusal("invalid_value", delta("unit")));
        const auto before = r.kept();
        const bool first = r.drafts(tries), second = r.saves(saves);
        QVERIFY(first && second && r.kept() == before);
        const auto next = after(sample, {fresh(shorter)});
        QVERIFY(r.fills(
            sample, "replace", shorter, next,
            {next.file, ran("sub", got("add", "1500", "1500")), sums("1", "1500", "3601500")}));
    }
    // Points go to the track of this file.
    void RA02() {
        RulesRig r;
        r.openFile(pooled);
        const auto rule = plain("sub", "0", pool("2500000"));
        const auto next = after(pooled, {fresh(rule)});
        QVERIFY(r.fills(pooled, "replace", rule, next,
                        {next.file, ran("sub", points("p", "2500000")),
                         sums("1", "0", "3600000", false, "2500000")}));
    }
    // Both units in a new rule. The rule after it stays as it is.
    void RA03() {
        RulesRig r;
        r.openFile(pooled);
        const auto b = plain("b", "0", action("t", "17") + ',' + pool("2.5"));
        const auto next = after(pooled, {fresh(b), as(sub)});
        QVERIFY(r.fills(pooled, "new", b, next,
                        {next.file,
                         ran("b", got("t", "17", "17") + ',' + points("p", "2")) + ',' +
                             ran("sub", got("add", "60000", "60000")),
                         sums("2", "60017", "3660017", false, "2")}));
    }

    // #1834, http-api-setup-milestones-v1 §4.
    void MS01() {
        const auto required = post(
            "/api/v1/negotiate",
            R"({"supported_versions":["api.v1"],"required_capabilities":["api.setup-milestones.v1"]})",
            false);
        {
            RulesRig r;
            r.configure();
            QVERIFY(r.boot(false));
            REPLY(r.wire(post("/api/v1/negotiate",
                              R"({"supported_versions":["api.v1"],"required_capabilities":[]})",
                              false))
                      .bytes,
                  ok_reply(R"({"selected_version":"api.v1","capabilities":[]})"));
            REPLY(r.wire(required).bytes,
                  failure("HTTP/1.1 422 Unprocessable Content", "unsupported_capability",
                          "X-Subathon-Upgrade: compatible-client-or-server\r\n"));
            QVERIFY(r.shutdown());
        }
        RulesRig r;
        r.open();
        REPLY(r.exchange(required), ok_reply(expected_offer::body()));
    }
    void MS02() {
        const auto example = readFile(SETUP_EXAMPLES "/setup-milestones.json").trimmed();
        QCOMPARE(Goals{}.shown(), example);
        readsTwice(false);
    }
    // While a recovery review is pending.
    void MS02P() { readsTwice(true); }
    // The package examples: one row, in force without a restart.
    void MS03() {
        RulesRig r;
        r.openFile(sample);
        const auto next = Goals{}.with({firstGoal, secondGoal});
        const auto body = Goals{}.set(firstGoal);
        QCOMPARE(body, readFile(SETUP_EXAMPLES "/setup-milestones-save.json").trimmed());
        RULES(next.saved(), readFile(SETUP_EXAMPLES "/setup-milestones-saved.json").trimmed());
        const auto before = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(r.keeps(body, next));
        const auto now = QDateTime::currentMSecsSinceEpoch();
        const auto rows = r.image("subathon_setup_sections");
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0],
                 (QVariantList{QByteArray("I"), QString("milestones"), 1,
                               QString::fromUtf8(next.stored()),
                               r.value("SELECT account_ref FROM subathon_accounts"), rows[0][5]}));
        QVERIFY(before <= rows[0][5].toLongLong() && rows[0][5].toLongLong() <= now);
        QCOMPARE(r.count("subathon_setup_sections WHERE typeof(document)='text'"), 1);
        QCOMPARE(r.program->configuration()->file_document, next.file);
        QCOMPARE(readFile(r.file), sample);
        QVERIFY(r.counts("1"));
    }
    void MS04() {
        const Goal low{"low", "0.000001", "1"}, over{"low", "2", "2000000"},
            high{"high", "9223372036854.775807", "9223372036854775807"},
            under{"high", "0.5", "500000"};
        const auto none = Goals{sample, {}, "0"}.in(sample, '2');
        RulesRig r;
        r.openFile(none.file);
        RULES(r.goals(), none.shown());
        const auto one = none.with({high}), two = one.with({low, high}),
                   three = two.with({low, under}), four = three.with({under, over}),
                   five = four.with({over}), six = five.with({});
        QVERIFY(r.keeps(none.set(high), one));
        QVERIFY(r.keeps(one.set(low), two));
        QVERIFY(r.keeps(two.set(under), three));
        QVERIFY(r.keeps(three.set(over), four));
        QVERIFY(r.counts("1"));
        QVERIFY(r.keeps(four.remove("high"), five));
        QVERIFY(r.keeps(five.remove("low"), six));
        QVERIFY(r.counts("1", "0"));
    }
    void MS05() {
        // U+FEFF, outer spaces, a decomposed letter and markup.
        const QByteArray text = "\xEF\xBB\xBF  <b>Cafe\xCC\x81</b> &amp; \\n  ";
        const Goal plain{"m1", "100", "100000000"}, named{"m1", "100", "100000000", text},
            other{"m2", "250.5", "250500000", "Second"};
        for (const char number : {'1', '2'}) {
            const Goals old{edit(sample, "\"revision\": 2", QByteArray("\"revision\": ") + number)};
            const auto one = old.with({named, secondGoal}), two = one.with({named, other}),
                       three = two.with({plain, other});
            RulesRig r;
            r.first(old.file);
            RULES(r.goals(), old.shown());
            const auto restarted = [&] {
                const bool ended = r.shutdown();
                r.closeReader();
                return ended && r.bootFile(old.file);
            };
            QVERIFY(r.keeps(old.set(named), one));
            QVERIFY(r.keeps(one.set(other), two));
            QVERIFY(restarted() && r.holds(two));
            QVERIFY(r.keeps(two.set(plain), three));
            QVERIFY(restarted() && r.holds(three));
            QVERIFY(r.shutdown());
        }
    }
    void MS06() {
        const auto longest = [](int i, const QByteArray &points, const QByteArray &micro) {
            return Goal{QByteArray(253, 'r') + QByteArray::number(100 + i), points, micro,
                        QByteArray(160, '"')};
        };
        Goals start{sample, {}, "0"};
        for (int i = 1; i <= 63; ++i)
            start.list.push_back(
                longest(i, QByteArray::number(i), QByteArray::number(i) + "000000"));
        start = start.in(sample);
        const auto last = longest(64, "64", "64000000"), moved = longest(64, "64.5", "64500000");
        auto list = start.list;
        list.push_back(last);
        const auto full = start.with(list);
        list.back() = moved;
        const auto again = full.with(list);
        RulesRig r;
        r.openFile(start.file);
        QVERIFY(r.keeps(start.set(last), full));
        QVERIFY(r.keeps(full.set(moved), again));
        const auto ref = wrongGoal("invalid_value", "milestone_ref"),
                   name = wrongGoal("invalid_value", "name"),
                   taken = wrongGoal("invalid_value", "target_micro_points"),
                   many = wrongGoal("resource_limit", "milestones");
        // Each case has the fault of its line and every later one.
        QVERIFY(r.refuses({{"no UTF-8", again.set({"\xFF", "1", "1000000", "\x7F"}), ref},
                           {"no UTF-8, removed", again.remove("\xFF"), ref},
                           {"unknown, removed", again.remove("m1"), ref},
                           {"name", again.set({"m1", "1", "1000000", "\x7F"}), name},
                           {"equal points", again.set({"m1", "1", "1000000", "First"}), taken},
                           {"equal points at 64", again.set({last.ref, "1", "1000000"}), taken},
                           {"65", again.set(firstGoal), many}}));
        QVERIFY(r.holds(again));
    }
    void MS08() {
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
        // A stale base, which only the owner may learn.
        const auto stale = Goals{sample, Goals{}.list, "9"}.set(firstGoal);
        for (const auto &[lines, reply] : std::vector<std::pair<std::string, std::string>>{
                 {"", unauthorized},
                 {bearer(token), forbidden},
                 {r.auth() + origin_line, forbidden}}) {
            REPLY(r.goals(lines), reply);
            QVERIFY(r.refuses({{"denied", stale, reply}}, lines));
        }
        QVERIFY(r.refuses({{"stale", stale, conflict}}));
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        // Milestones need no right for a credit, and a save does not give a revoked one back.
        QVERIFY(r.revoke("rule.delta.milliseconds", false));
        const auto rights = std::tuple(r.head(), r.history());
        const auto next = Goals{}.with({firstGoal, secondGoal});
        QVERIFY(r.keeps(Goals{}.set(firstGoal), next));
        QVERIFY(std::tuple(r.head(), r.history()) == rights);
        REPLY(r.logout(r.auth()), ok_reply("{}"));
        REPLY(r.goals(), unauthorized);
        REPLY(r.saveGoal(next.remove("m1")), unauthorized);
        QCOMPARE(r.count("subathon_setup_sections"), 1);
    }
    void MS09() {
        RulesRig r;
        r.open();
        const auto bad = [](const char *code) { return failure("HTTP/1.1 400 Bad Request", code); };
        const auto primitive = bad("invalid_primitive"),
                   large = failure("HTTP/1.1 413 Payload Too Large", "resource_limit");
        const auto set = Goals{}.set(firstGoal), removal = Goals{}.remove("m1");
        std::vector<Draft> bodies{
            {"extra on set", edit(set, "{", R"({"index":"0",)"), primitive},
            {"extra on remove", edit(removal, "{", R"({"index":"0",)"), primitive},
            {"points on remove", edit(removal, "}", R"(,"target_micro_points":"1"})"), primitive},
            {"name on remove", edit(removal, "}", R"(,"name":null})"), primitive},
            {"cut", set.chopped(1), bad("invalid_json")},
            {"surrogate", edit(set, "First", R"(\ud800)"), bad("invalid_encoding")},
            {"long name", edit(set, "First", QByteArray(513, 'n')), large},
            {"long id", edit(set, R"("01")", quoted(QByteArray(514, 'f'))), large},
            {"long reference", edit(set, R"("6d31")", quoted(QByteArray(514, 'f'))), large}};
        // Every member is required in its form.
        for (const auto &whole : {set, removal}) {
            const auto object = QJsonDocument::fromJson(whole).object();
            for (const auto &key : object.keys()) {
                auto less = object;
                less.remove(key);
                bodies.push_back(
                    {"missing", QJsonDocument(less).toJson(QJsonDocument::Compact), primitive});
            }
        }
        const QByteArray base = quoted(version(sample)), micro = R"("1500000")",
                         revision = R"("expected_revision":"0")";
        for (const auto &[from, to] : std::vector<std::pair<QByteArray, QByteArray>>{
                 {R"("set")", R"("move")"},
                 {R"("set")", "1"},
                 {R"("First")", "1"},
                 {R"("First")", "true"},
                 {R"("6d31")", R"("")"},
                 {R"("6d31")", R"("6d3")"},
                 {R"("6d31")", R"("6D31")"},
                 {R"("6d31")", "null"},
                 {R"("01")", R"("")"},
                 {R"("01")", R"("0A")"},
                 {base, R"("")"},
                 {base, R"("0")"},
                 {micro, R"("0")"},
                 {micro, R"("01")"},
                 {micro, R"("-1")"},
                 {micro, R"("1.5")"},
                 {micro, "1"},
                 {micro, R"("9223372036854775808")"},
                 {revision, R"("expected_revision":"01")"},
                 {revision, R"("expected_revision":"-1")"},
                 {revision, R"("expected_revision":0)"},
                 {revision, R"("expected_revision":"9223372036854775808")"}})
            bodies.push_back({"value", edit(set, from, to), primitive});
        QVERIFY(r.refuses(bodies));
        QVERIFY(r.refuses(bodies, "")); // before the credentials
        // The whole request counts, as in RS10.
        const auto padded = [&](QByteArray body, qsizetype size) {
            const auto whole = [&] {
                return qsizetype(
                    RulesRig::post_json(goalSavePath, body.toStdString(), r.auth()).size());
            };
            for (const auto goal : {size - 100, size})
                body += QByteArray(goal - whole(), ' ');
            require(whole() == size, "a request of this size");
            return body;
        };
        const auto next = Goals{}.with({firstGoal, secondGoal});
        QVERIFY(r.keeps(padded(set, 4096), next));
        QVERIFY(r.refuses({{"4097", padded(next.remove("m1"), 4097), header_limit}}));
    }
    void MS10() {
        RulesRig r;
        r.first(sample);
        const Goal secret{"SecretRef", "7", "7000000", "SecretName"};
        const auto body = Goals{}.set(secret);
        const auto next = Goals{}.with({secret, Goals{}.list[0], secondGoal});
        std::vector<Draft> cases{{"reference", Goals{}.remove("SecretRef"),
                                  wrongGoal("invalid_value", "milestone_ref")}};
        for (const auto &name : std::vector<QByteArray>{
                 "", "   ", R"(\u3000 )", R"(SecretName\u0001)", R"(SecretName\u001f)",
                 R"(SecretName\u007f)", R"(SecretName\u0080)", R"(SecretName\u009f)",
                 R"(SecretName\u2028)", R"(SecretName\u2029)", "Secret" + QByteArray(155, 'n'),
                 "Secret" + QByteArray(506, 'n')})
            cases.push_back(
                {"name", edit(body, "SecretName", name), wrongGoal("invalid_value", "name")});
        bool good = r.goalSaves(cases, r.auth());
        QCOMPARE(r.count("subathon_setup_sections"), 0);
        good &= r.keeps(body, next);
        QVERIFY(r.shutdown());
        const auto log = r.logged();
        QVERIFY(log.contains("listening "));
        for (const auto &marker :
             {QByteArray("Secret"), QByteArray("Secret").toHex(), version(sample),
              QByteArray::fromHex(version(sample)), version(next.file),
              QByteArray::fromHex(version(next.file)), bytes_of(r.token)})
            QVERIFY(!log.contains(marker));
        QVERIFY(good);
    }
    void MS11() {
        const Goal fits{"m1", "100", "100000000", QByteArray(159, 'n')},
            over{"m1", "100", "100000000", QByteArray(160, 'n')};
        const Goals start{sample +
                          QByteArray(262144 - Goals{}.with({fits, secondGoal}).file.size(), ' ')};
        const auto next = start.with({fits, secondGoal});
        QCOMPARE(next.file.size(), 262144);
        RulesRig r;
        r.openFile(start.file);
        QVERIFY(
            r.refuses({{"one more", start.set(over), wrongGoal("resource_limit", "milestones")}}));
        QVERIFY(r.keeps(start.set(fits), next));
    }
    // The three saves in two orders give the same settings, at once, after a restart on a file with
    // other valid values and in the Start.
    void MS12() {
        const std::vector<Goal> list{firstGoal, secondGoal};
        const auto once = ok_reply(R"({"revision":"1"})");
        const auto named = Goals{}.with(list);
        const auto rules = after(withTimer(named.file), {fresh(sub)});
        const Goals all{rules.file, list, "1"};
        const Try run{all.file, ran("sub", got("add", "60000", "10000")),
                      sums("1", "10000", "3510000", true)};
        for (const bool milestonesFirst : {true, false}) {
            RulesRig r;
            r.first(sample);
            const auto old = keep(sample, "replace", "0", sub);
            if (milestonesFirst) {
                QVERIFY(r.keeps(Goals{}.set(firstGoal), named));
                REPLY(r.save(old), conflict);
                REPLY(r.saveTime(), once);
                REPLY(r.saveGoal(named.remove("m2")), conflict);
                QVERIFY(r.keeps(keep(withTimer(named.file), "replace", "0", sub), rules));
            } else {
                const auto ruled = after(sample, {fresh(sub)});
                QVERIFY(r.keeps(old, ruled));
                REPLY(r.saveGoal(Goals{}.set(firstGoal)), conflict);
                REPLY(r.saveTime(), once);
                REPLY(r.saveGoal(Goals{ruled.file}.set(firstGoal)), conflict);
                QVERIFY(r.keeps(Goals{withTimer(ruled.file)}.set(firstGoal), all));
            }
            const auto time = r.time();
            const auto inForce = [&](bool editable) {
                return r.holds(all, editable) && r.holds(rules, "1") &&
                       r.count("subathon_setup_sections") == 3;
            };
            const auto restarted = [&] {
                const bool ended = r.shutdown();
                r.closeReader();
                return ended && r.bootFile(edit(edit(sample, "\"60000\"", "\"5000\""), "\"250.5\"",
                                                "\"300\""));
            };
            const auto settled = [&] {
                return inForce(true) && r.counts("1", "2", true, true) &&
                       r.runs("dry run", run.body());
            };
            QVERIFY(settled());
            QVERIFY(restarted() && settled());
            REPLY(r.time(), time);
            QVERIFY(r.startTimer());
            const auto reference = QByteArray::fromHex(version(all.file));
            QVERIFY(reference.startsWith("server-file/3/"));
            QCOMPARE(r.value("SELECT configuration_ref FROM subathon_app_states").toByteArray(),
                     reference);
            QCOMPARE(r.count("subathon_retained_configurations WHERE reference=CAST('" + reference +
                             "/file' AS BLOB) AND document=X'" + all.file.toHex() + "'"),
                     1);
            QVERIFY(restarted() && inForce(false));
            REPLY(r.wire(request("GET", "/api/v1/milestones/details", r.auth())).bytes,
                  ok_reply(R"({"completed_count":"0","deficit_micro_points":"0","interval":null,)"
                           R"("milestones":[{"milestone_ref":"6d31","name":"First",)"
                           R"("reached_utc_ms":null,"target_micro_points":"1500000"},)"
                           R"({"milestone_ref":"6d32","name":null,"reached_utc_ms":null,)"
                           R"("target_micro_points":"250500000"}],)"
                           R"("remaining_micro_points":"1500000","score_micro_points":"0",)"
                           R"("track_ref":"747261636b"})"));
            QVERIFY(r.shutdown());
        }
    }
    void MS13() {
        const std::vector<Goal> list{firstGoal, secondGoal};
        const auto one = Goals{}.with(list), two = one.with(list);
        QCOMPARE(two.file, one.file);
        const QString rows = "subathon_setup_sections ORDER BY revision";
        {
            RulesRig r;
            r.open();
            const auto body = Goals{}.set(firstGoal);
            QVERIFY(r.keeps(body, one));
            QVERIFY(r.refuses({{"repeat", body, conflict},
                               {"old revision", Goals{one.file}.set(firstGoal), conflict}}));
            const auto first = r.image(rows);
            QVERIFY(r.keeps(one.set(firstGoal), two));
            const auto both = r.image(rows);
            QCOMPARE(both.size(), 2);
            QCOMPARE(both[0], first[0]);
        }
        // The file already has the saved bytes, so the largest revision is in force.
        const Goals last{one.file, list, "9223372036854775807"};
        RulesRig r;
        r.first(one.file);
        r.saveSection("milestones", one.stored(), last.revision);
        QVERIFY(r.holds(last));
        QVERIFY(r.goalSaves({{"stale", Goals{one.file, list, "1"}.remove("m9"), conflict},
                             {"largest", last.set(firstGoal), unavailable},
                             {"unknown", last.remove("m9"), unavailable}},
                            r.auth()));
        QCOMPARE(r.count("subathon_setup_sections"), 1);
    }
    void MS14() {
        RulesRig r;
        r.open();
        const auto refused = [&](std::string_view timer) {
            RULES(r.goals(), Goals{}.shown(false));
            QVERIFY(r.refuses({{"valid", Goals{}.set(firstGoal), conflict},
                               {"unknown", Goals{}.remove("m9"), conflict}}));
            QCOMPARE(r.count("subathon_setup_sections"), 0);
            REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(timer));
        };
        QVERIFY(r.startTimer());
        refused(l02);
        if (QTest::currentTestFailed())
            return;
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        refused(l04);
    }
    void MS15() {
        const auto other = Goals{}.with({firstGoal, secondGoal}).stored();
        bool good = true;
        for (const auto &[section, document] : std::vector<std::pair<QString, QByteArray>>{
                 {"milestones", "{}"}, {"milestones", other}, {"n", "{}"}}) {
            RulesRig r;
            r.first(sample);
            RULES(r.goals(), Goals{}.shown());
            r.saveSection(section, document, "1");
            good &= same("both", r.goals() + r.saveGoal(Goals{}.remove("m9")),
                         unavailable + unavailable);
            good &= r.count("subathon_setup_sections") == 1;
        }
        QVERIFY(good);
    }
    void MS16() {
        RulesRig r;
        r.open();
        const auto next = Goals{}.with({firstGoal, secondGoal});
        r.lose_next_commit();
        QCOMPARE(r.ending(RulesRig::post_json(goalSavePath, Goals{}.set(firstGoal).toStdString(),
                                              r.auth())),
                 closed_at_once);
        QCOMPARE(r.count("subathon_setup_sections"), 1);
        QCOMPARE(r.image("subathon_setup_sections").value(0).value(3).toString().toUtf8(),
                 next.stored());
        QCOMPARE(r.program->configuration()->file_document, sample);
        REPLY(r.goals(), unavailable);
    }

    // #1944. A trial before the Start, both requests for the running event too early, and a save
    // that the Start overtakes. Then the same change during the event, which is in force at once.
    void LR01() {
        RulesRig r;
        r.openFile(sample);
        const auto brief = timed("1500");
        const Change change{sample, "replace", "0", brief.rule};
        bool good = r.drafts({{"before the Start", draft(sample, "replace", "0", brief.rule),
                               previewed(brief.run)}});
        good &= r.changes(change, conflict, conflict);
        QVERIFY(r.startTimer());
        good &= same("crossing save", r.save(keep(sample, "replace", "0", brief.rule)), conflict);
        good &= r.trials(startRun);
        const auto others = r.others();
        const auto beside = r.beside();
        good &= r.changes(change, previewed(brief.run), saved(brief.next.file, "1", "setup/1/0"));
        good &= r.inForce(brief.next, "1", "1000") && r.trials(brief.run);
        QVERIFY(good);
        QVERIFY(r.others() == others && r.beside() == beside);
        QCOMPARE(r.count("subathon_setup_sections"), 1);
    }
    // The last rule goes while the timer is paused. The saved rules of the Start stay as they are.
    void LR02() {
        RulesRig r;
        r.openFile(sample);
        const auto brief = timed("1500");
        QVERIFY(r.keeps(keep(sample, "replace", "0", brief.rule), brief.next));
        QVERIFY(r.startTimer());
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        const QString ordinary = "subathon_setup_sections WHERE section='rules'";
        const auto row = r.image(ordinary);
        const auto others = r.others();
        const auto beside = r.beside();
        const auto none = after(brief.next.file, {});
        const Try run{none.file, "", sums("0", "0", "3600000")};
        bool good = r.started("1");
        good &= r.changes({brief.next.file, "remove", "0", "", "1"}, previewed(run, "1", ""),
                          saved(none.file, "2", ""));
        good &= r.inForce(none, "2", "3000") && r.trials(run) && r.started("0");
        QVERIFY(good);
        QVERIFY(r.others() == others && r.beside() == beside && r.image(ordinary) == row);
        REPLY(r.exchange(RulesRig::get(r.auth())), ok_reply(l04));
    }
    void LR03() { savesInGrace(false); }
    void LR04() { savesInGrace(true); }
    // The Grace period has run out, but nothing has stored that yet.
    void LR05() {
        RulesRig r;
        r.openFile(sample);
        QVERIFY(r.startTimer());
        r.now = {3720000, 3721000};
        const auto before = r.kept();
        const auto beside = r.beside();
        bool good = r.changes({sample, "remove", "9"}, conflict, conflict);
        good &= same("read", r.rules(), ok_reply(example.toStdString())) && r.runs("dry run");
        QVERIFY(good);
        QVERIFY(r.wake && r.kept() == before && r.beside() == beside);
    }
    // A recovery review waits in ordinary service.
    void LR06() {
        RulesRig r;
        pending_store(r.db);
        r.open();
        const auto before = r.kept();
        bool good = r.changes({sample, "remove", "0"}, unavailable, unavailable);
        good &= same("read", r.rules(), ok_reply(example.toStdString())) && r.runs("dry run");
        good &= same("status", r.wire(request("GET", "/api/v1/setup/status", r.auth())).bytes,
                     unavailable);
        QVERIFY(good);
        QVERIFY(!r.program->providers().is_open() && r.kept() == before);
    }
    // The clock goes back. The first trial finds that, and no later request can use the clock.
    void LR07() {
        RulesRig r;
        r.openFile(sample);
        QVERIFY(r.startTimer());
        r.now = {2000, 3000};
        QVERIFY(r.manual(true, "02"));
        r.now = {1000, 3000};
        const auto before = r.kept();
        const auto beside = r.beside();
        const Change change{sample, "replace", "0", timed("1500").rule};
        QVERIFY(!r.program->unavailable());
        bool good = same("live trial", r.tryLive(change), unavailable);
        good &= r.program->unavailable().has_value();
        good &= same("live save", r.saveLive(change), unavailable);
        good &= same("read", r.rules(), ok_reply(example.toStdString())) && r.runs("dry run");
        QVERIFY(good);
        QVERIFY(r.kept() == before && r.beside() == beside);
    }
    // Who may not change the rules, and a `scope` that no request can have.
    void LR08() {
        RulesRig r;
        r.open();
        QVERIFY(r.startTimer());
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
        const auto before = r.kept();
        const auto primitive = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
        const auto trial = live(draft(sample, "remove", "0")),
                   save = live(keep(sample, "remove", "0"));
        bool good = true;
        for (const auto &[path, body] : {std::pair{draftPath, trial}, {savePath, save}}) {
            const auto send = [&](const QByteArray &text, std::string_view lines) {
                return r.wire(RulesRig::post_json(path, text.toStdString(), lines)).bytes;
            };
            good &= same("no session", send(body, ""), unauthorized);
            good &= same("another account", send(body, bearer(token)), forbidden);
            good &= same("an origin", send(body, r.auth() + origin_line), forbidden);
            for (const std::string &lines : {r.auth(), std::string()}) { // before the credentials
                for (const auto *scope : {"\"other\"", "null", "true"})
                    good &= same(scope, send(edit(body, "\"live\"", scope), lines), primitive);
                good &= same("a long scope",
                             send(edit(body, "\"live\"", quoted(QByteArray(513, 'l'))), lines),
                             failure("HTTP/1.1 413 Payload Too Large", "resource_limit"));
            }
        }
        for (const auto path : {tryPath, "/api/v1/setup/trial"sv}) // They have no such member.
            good &= same(
                "only Bits",
                r.wire(RulesRig::post_json(path, live(bytes_of(hundred)).toStdString(), r.auth()))
                    .bytes,
                primitive);
        QVERIFY(good);
        QVERIFY(r.kept() == before);
    }
    // Only the credits of a new and of a replaced rule need the rights, also if the rule is off.
    void LR09() {
        const auto p = plain("p", "0", action("s", "1", true)),
                   b = plain("b", "0", action("t", "1", true)),
                   file = withRules('[' + sub + ',' + p + ']');
        const auto time = ran("sub", got("add", "60000", "60000")),
                   score = ran("p", points("s", "1"));
        bool good = true;
        {
            RulesRig r;
            r.openFile(file);
            QVERIFY(r.startTimer());
            const auto refused = [&](const Change &change, const char *code) {
                const auto before = r.kept();
                const auto why = refusal(code, in(change.index.toInt(), ".actions[0].delta"));
                return r.changes(change, why, why) && r.kept() == before;
            };
            QVERIFY(r.revoke("rule.delta.micro_points", false));
            good &= refused({file, "new", "1", off(b)}, "author_use");
            QVERIFY(r.revoke("rule.delta.milliseconds", true));
            good &= refused({file, "replace", "0", shorter}, "author_grant");
            const auto beside = r.beside();
            const auto both = after(file, {as(moved(p)), as(sub)}),
                       one = after(both.file, {as(sub)});
            good &= r.changes({file, "move", "1", "0"},
                              previewed({both.file, score + ',' + time,
                                         sums("2", "60000", "3660000", false, "1")}),
                              saved(both.file, "1", "setup/1/0"));
            good &= r.inForce(both, "1", "1000");
            good &= r.changes({both.file, "remove", "0", "", "1"},
                              previewed({one.file, time, sums("1", "60000", "3660000")}, "1", ""),
                              saved(one.file, "2", ""));
            good &= r.inForce(one, "2", "1000") && r.beside() == beside;
        }
        // With both rights, on a server of its own.
        RulesRig r;
        r.first(file);
        QVERIFY(r.startTimer());
        const auto more = after(file, {as(sub), fresh(b), as(p)});
        good &=
            r.changes({file, "new", "1", b},
                      previewed({more.file, time + ',' + ran("b", points("t", "1")) + ',' + score,
                                 sums("3", "60000", "3660000", false, "2")}),
                      saved(more.file, "1", "setup/1/0"));
        const auto wrong = refusal("invalid_value", "index");
        good &= r.changes({more.file, "remove", "9", "", "1"}, wrong, wrong);
        good &= same("read", r.rules(), ok_reply(more.shown.toStdString()));
        QVERIFY(good);
    }
    // Two saves from the same rules, both sent before any answer. One wins, and it does not matter
    // which. Nothing but the version and the revision now in force lets another save through.
    void LR10() {
        RulesRig r;
        r.openFile(sample);
        QVERIFY(r.startTimer());
        const std::array asked{timed("1500"), timed("1700")};
        const std::array<QByteArray, 2> ids{"0a", "0b"};
        std::array<QTcpSocket, 2> clients;
        for (std::size_t i = 0; i < clients.size(); ++i) {
            clients[i].setProxy(QNetworkProxy::NoProxy);
            clients[i].connectToHost(QHostAddress::LocalHost, r.port());
            QVERIFY(clients[i].waitForConnected(5000));
        }
        for (std::size_t i = 0; i < clients.size(); ++i) {
            const auto body = live(keep(sample, "replace", "0", asked[i].rule, "0", ids[i]));
            const auto text = bytes_of(RulesRig::post_json(savePath, body.toStdString(), r.auth()));
            QCOMPARE(clients[i].write(text), text.size());
            clients[i].flush();
        }
        QVERIFY(QTest::qWaitFor(
            [&] {
                return std::ranges::all_of(clients, [](const auto &client) {
                    return client.state() == QAbstractSocket::UnconnectedState;
                });
            },
            10000));
        const std::array replies{clients[0].readAll(), clients[1].readAll()};
        const std::size_t first = replies[0].startsWith("HTTP/1.1 200 ") ? 0 : 1;
        const auto &won = asked[first];
        REPLY(replies[first].toStdString(), saved(won.next.file, "1", "setup/1/0"));
        REPLY(replies[1 - first].toStdString(), conflict);
        QVERIFY(r.inForce(won.next, "1", "1000") && r.trials(won.run));
        const auto &id = ids[first];
        bool good =
            same("repeat", r.saveLive({sample, "replace", "0", won.rule, "0", id}), conflict);
        good &= same("old revision", r.saveLive({won.next.file, "replace", "0", won.rule, "0", id}),
                     conflict);
        good &=
            same("old version", r.saveLive({sample, "replace", "0", won.rule, "1", id}), conflict);
        QCOMPARE(r.count("subathon_setup_sections"), 1);
        const auto again = timed("1800", won.next.file, "setup/2/0");
        good &= r.changes({won.next.file, "replace", "0", again.rule, "1", id},
                          previewed(again.run, "1", "setup/2/0"),
                          saved(again.next.file, "2", "setup/2/0"));
        good &= r.inForce(again.next, "2", "1000") && r.trials(again.run);
        QVERIFY(good);
        QCOMPARE(r.count("subathon_setup_sections"), 2);
    }
    // A full queue, then a lost acknowledgement: the row is there and nothing shows it. After a
    // restart of the shipped server a live save is in force over the unchanged file.
    void LR11() {
        const auto brief = timed("1500");
        const Change change{sample, "replace", "0", brief.rule};
        {
            RulesRig r;
            r.open();
            QVERIFY(r.startTimer());
            const auto run = [&] {
                const auto body = live(keep(sample, "replace", "0", brief.rule));
                return r.ending(RulesRig::post_json(savePath, body.toStdString(), r.auth()));
            };
            Filler queue(*r.program);
            QVERIFY(queue.fill() > 0);
            QCOMPARE(run(), refused_at_once);
            QVERIFY(queue.drain());
            QCOMPARE(r.count("subathon_setup_sections"), 0);
            r.lose_next_commit();
            QCOMPARE(run(), closed_at_once);
            const auto rows = r.image("subathon_setup_sections");
            QCOMPARE(rows.size(), 1);
            QCOMPARE(rows[0][1].toString(), "live_rules");
            QCOMPARE(rows[0][3].toString().toUtf8(), brief.next.section);
            QVERIFY(!r.program->live_rules());
            REPLY(r.rules(), unavailable);
            REPLY(r.saveLive(change), unavailable);
            QCOMPARE(r.count("subathon_setup_sections"), 1);
        }
        RulesRig r;
        r.first(sample);
        QVERIFY(r.startTimer());
        REPLY(r.saveLive(change), saved(brief.next.file, "1", "setup/1/0"));
        QVERIFY(r.shutdown());
        r.closeReader();
        QVERIFY(r.bootFile(sample));
        const auto again = timed("1700", brief.next.file, "setup/2/0");
        bool good = same("read", r.rules(), ok_reply(brief.next.shown.toStdString()));
        good &= same("live trial", r.tryLive({brief.next.file, "replace", "0", again.rule}),
                     previewed(again.run, "1", "setup/2/0"));
        QVERIFY(good);
        QCOMPARE(r.count("subathon_setup_sections"), 1);
        QVERIFY(r.shutdown());
    }
    // The newest live row is damaged. Nothing falls back to the Start, and the setup trial keeps
    // the rules that are in force.
    void LR12() {
        RulesRig r;
        r.first(sample);
        QVERIFY(r.startTimer());
        const auto brief = timed("1500");
        bool good = same("live save", r.saveLive({sample, "replace", "0", brief.rule}),
                         saved(brief.next.file, "1", "setup/1/0"));
        r.exec("UPDATE subathon_setup_sections SET document='{}' WHERE section='live_rules'");
        const auto rows = r.image("subathon_setup_sections");
        good &= same("read", r.rules(), unavailable);
        good &= same("dry run", r.run(), unavailable);
        good &= r.changes({brief.next.file, "remove", "0", "", "1"}, unavailable, unavailable);
        good &= same("setup trial",
                     r.wire(RulesRig::post_json("/api/v1/setup/trial", hundred, r.auth())).bytes,
                     guided(brief.run));
        QVERIFY(good);
        QCOMPARE(rows.size(), 1);
        QVERIFY(r.image("subathon_setup_sections") == rows);
    }
    // No revision is left after the largest one.
    void LR13() {
        const QByteArray largest = "9223372036854775807";
        RulesRig r;
        r.openFile(compactFile);
        r.saveRules(compactRules, largest.toLongLong());
        QVERIFY(r.startTimer());
        const auto before = r.kept();
        const auto beside = r.beside();
        bool good = r.changes({compactFile, "remove", "9", "", largest}, unavailable, unavailable);
        good &= same("stale save", r.saveLive({compactFile, "remove", "9"}), conflict);
        good &= same("read", r.rules(), ok_reply(compactReply.toStdString()));
        good &= r.runs("dry run", edit(tried, version(sample), version(compactFile)));
        QVERIFY(good);
        QVERIFY(r.kept() == before && r.beside() == beside);
    }
};
QTEST_GUILESS_MAIN(SetupRulesTests)
#include "setup_rules_tests.moc"
