// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_guided_setup_fixture.hpp"
#include "desktop_time_setup_fixture.hpp"
#include "desktop_timer_view_fixture.hpp"
#include "subathon/desktop/rules_setup_model.hpp"

namespace subathon::desktop::test {

inline const QString kRules = QStringLiteral("api.setup-rules.v1");

// The contract's example with exactly one place changed.
inline QByteArray rulesWith(const QByteArray &part, const QByteArray &other) {
    auto body = example("setup-rules.json");
    if (body.count(part) != 1)
        qFatal("the example does not hold this once: %s", part.constData());
    return body.replace(part, other);
}

// A copy of the example's rule with this reference and name.
inline QJsonObject ruleLike(const QString &ref, const QString &name) {
    const auto document = QJsonDocument::fromJson(example("setup-rules.json"));
    auto rule = document["definitions"][0].toObject();
    rule["rule_ref"] = ref;
    rule["name"] = name;
    return rule;
}
inline HttpReply rulesOf(const QString &configuration, const QJsonArray &definitions) {
    auto body = QJsonDocument::fromJson(example("setup-rules.json")).object();
    body["configuration_ref"] = configuration;
    body["definitions"] = definitions;
    return reply(200, QJsonDocument(body).toJson());
}

// Alpha and Beta: one group, an exclusion, markup, a line break, a combining mark and two amounts
// that are no plain whole number.
inline HttpReply rulesPair(const QString &first = "20", const QString &second = "20") {
    auto alpha = ruleLike("61", "Alpha"), beta = ruleLike("62", "Beta");
    alpha["priority"] = first;
    beta["priority"] = second;
    alpha["exclusive_group_ref"] = beta["exclusive_group_ref"] = "67";
    alpha["excluded_rule_refs"] = QJsonArray{"62"};
    alpha["description"] = QString("<b>A</b>\ne") + QChar(0x301);
    alpha["actions"] = QJsonDocument::fromJson(R"([
        {"action_ref": "616464", "version_ref": "31",
         "delta": {"unit": "milliseconds", "target_ref": "6d61696e", "fixed": "-0.40"}},
        {"action_ref": "63", "version_ref": "31",
         "delta": {"unit": "micro_points", "target_ref": "70", "fixed": "1.20e+03"}}])")
                           .array();
    beta["enabled"] = false;
    beta["description"] = "";
    beta["actions"] = QJsonArray();
    return rulesOf("7061", {alpha, beta});
}

// #1785: a condition is a list of nodes; `group` puts one in front that joins all others.
inline QJsonObject leaf(const QString &tag, const QString &field, const QString &op,
                        const QJsonValue &value) {
    return {{tag, QJsonObject{{"field", field}, {"op", op}, {"value", value}}}};
}
inline QJsonObject money(const QString &field, const QString &op, const QString &amount,
                         const QString &currency) {
    return {
        {"money",
         QJsonObject{{"field", field}, {"op", op}, {"amount", amount}, {"currency", currency}}}};
}
inline QJsonObject person(const QString &op, const QString &id) {
    return {
        {"actor",
         QJsonObject{{"provider", "p"}, {"source_account", "a"}, {"actor_id", id}, {"op", op}}}};
}
inline QJsonObject state(const QString &tag, const QString &value) {
    return {{tag, QJsonObject{{"value", value}, {"op", "equal"}}}};
}
inline QJsonArray group(const QString &tag, QJsonArray leaves) {
    QJsonArray children;
    for (int i = 1; i <= leaves.size(); ++i)
        children << QString::number(i);
    leaves.prepend(QJsonObject{{tag, children}});
    return leaves;
}
inline QJsonObject trigger(const QString &kind, const QJsonArray &condition = {}) {
    return {{"kind", kind}, {"condition", condition}};
}
inline QJsonObject ruleWhen(const QString &ref, const QString &name, const QJsonArray &common,
                            const QJsonArray &triggers) {
    auto rule = ruleLike(ref, name);
    rule["common_condition"] = common;
    rule["triggers"] = triggers;
    return rule;
}
// Every kind of event, in the order of the contract.
inline QJsonArray allKinds() {
    QJsonArray triggers;
    for (const char *kind :
         {"subscription", "gift_bundle", "cheer", "payment_received", "payment_confirmed", "refund",
          "support_aggregate_change", "chat_command", "manual_adjustment", "schedule",
          "timer_expiry", "milestone_completion", "modifier_activation", "modifier_expiry",
          "named_event"})
        triggers << trigger(kind);
    return triggers;
}
// Spaces at both ends, markup, a line break and a combining mark.
inline QString ownText() { return QString(" <b>&</b>\ne") + QChar(0x301) + ' '; }
// `links` times "not", then one comparison.
inline QJsonArray notChain(int links, const QJsonObject &last) {
    QJsonArray nodes;
    for (int i = 1; i <= links; ++i)
        nodes << QJsonObject{{"not", QString::number(i)}};
    nodes << last;
    return nodes;
}
// Groups in groups, with children that are not in the order of the list.
inline QJsonArray nestedTree() {
    return {QJsonObject{{"all", QJsonArray{"2", "1"}}},
            leaf("flag", "paused", "equal", false),
            QJsonObject{{"any", QJsonArray{"4", "3"}}},
            leaf("text", "provider", "equal", ""),
            QJsonObject{{"not", "5"}},
            person("not_equal", "u")};
}
inline QJsonObject mostGifts() {
    return trigger("gift_bundle", {leaf("count", "gift_count", "at_most", "18446744073709551615")});
}
// Moments at the ends of 64 bits and one on the calendar, times and points.
inline QJsonObject ruleOfNumbers(const QString &ref, const QString &name,
                                 const QString &score = "1200000") {
    const auto number = [](const char *field, const char *op, const QString &value) {
        return leaf("integer", field, op, value);
    };
    return ruleWhen(ref, name,
                    group("all", {number("source_utc_ms", "equal", "-9223372036854775808"),
                                  number("arrival_utc_ms", "equal", "9223372036854775807"),
                                  number("source_utc_ms", "equal", "86400123"),
                                  number("main_remaining_ms", "greater", "60001"),
                                  number("grace_remaining_ms", "less", "0"),
                                  number("score_micro_points", "at_least", score)}),
                    {trigger("manual_adjustment", {number("adjustment_ms", "equal", "-60000")})});
}
// #1785: the answers of the rows BV1 to BV6 of the page.
inline std::optional<HttpReply> conditionsReply(const QString &name) {
    const auto alpha = ruleLike("61", "Alpha");
    const auto bits = [](const char *op, const char *value) {
        return trigger("cheer", {leaf("count", "bits", op, value)});
    };
    if (name == u"kind" || name == u"cycle") { // the second rule cannot be read
        auto beta = ruleLike("62", "Beta");
        beta["enabled"] = false;
        if (name == u"kind")
            beta["triggers"] = QJsonArray{trigger("future")};
        else
            beta["common_condition"] =
                QJsonArray{QJsonObject{{"not", "1"}}, QJsonObject{{"not", "1"}}};
        return rulesOf("7061", {alpha, beta});
    }
    if (name == u"Or")
        return rulesOf(
            "6f72", {ruleWhen("61", "Alpha", {leaf("flag", "paused", "equal", false)},
                              {bits("at_least", "100"), bits("less", "5"), trigger("schedule")})});
    if (name == u"Nested") {
        const auto paid =
            trigger("payment_received", {money("source_amount", "less", "-0.40", "EUR")});
        return rulesOf("6e65", {ruleWhen("61", "Alpha", nestedTree(), {mostGifts(), paid})});
    }
    if (name == u"Deep") {
        const auto text = ownText() + QString(96, 'x');
        const auto last = leaf("text", "actor_display_name", "equal", text);
        return rulesOf("6465", {ruleWhen("61", "Alpha", notChain(15, last), allKinds())});
    }
    if (name != u"Tall" && name != u"Moved")
        return {};
    auto beta = ruleOfNumbers("62", "Beta", name == u"Tall" ? "1200000" : "2300000");
    beta["description"] = QString("Viele Geschenke ").repeated(80);
    return name == u"Tall" ? rulesOf("7461", {alpha, beta})
                           : rulesOf("6d6f", {alpha, ruleLike("63", "Gamma"), beta});
}

// #1826: `rules` with the one at `index` on or off, as other settings.
inline HttpReply switched(const HttpReply &rules, int index, bool on,
                          const QString &configuration) {
    auto list = QJsonDocument::fromJson(rules.body)["definitions"].toArray();
    auto rule = list[index].toObject();
    if (rule["enabled"] == on)
        qFatal("the rule is so already");
    rule["enabled"] = on;
    list[index] = rule;
    return rulesOf(configuration, list);
}
// #1827: the same as saved with revision 1, which gives the rule and its actions a new version.
inline HttpReply savedAs(const HttpReply &rules, int index, bool on, const QString &configuration) {
    auto list =
        QJsonDocument::fromJson(switched(rules, index, on, configuration).body)["definitions"]
            .toArray();
    auto rule = list[index].toObject();
    auto actions = rule["actions"].toArray();
    for (QJsonValueRef action : actions) {
        auto versioned = action.toObject();
        versioned["version_ref"] = "73657475702f312f30";
        action = versioned;
    }
    rule["actions"] = actions;
    rule["version_ref"] = "73657475702f312f30";
    list[index] = rule;
    return rulesOf(configuration, list);
}

// #1838: the rules of a reply, to be put together anew.
inline QJsonArray listOf(const HttpReply &rules) {
    return QJsonDocument::fromJson(rules.body)["definitions"].toArray();
}
// `rule` as the server stores it with revision 1. A move leaves the versions of the `actions`.
inline QJsonObject stamped(QJsonObject rule, bool actions = true) {
    const QString version = "73657475702f312f30";
    rule["version_ref"] = version;
    QJsonArray all;
    for (const QJsonValue action : rule["actions"].toArray()) {
        auto one = action.toObject();
        if (actions)
            one["version_ref"] = version;
        all << one;
    }
    rule["actions"] = all;
    return rule;
}
// Alpha and Beta, both on and equal in one group. Beta adds 17 ms.
inline HttpReply equalRules() {
    auto alpha = ruleLike("61", "Alpha"), beta = ruleLike("62", "Beta");
    alpha["exclusive_group_ref"] = beta["exclusive_group_ref"] = "67";
    beta["actions"] = QJsonDocument::fromJson(R"([{"action_ref": "62", "version_ref": "31",
        "delta": {"unit": "milliseconds", "target_ref": "6d61696e", "fixed": "17"}}])")
                          .array();
    return rulesOf("74", {alpha, beta});
}

// #1839: `rules` as other settings, each of these with another value of one member of a rule.
struct Member {
    int index;
    const char *name;
    QJsonValue value;
};
inline HttpReply rulesWithMembers(const HttpReply &rules, const QString &configuration,
                                  const QList<Member> &members) {
    auto list = listOf(rules);
    for (const auto &[index, name, value] : members) {
        auto rule = list[index].toObject();
        if (!rule.contains(name))
            qFatal("a rule has no such member: %s", name);
        rule[name] = value;
        list[index] = rule;
    }
    return rulesOf(configuration, list);
}

// #418: the settings of the rows about a trial. "K" is one group of four rules: Alpha also excludes
// Beta, and Delta is off; its first change is the example's own. The others have only Alpha;
// "milliseconds" and "micro_points" give it two changes of this unit.
inline std::optional<HttpReply> settingsToTry(const QString &name) {
    const auto change = [](const char *ref, const QString &unit, const char *fixed) {
        const QJsonObject delta{{"unit", unit}, {"target_ref", "70"}, {"fixed", fixed}};
        return QJsonObject{{"action_ref", ref}, {"version_ref", "31"}, {"delta", delta}};
    };
    auto alpha = ruleLike("61", "Alpha");
    if (name == u"milliseconds" || name == u"micro_points") {
        alpha["actions"] = QJsonArray{change("616464", name, "1"), change("63", name, "1")};
        return rulesOf("6c", {alpha});
    }
    if (name == u"limit_reached")
        return rulesOf("6c72", {alpha});
    if (name == u"unsupported_rule") {
        alpha["actions"] = QJsonArray{change("616464", "milliseconds", "-60000")};
        return rulesOf("7572", {alpha});
    }
    if (name == u"missing_fact") {
        alpha["common_condition"] = notChain(1, leaf("text", "actor_display_name", "equal", "x"));
        return rulesOf("6d66", {alpha});
    }
    if (name == u"Apart") { // #1826: Beta is lower in the group of Alpha, the others have none
        auto beta = ruleLike("62", "Beta");
        alpha["exclusive_group_ref"] = beta["exclusive_group_ref"] = "67";
        alpha["priority"] = "20";
        return rulesOf("6170", {alpha, beta, ruleLike("63", "Gamma"), ruleLike("64", "Delta")});
    }
    if (name == u"Groups") { // #1833: the same with Gamma alone in a second group
        auto four = QJsonDocument::fromJson(settingsToTry("Apart")->body)["definitions"].toArray();
        auto gamma = four[2].toObject();
        gamma["exclusive_group_ref"] = "68";
        four[2] = gamma;
        return rulesOf("6171", four);
    }
    if (name == u"K0") // #1826: with Alpha off
        return switched(*settingsToTry("K"), 0, false, "6a");
    if (name == u"G saved") // #1827: after the save of its switch, as K0 with Alpha on
        return savedAs(reply(200, example("setup-rules.json")), 0, false, "7273");
    if (name == u"K saved")
        return savedAs(*settingsToTry("K0"), 0, true, "6b");
    if (name != u"K")
        return {};
    alpha["excluded_rule_refs"] = QJsonArray{"62"};
    alpha["actions"] =
        QJsonArray{alpha["actions"].toArray()[0], change("63", "micro_points", "1200000")};
    QJsonArray four{alpha, ruleLike("62", "Beta"), ruleLike("63", "Gamma"),
                    ruleLike("64", "Delta")};
    for (QJsonValueRef rule : four) {
        auto grouped = rule.toObject();
        grouped["priority"] = "20";
        grouped["exclusive_group_ref"] = "67";
        grouped["enabled"] = grouped["name"] != "Delta";
        rule = grouped;
    }
    return rulesOf("6b", four);
}

// #1837: an action of a request, which names no target when it leaves that to the server.
inline QJsonObject actionOf(const QString &ref, const QString &unit, const QString &fixed,
                            const QString &target = {}) {
    QJsonObject delta{{"unit", unit}, {"fixed", fixed}};
    if (!target.isEmpty())
        delta["target_ref"] = target;
    return {{"action_ref", ref}, {"delta", delta}};
}
inline QString unitOf(const QString &word) {
    return word == u"time" ? "milliseconds" : "micro_points";
}
// "Empty" is only Alpha without an action. "First 66 time 1" is Empty after the save of its first
// one, as the settings 66: the server gives the version and the target.
inline HttpReply firstReply(const QString &name) {
    auto alpha = ruleLike("61", "Alpha");
    alpha["actions"] = QJsonArray();
    const auto parts = name.split(' ');
    if (parts.size() == 1)
        return rulesOf("65", {alpha});
    auto action = actionOf("616374696f6e2f31", unitOf(parts[2]), parts[3],
                           parts[2] == u"time" ? "6d61696e" : "706f6f6c");
    action["version_ref"] = alpha["version_ref"] = "73657475702f312f30";
    alpha["actions"] = QJsonArray{action};
    return rulesOf(parts[1], {alpha});
}

// #1891: the two actions of Pair, as a request keeps them, and the first one that a list gets.
inline const QString kNewAction = QStringLiteral("616374696f6e2f31"); // "action/1"
inline QJsonObject pairTime() { return actionOf("616464", "milliseconds", "-0.40", "6d61696e"); }
inline QJsonObject pairPoints() { return actionOf("63", "micro_points", "1.20e+03", "70"); }
// `rules` as other settings, in which the first rule has these actions.
inline HttpReply rulesWithActions(const HttpReply &rules, const QString &configuration,
                                  const QJsonArray &actions) {
    QJsonArray versioned;
    for (const QJsonValue action : actions) {
        auto one = action.toObject();
        one["version_ref"] = "31";
        versioned << one;
    }
    return rulesWithMembers(rules, configuration, {{0, "actions", versioned}});
}
// The same as saved with revision 1. Each action names the target that it has then.
inline HttpReply savedActions(const HttpReply &rules, const QString &configuration,
                              const QJsonArray &actions) {
    auto list = listOf(rulesWithActions(rules, configuration, actions));
    list[0] = stamped(list[0].toObject());
    return rulesOf(configuration, list);
}

// #1901: the two triggers of Alpha, `rules` as other settings with these triggers of the first
// rule, and the same as saved with revision 1.
inline QJsonObject tierOf(const QString &kind) {
    return trigger(kind, {leaf("text", "subscription_tier", "equal", "1000")});
}
inline QJsonObject bigCheer() {
    return trigger("cheer", {leaf("count", "bits", "at_least", "100")});
}
inline HttpReply rulesWithTriggers(const HttpReply &rules, const QString &configuration,
                                   const QJsonArray &triggers) {
    return rulesWithMembers(rules, configuration, {{0, "triggers", triggers}});
}
inline HttpReply savedTriggers(const HttpReply &rules, const QString &configuration,
                               const QJsonArray &triggers) {
    auto list = listOf(rulesWithTriggers(rules, configuration, triggers));
    list[0] = stamped(list[0].toObject());
    return rulesOf(configuration, list);
}

// "G" is the contract's example, "E0" has no rules and "Many" has six; "Long" is Many with a number
// in the first name and a long last description. "future" has an unknown unit and "unusable"
// nothing. Otherwise a status.
inline HttpReply rulesReply(const QString &name) {
    if (const int status = name.toInt())
        return status == 503 ? unavailable() : reply(status, {});
    if (name == u"G" || name == u"future")
        return reply(200, rulesWith("milliseconds", name == u"G" ? "milliseconds" : "future"));
    if (name == u"E0" || name == u"unusable")
        return name == u"E0" ? rulesOf("6530", {}) : reply(200, "{}");
    if (name == u"Pair")
        return rulesPair();
    if (name == u"Empty" || name.startsWith(u"First "))
        return firstReply(name);
    if (name == u"T")
        return equalRules();
    if (name == u"T saved") { // #1839: with revision 1, and Alpha excludes Beta
        auto list = listOf(
            rulesWithMembers(equalRules(), "b4", {{0, "excluded_rule_refs", QJsonArray{"62"}}}));
        list[0] = stamped(list[0].toObject());
        return rulesOf("b4", list);
    }
    if (name == u"Cat") { // #1838: G as saved with another name and no description
        auto rule = listOf(rulesReply("G"))[0].toObject();
        rule["name"] = QString(QChar(0x732B));
        rule["description"] = "";
        return rulesOf("8b", {stamped(rule)});
    }
    if (name == u"c1") // #1891: Pair with a third action, which adds 17 ms
        return savedActions(
            rulesPair(), "c1",
            {pairTime(), pairPoints(), actionOf(kNewAction, "milliseconds", "17", "6d61696e")});
    if (name == u"d1") // #1901: Pair with a third trigger, and Alpha alone with these
        return savedTriggers(rulesPair(), "d1",
                             {tierOf("subscription"), bigCheer(), trigger("cheer")});
    if (name == u"e2") // #1911: One cheer with a second condition, and Alpha alone with both
        return savedTriggers(
            rulesReply("One cheer"), "e2",
            {trigger("cheer", group("all", {leaf("count", "bits", "at_least", "100"),
                                            leaf("count", "bits", "at_most", "500")}))});
    if (name == u"Schedule" || name == u"One cheer")
        return rulesWithTriggers(rulesOf("71", {ruleLike("61", "Alpha")}),
                                 name == u"Schedule" ? "7333" : "7334",
                                 name == u"Schedule" ? QJsonArray{trigger("schedule"), bigCheer()}
                                                     : QJsonArray{bigCheer()});
    if (name == u"Tips") // #1955: a cheer, and a payment that has to be confirmed
        return rulesWithTriggers(
            rulesOf("71", {ruleLike("61", "Alpha")}), "7337",
            {bigCheer(), trigger("payment_received", {state("payment_evidence", "confirmed")})});
    if (name == u"Exact name") // R1955-1: a line end and a no-break space in a saved condition
        return rulesWithTriggers(rulesOf("71", {ruleLike("61", "Alpha")}), "7338",
                                 {trigger("cheer", {leaf("text", "actor_display_name", "equal",
                                                         QString("A\r\nB") + QChar(0xA0) + 'c')})});
    if (name == u"Thirty") { // R1901-1: a condition that is taller than the window
        QJsonArray children, nodes;
        for (int i = 1; i <= 30; ++i) {
            children << QString::number(i);
            nodes << leaf("count", "bits", "at_least", "100");
        }
        nodes.prepend(QJsonObject{{"all", children}});
        return rulesWithTriggers(rulesOf("71", {ruleLike("61", "Alpha")}), "7335",
                                 {trigger("cheer", nodes), trigger("subscription")});
    }
    if (const auto conditions = conditionsReply(name))
        return *conditions;
    if (const auto settings = settingsToTry(name))
        return *settings;
    if (name != u"Many" && name != u"Long")
        qFatal("unknown rules");
    const bool longest = name == u"Long";
    QJsonArray rules;
    for (int i = 0; i < 6; ++i)
        rules << ruleLike(QString::number(61 + i),
                          longest && !i ? "50 gifts" : QString(QChar('A' + i)));
    if (longest) {
        auto last = rules.takeAt(5).toObject();
        last["description"] = QString("Viele Geschenke ").repeated(40);
        rules << last;
    }
    return rulesOf(longest ? "6c6f" : "6d61", rules);
}

// #418: `body` with exactly one place changed.
inline QByteArray changed(QByteArray body, const QByteArray &part, const QByteArray &other) {
    if (body.count(part) != 1)
        qFatal("the body does not hold this once: %s", part.constData());
    return body.replace(part, other);
}
// The answer to a trial, written out. `totals` are the five values, or empty beside a reason.
inline QByteArray tried(const QByteArray &configuration, const QByteArray &bits,
                        const QByteArray &reason, const QByteArray &totals, const QByteArray &rules,
                        const QByteArray &ties = "[]") {
    const auto values = totals.split(' ');
    const auto figures = totals.isEmpty()
                             ? QByteArray("null")
                             : R"({"matched_rules":")" + values[0] + R"(","main_delta_ms":")" +
                                   values[1] + R"(","main_after_ms":")" + values[2] +
                                   R"(","score_delta_micro_points":")" + values[3] +
                                   R"(","limited":)" + values[4] + '}';
    return R"({"simulated":true,"bits":")" + bits + R"(","configuration_ref":")" + configuration +
           R"(","reason":)" + (reason.isEmpty() ? QByteArray("null") : '"' + reason + '"') +
           R"(,"totals":)" + figures + R"(,"rules":)" + rules + R"(,"priority_ties":)" + ties +
           R"(,"not_covered":["other_events","live_state","permissions","milestones","providers"]})";
}
inline QByteArray decided(const QByteArray &rule, const QByteArray &decision,
                          const QByteArray &actions = {}, const QByteArray &blocker = {}) {
    return R"({"rule_ref":")" + rule + R"(","decision":")" + decision + R"(","blocked_by":)" +
           (blocker.isEmpty() ? QByteArray("null") : '"' + blocker + '"') + R"(,"actions":[)" +
           actions + "]}";
}
inline QByteArray effect(const QByteArray &action, const QByteArray &unit,
                         const QByteArray &requested, const QByteArray &applied,
                         const QByteArray &limited = "false") {
    return R"({"action_ref":")" + action + R"(","unit":")" + unit + R"(","requested":")" +
           requested + R"(","applied":")" + applied + R"(","limited":)" + limited + '}';
}
// The answer for the settings of the same name, "Z" and "99" for G. Otherwise a status, "unusable"
// or "moved", which is Z with the settings of other rules.
inline QByteArray triedBody(const QString &name) {
    const auto z = example("setup-rules-try.json").trimmed();
    const auto version = QJsonDocument::fromJson(z)["configuration_ref"].toString().toLatin1();
    if (name == u"Z")
        return z;
    if (name == u"moved")
        return changed(z, version, "7061");
    if (name == u"99")
        return tried(version, "99", {}, "0 0 3600000 0 false",
                     '[' + decided("737562", "condition_no_match") + ']');
    if (name == u"E0")
        return tried("6530", "100", {}, "0 0 3600000 0 false", "[]");
    if (name == u"Pair")
        return tried("7061", "100", {}, "1 0 3600000 1200 false",
                     '[' +
                         decided("61", "selected",
                                 effect("616464", "milliseconds", "0", "0") + ',' +
                                     effect("63", "micro_points", "1200", "1200")) +
                         ',' + decided("62", "disabled") + ']');
    if (name == u"K")
        return tried("6b", "100", {}, "1 10000 3610000 1200000 true",
                     '[' +
                         decided("61", "selected",
                                 effect("616464", "milliseconds", "60000", "10000", "true") + ',' +
                                     effect("63", "micro_points", "1200000", "1200000")) +
                         ',' + decided("62", "excluded", {}, "61") + ',' +
                         decided("63", "exclusive_group", {}, "61") + ',' +
                         decided("64", "disabled") + ']',
                     R"([["61","62","63"]])");
    if (name == u"Groups")
        return changed(triedBody("Apart"), R"("6170")", R"("6171")");
    if (name == u"Apart") {
        const auto minute = effect("616464", "milliseconds", "60000", "60000");
        return tried("6170", "100", {}, "3 180000 3780000 0 false",
                     '[' + decided("61", "selected", minute) + ',' +
                         decided("62", "exclusive_group", {}, "61") + ',' +
                         decided("63", "selected", minute) + ',' +
                         decided("64", "selected", minute) + ']');
    }
    if (name == u"missing_fact")
        return tried("6d66", "100", "missing_fact", {},
                     '[' + decided("61", "condition_unknown") + ']');
    if (name == u"unsupported_rule")
        return tried("7572", "100", "unsupported_rule", {}, '[' + decided("61", "selected") + ']');
    if (name != u"limit_reached")
        qFatal("unknown trial");
    return tried("6c72", "100", "limit_reached", {}, "null");
}
inline HttpReply triedReply(const QString &name) {
    if (const int status = name.toInt(); status > 99)
        return status == 503 ? unavailable() : reply(status, {});
    return reply(200, name == u"unusable" ? QByteArray("{}") : triedBody(name));
}

// #1826: the request that switches the rule of the example off, written out.
inline QByteArray draftOfG() {
    const auto version =
        QJsonDocument::fromJson(example("setup-rules.json"))["configuration_ref"].toString();
    const QByteArray rule =
        R"({"rule_ref":"737562","name":"Subscription or cheer",)"
        R"("description":"One minute per qualifying event","enabled":false,"priority":"0",)"
        R"("exclusive_group_ref":null,"excluded_rule_refs":[],"common_condition":[],"triggers":[)"
        R"({"kind":"subscription","condition":[{"text":{"field":"subscription_tier",)"
        R"("op":"equal","value":"1000"}}]},{"kind":"cheer","condition":[{"count":)"
        R"({"field":"bits","op":"at_least","value":"100"}}]}],"actions":[{"action_ref":"616464",)"
        R"("delta":{"unit":"milliseconds","target_ref":"6d61696e","fixed":"60000"}}]})";
    return R"({"bits":"100","configuration_ref":")" + version.toLatin1() +
           R"(","kind":"replace","index":"0","definition":")" +
           QByteArray(rule).replace('"', R"(\")") + "\"}";
}
// #1837: what a draft of 100 Bits says when it gives the first of `rules` these actions.
inline QJsonObject draftWith(const HttpReply &rules, const QJsonArray &actions) {
    const auto read = QJsonDocument::fromJson(rules.body);
    auto rule = read["definitions"][0].toObject();
    rule.remove("version_ref");
    rule["actions"] = actions;
    return {{"bits", "100"},
            {"configuration_ref", read["configuration_ref"]},
            {"kind", "replace"},
            {"index", "0"},
            {"definition", rule}};
}
// Such a request with the rule read from its text, since the order of its members is free. Qt
// drops a U+FEFF at the start of a text, unless it is escaped.
inline QJsonObject draftIn(const QByteArray &body) {
    auto request = QJsonDocument::fromJson(body).object();
    const auto text = request["definition"].toString().toUtf8();
    request["definition"] =
        QJsonDocument::fromJson(QByteArray(text).replace("\xEF\xBB\xBF", "\\ufeff")).object();
    return request;
}
// The answers to a change: `trial` as triedBody writes it, or why the server would not save it.
inline QByteArray acceptedBody(const QByteArray &trial, const QByteArray &revision = "0",
                               const QByteArray &version = "73657475702f312f30") {
    return R"({"accepted":true,"revision":")" + revision + R"(","version_ref":")" + version +
           R"(","trial":)" + trial + '}';
}
inline QByteArray refusedBody(const QByteArray &code, const QByteArray &place) {
    return R"({"accepted":false,"code":")" + code + R"(","place":")" + place +
           R"(","detail":null})";
}
// #1837: the trial of new amounts, with the settings it names and the time after it. "Pair 7062 1
// 3600001 0" gives the two actions of Alpha 1 ms and no points, "First 66 time 1 3600001" the first
// action of Empty 1 ms. Each is applied in full.
inline HttpReply amountsReply(const QString &name) {
    const auto parts = name.toLatin1().split(' ');
    const bool pair = parts[0] == "Pair", time = pair || parts[2] == "time";
    const auto ms = pair ? parts[2] : time ? parts[3] : QByteArray("0");
    const auto points = pair ? parts[4] : time ? QByteArray("0") : parts[3];
    const auto after = pair ? parts[3] : parts[4];
    const auto effects =
        pair ? effect("616464", "milliseconds", ms, ms) + ',' +
                   effect("63", "micro_points", points, points)
             : effect("616374696f6e2f31", unitOf(parts[2]).toLatin1(), parts[3], parts[3]);
    return reply(200, acceptedBody(tried(
                          parts[1], "100", {}, "1 " + ms + ' ' + after + ' ' + points + " false",
                          '[' + decided("61", "selected", effects) +
                              (pair ? ',' + decided("62", "disabled") : QByteArray()) + ']')));
}
// #1838: the answers to a change of the list. Only a removal has no version.
inline QByteArray unversioned(const QByteArray &body) {
    return changed(body, R"("73657475702f312f30")", "null");
}
// Of G with other texts, named "Texts 8a" after the settings; of equalRules() "Alone 8c" without
// Alpha and "Beta first 85" in the other order.
inline HttpReply orderReply(const QString &name) {
    const auto settings = name.section(' ', -1).toLatin1();
    const auto beta = decided("62", "selected", effect("62", "milliseconds", "17", "17"));
    const QByteArray totals = "1 17 3600017 0 false";
    if (name.startsWith(u"Texts "))
        return reply(200, acceptedBody(tried(
                              settings, "100", {}, "1 60000 3660000 0 false",
                              '[' +
                                  decided("737562", "selected",
                                          effect("616464", "milliseconds", "60000", "60000")) +
                                  ']')));
    if (name.startsWith(u"Alone "))
        return reply(
            200, unversioned(acceptedBody(tried(settings, "100", {}, totals, '[' + beta + ']'))));
    return reply(
        200, acceptedBody(tried(settings, "100", {}, totals,
                                '[' + beta + ',' + decided("61", "exclusive_group", {}, "62") + ']',
                                R"([["62","61"]])")));
}
// #1839: a trial of Alpha, which adds a minute, and Beta with its 17 ms: "both" take effect, or the
// named one alone, and then how it blocks the other, as "61 excluded".
inline QByteArray duel(const QByteArray &settings, const QByteArray &who,
                       const QByteArray &ties = "[]") {
    const auto alpha =
        decided("61", "selected", effect("616464", "milliseconds", "60000", "60000"));
    const auto beta = decided("62", "selected", effect("62", "milliseconds", "17", "17"));
    const auto how = who.mid(3);
    if (who == "both")
        return tried(settings, "100", {}, "2 60017 3660017 0 false", '[' + alpha + ',' + beta + ']',
                     ties);
    if (who.startsWith("61 "))
        return tried(settings, "100", {}, "1 60000 3660000 0 false",
                     '[' + alpha + ',' + decided("62", how, {}, "61") + ']', ties);
    return tried(settings, "100", {}, "1 17 3600017 0 false",
                 '[' + decided("61", how, {}, "62") + ',' + beta + ']', ties);
}
// Why the server would not save an exclusion, with the place in the changed rules.
inline HttpReply edgeRefused(const QByteArray &place, const QByteArray &detail) {
    return reply(200, changed(refusedBody("invalid_value", "rules.definitions" + place), "null",
                              '"' + detail + '"'));
}
// #1891: a trial of Alpha with other actions, alone or with Beta, which is off, and what those of
// Pair do in it.
inline QByteArray listTrial(const QByteArray &settings, const QByteArray &totals,
                            const QByteArray &effects, bool pair = true) {
    const auto beta = pair ? ',' + decided("62", "disabled") : QByteArray();
    return acceptedBody(
        tried(settings, "100", {}, totals, '[' + decided("61", "selected", effects) + beta + ']'));
}
inline const QByteArray kTimeRun = effect("616464", "milliseconds", "0", "0");
inline const QByteArray kPointsRun = effect("63", "micro_points", "1200", "1200");
inline const QByteArray kNewRun = effect(kNewAction.toLatin1(), "milliseconds", "17", "17");
// #1901: a trial of Pair and one of Alpha alone, in which Alpha takes effect once.
inline QByteArray pairHit(const QByteArray &settings) {
    return tried(settings, "100", {}, "1 0 3600000 1200 false",
                 '[' + decided("61", "selected", kTimeRun + ',' + kPointsRun) + ',' +
                     decided("62", "disabled") + ']');
}
inline QByteArray soloHit(const QByteArray &settings) {
    const auto minute = effect("616464", "milliseconds", "60000", "60000");
    return tried(settings, "100", {}, "1 60000 3660000 0 false",
                 '[' + decided("61", "selected", minute) + ']');
}
// The same if a fact is missing, so that nothing is known of Alpha.
inline QByteArray soloUnknown(const QByteArray &settings) {
    return tried(settings, "100", "missing_fact", {},
                 '[' + decided("61", "condition_unknown") + ']');
}
// "G off" and "K on", which is K0 with Alpha on again; one of amountsReply or orderReply; "Duel b4
// 61 excluded tie" for a duel; "rank 0 1" if the first rule may not exclude the second one; a code
// with its place, or a status with its code.
inline HttpReply draftReply(const QString &name) {
    if (name == u"G off")
        return reply(200, acceptedBody(tried("7273", "100", {}, "0 0 3600000 0 false",
                                             '[' + decided("737562", "disabled") + ']')));
    if (name == u"G off last") // #1883: the last revision there is
        return reply(200, changed(draftReply("G off").body, R"("revision":"0")",
                                  R"("revision":"9223372036854775807")"));
    if (name == u"K on")
        return reply(200, acceptedBody(triedBody("K")));
    if (name == u"c1") // #1891: Pair with a third action, and in the other order
        return reply(200, listTrial("c1", "1 17 3600017 1200 false",
                                    kTimeRun + ',' + kPointsRun + ',' + kNewRun));
    if (name == u"c8")
        return reply(200, listTrial("c8", "1 0 3600000 1200 false", kPointsRun + ',' + kTimeRun));
    if (name == u"d1" || name == u"df") // #1901
        return reply(200, acceptedBody(name == u"d1" ? pairHit("d1") : soloHit("df")));
    if (name == u"e2") // #1911
        return reply(200, acceptedBody(soloHit("e2")));
    if (name == u"f6") // #1912
        return reply(200, acceptedBody(soloHit("f6")));
    if (name == u"a5") // #1955
        return reply(200, acceptedBody(soloHit("a5")));
    if (name == u"a6")
        return reply(200, acceptedBody(soloUnknown("a6")));
    if (name.startsWith(u"Pair ") || name.startsWith(u"First "))
        return amountsReply(name);
    if (name.startsWith(u"Texts ") || name.startsWith(u"Alone ") || name.startsWith(u"Beta "))
        return orderReply(name);
    const auto parts = name.toLatin1().split(' ');
    if (parts[0] == "Duel")
        return reply(200, acceptedBody(duel(parts[1], parts[2] + ' ' + parts[3],
                                            parts.size() > 4 ? R"([["61","62"]])" : "[]")));
    if (parts[0] == "rank")
        return edgeRefused('[' + parts[1] + "].excluded_rule_refs[0]",
                           "rules.definitions[" + parts[2] + "] does not rank lower");
    const auto first = name.section(' ', 0, 0), second = name.section(' ', 1);
    if (const int status = first.toInt())
        return second.isEmpty() ? reply(status, {}) : timeRefused(status, second.toLatin1());
    return reply(200, refusedBody(first.toLatin1(), second.toLatin1()));
}

// #1827: the ID of a save with exactly the members of the draft `sent` without the Bits, and this
// revision, or empty.
inline QString ruleSaveId(const QByteArray &body, QJsonObject sent, const QString &revision) {
    static const QRegularExpression hex(QRegularExpression::anchoredPattern("[0-9a-f]{32}"));
    auto save = draftIn(body);
    const auto id = save.take("operation_id").toString();
    sent.remove("bits");
    sent["expected_revision"] = revision;
    return save == sent && body.count(R"("operation_id")") == 1 && hex.match(id).hasMatch()
               ? id
               : QString();
}
inline QByteArray saveOfG() {
    return changed(draftOfG(), R"("bits":"100",)", "").chopped(1) + R"(,"operation_id":")" +
           QByteArray(32, 'a') + R"(","expected_revision":"0"})";
}
// The answers to a save: "saved" with the settings and the revision now in force, 1 if it is left
// out, or as to a draft.
inline QByteArray savedBody(const QByteArray &configuration, const QByteArray &revision = "1",
                            const QByteArray &version = "73657475702f312f30") {
    return R"({"accepted":true,"revision":")" + revision + R"(","configuration_ref":")" +
           configuration + R"(","version_ref":")" + version + "\"}";
}
inline HttpReply saveReply(const QString &name) {
    const auto parts = name.toLatin1().split(' ');
    return parts[0] != "saved" ? draftReply(name)
                               : reply(200, savedBody(parts[1], parts.value(2, "1")));
}

// Answers a read at once with `rulesAlways`, or holds it until the test does. Every name is its
// own.
struct RulesPeer : RulesSetupTransport {
    int rulesReads = 0;
    bool rulesValid = true; // every read came alone and with the bearer
    QByteArray rulesBearer = timerAuthorization();
    std::optional<HttpReply> rulesAlways;
    Completion rulesPending;
    QList<Completion> rulesLate; // cancelled ones

    void readRules(const QByteArray &authorization, Completion completion) override {
        ++rulesReads;
        rulesValid &= !rulesPending && !savePending && authorization == rulesBearer;
        if (rulesAlways)
            return completion(*rulesAlways);
        rulesPending = std::move(completion);
    }
    void cancelRules() override {
        if (rulesPending)
            rulesLate << std::exchange(rulesPending, {});
    }
    // #418: a trial is always held. It may be out beside a read, but not beside another trial.
    QStringList tries; // the Bits sent
    Completion tryPending;
    QList<Completion> triesLate;
    void tryRules(const QByteArray &authorization, const QString &bits,
                  Completion completion) override {
        rulesValid &= !tryPending && !draftPending && !savePending && authorization == rulesBearer;
        tries << bits;
        tryPending = std::move(completion);
    }
    void cancelTry() override {
        if (tryPending)
            triesLate << std::exchange(tryPending, {});
        if (draftPending)
            draftsLate << std::exchange(draftPending, {});
    }
    // #1826: the trial of a change is held too, and never beside one of the rules.
    QList<QByteArray> drafts; // the requests sent
    Completion draftPending;
    QList<Completion> draftsLate;
    QByteArray host() const override { return "127.0.0.1"; }
    void tryDraft(const QByteArray &authorization, const QByteArray &body,
                  Completion completion) override {
        rulesValid &= !tryPending && !draftPending && !savePending && authorization == rulesBearer;
        drafts << QByteArray(body.constData(), body.size());
        draftPending = std::move(completion);
    }
    // #1827: a save is held too, and never beside anything else.
    QList<QByteArray> saves;
    Completion savePending;
    QList<Completion> savesLate;
    void saveDraft(const QByteArray &authorization, const QByteArray &body,
                   Completion completion) override {
        rulesValid &= !rulesPending && !tryPending && !draftPending && !savePending &&
                      authorization == rulesBearer;
        saves << QByteArray(body.constData(), body.size());
        savePending = std::move(completion);
    }
    void cancelSave() override {
        if (savePending)
            savesLate << std::exchange(savePending, {});
    }
    bool saveAnswer(TransportResult result) {
        if (!rulesValid || !savePending)
            return false;
        std::exchange(savePending, {})(std::move(result));
        return true;
    }
    bool draftAnswer(TransportResult result) {
        if (!rulesValid || !draftPending)
            return false;
        std::exchange(draftPending, {})(std::move(result));
        return true;
    }
    bool tryAnswer(TransportResult result) {
        if (!rulesValid || !tryPending)
            return false;
        std::exchange(tryPending, {})(std::move(result));
        return true;
    }
    bool rulesAnswer(TransportResult result) {
        if (!rulesValid || !rulesPending)
            return false;
        std::exchange(rulesPending, {})(std::move(result));
        return true;
    }
};

struct RulesRig : TimerRig, RulesPeer {
    FakeClock poll;
    QTimeZone zone = QTimeZone::UTC; // of the computer
    RulesSetupModel model{poll, [this] { return poll.now(); }, [this] { return zone; }};

    explicit RulesRig(const QString &capability = kRules)
        : TimerRig(negotiatedWith({"api.login.v1", capability})) {
        model.bind(connection, login, *this);
    }
    explicit RulesRig(HttpReply capabilities) : TimerRig(std::move(capabilities)) {} // not bound
    // What the model says: the names of the rules, with the selected one in brackets.
    QString at() const {
        QStringList said{model.offered() ? "offered" : "absent", model.statusId()};
        const auto rules = model.rules();
        for (int i = 0; i < rules.size(); ++i) {
            const auto name = rules[i].toMap()["name"].toString();
            said << (i == model.selected() ? '[' + name + ']' : name);
        }
        said.removeAll("");
        return said.join(" | ");
    }
    // Signs in and says how many reads that started, then enters the page.
    QString begin() {
        signIn();
        const bool in = login.state() == LoginModel::State::SignedIn;
        const auto before =
            QString(in ? "in, " : "refused, ") + QString::number(rulesReads) + ", " + at();
        model.enter();
        return before + " / " + QString::number(rulesReads) + ", " + at();
    }
    // Answers the next read, which starts at the latest one second later.
    QString next(const TransportResult &result) {
        if (!rulesPending)
            poll.advance(std::chrono::seconds(1));
        return rulesAnswer(result) ? at() : "no read";
    }
};

// #1826: with the time settings of the same sign-in, which say whether the event has started. Not
// `timed`, only the guided setup says it.
struct DraftRig : RulesRig, TimePeer, SetupPeer {
    FakeClock timePoll, statusPoll;
    GuidedSetupModel guide{statusPoll, [this] { return statusPoll.now(); }};
    TimeSetupModel time{timePoll, [this] { return timePoll.now(); },
                        [] { return QTimeZone(QTimeZone::UTC); }};

    explicit DraftRig(bool timed = true)
        : DraftRig(QStringList{timed ? kTime : "api.setup-status.v1"}) {}
    explicit DraftRig(const QStringList &sources)
        : RulesRig(negotiatedWith(QStringList{"api.login.v1", kRules} + sources)) {
        time.bind(connection, login, *this);
        guide.bind(connection, login, *this);
        model.bind(connection, login, *this, &time, &guide);
    }
    // Answers the read of the one that says it.
    bool notStarted() { return timeAnswer(timeReply("G")) || get.deliver(setupSample()); }
};

} // namespace subathon::desktop::test
