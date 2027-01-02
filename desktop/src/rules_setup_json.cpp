// SPDX-License-Identifier: GPL-3.0-or-later
#include "rules_setup_json.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "local_moment.hpp"
#include "milestone_progress_json.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>

#include <limits>

namespace subathon::desktop::rules_json {
namespace {
using http_json::hasExactMembers;

const QString kMalformed = QStringLiteral("time.protocol");
const QString kUnknown = QStringLiteral("rules.unknown");

// A whole number in its plain spelling, if it fits signed 64 bits.
std::optional<qint64> number(const QString &text) {
    bool ok = false;
    const auto value = text.toLongLong(&ok);
    return ok && QString::number(value) == text ? std::optional(value) : std::nullopt;
}

bool areStrings(const QJsonObject &object, const QStringList &names) {
    return std::ranges::all_of(names, [&](const auto &name) { return object[name].isString(); });
}

bool isDecimal(const QString &text) {
    static const QRegularExpression decimal(
        QRegularExpression::anchoredPattern("-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][+-]?[0-9]+)?"));
    return decimal.match(text).hasMatch();
}

// The closed vocabulary of a condition: comparisons, the first two for everything and all six for
// quantities, then the fields or states of every kind of comparison but the one of a person.
const QStringList kOrder{"equal", "not_equal", "less", "at_most", "greater", "at_least"};
const QStringList kKinds{"subscription",
                         "gift_bundle",
                         "cheer",
                         "payment_received",
                         "payment_confirmed",
                         "refund",
                         "support_aggregate_change",
                         "chat_command",
                         "manual_adjustment",
                         "schedule",
                         "timer_expiry",
                         "milestone_completion",
                         "modifier_activation",
                         "modifier_expiry",
                         "named_event"};
const QHash<QString, QStringList> kFields{
    {"text",
     {"provider", "source_account", "connection_ref", "actor_display_name", "subscription_tier",
      "subscription_classification", "payment_kind", "command_ref", "schedule_ref", "milestone_ref",
      "modifier_ref", "event_name"}},
    {"count", {"gift_count", "bits"}},
    {"integer",
     {"source_utc_ms", "arrival_utc_ms", "main_remaining_ms", "grace_remaining_ms",
      "score_micro_points", "adjustment_ms"}},
    {"flag",
     {"paused", "chat_broadcaster", "chat_moderator", "chat_vip", "chat_subscriber",
      "chat_unsubscribed"}},
    {"money", {"source_amount", "aggregate_amount", "subscription_valuation"}}};
const QHash<QString, QStringList> kStates{
    {"payment_evidence", {"unconfirmed", "confirmed", "not_applicable"}},
    {"timer_lifecycle", {"ready", "active", "finished"}},
    {"countdown_phase", {"main", "grace"}},
    {"timer_transition",
     {"main_expired", "grace_started", "grace_expired", "confirmation_required", "hard_end_reached",
      "finished"}}};

// The kinds of triggers whose events have one of these fields or states; every event has the
// others. The source is `scopes` in core/src/rule_definition.cpp.
const QHash<QString, QStringList> kOnly{
    {"subscription_tier", {"subscription", "gift_bundle"}},
    {"subscription_valuation", {"subscription", "gift_bundle"}},
    {"subscription_classification", {"subscription"}},
    {"gift_count", {"gift_bundle"}},
    {"bits", {"cheer"}},
    {"payment_kind", {"payment_received", "payment_confirmed"}},
    {"payment_evidence", {"payment_received", "payment_confirmed", "refund"}},
    {"source_amount", {"payment_received", "payment_confirmed", "refund"}},
    {"aggregate_amount", {"support_aggregate_change"}},
    {"command_ref", {"chat_command"}},
    {"chat_broadcaster", {"chat_command"}},
    {"chat_moderator", {"chat_command"}},
    {"chat_vip", {"chat_command"}},
    {"chat_subscriber", {"chat_command"}},
    {"chat_unsubscribed", {"chat_command"}},
    {"adjustment_ms", {"manual_adjustment"}},
    {"schedule_ref", {"schedule"}},
    {"timer_transition", {"timer_expiry"}},
    {"milestone_ref", {"milestone_completion"}},
    {"modifier_ref", {"modifier_activation", "modifier_expiry"}},
    {"event_name", {"named_event"}}};
// The kinds that a new or changed trigger can have, since this server receives them.
const QStringList kReceived{"subscription", "gift_bundle", "cheer", "payment_received"};
// The fields that a new or changed condition can have, the kinds of triggers whose events arrive
// and can differ in them, and the values to choose from, if there are any. A payment only reaches a
// rule when it is confirmed and came without a pause.
struct Offer {
    QString field;
    QStringList kinds, values = {};
};
const QString kName = QStringLiteral("actor_display_name"), kPerson = QStringLiteral("actor"),
              kArrival = QStringLiteral("arrival_utc_ms"), kTip = QStringLiteral("source_amount");
const QStringList kPersonParts{"provider", "source_account", "actor_id"};
const QList<Offer> kOffers{
    {"bits", {"cheer"}},
    {"gift_count", {"gift_bundle"}},
    {"paused", kReceived.first(3), {"true", "false"}},
    {kName, kReceived},
    {kPerson, kReceived.first(3)},
    {"subscription_tier", {"subscription", "gift_bundle"}, {"1000", "2000", "3000"}},
    {"subscription_classification", {"subscription"}, {"new", "resub"}},
    {kArrival, kReceived},
    {kTip, {"payment_received"}}};
// The two inputs of a field that has them.
const QHash<QString, QStringList> kInputs{{kPerson, kPersonParts.sliced(1)},
                                          {kArrival, {"date", "clock"}},
                                          {kTip, {"amount", "currency"}}};
// Those of its parts that the server has too.
QStringList membersOf(const QString &field) {
    return field == kPerson ? kPersonParts : field == kTip ? kInputs[kTip] : QStringList();
}
QStringList valuesOf(const QString &field) {
    const auto offer = std::ranges::find(kOffers, field, &Offer::field);
    return offer == kOffers.end() ? QStringList() : offer->values;
}
bool isCount(const QString &field) { return kFields["count"].contains(field); }
bool isRight(const QString &count) { return QString::number(count.toULongLong()) == count; }
QStringList ordersOf(const QString &field) {
    const bool quantity = isCount(field) || field == kArrival || field == kTip;
    return field.isEmpty() ? QStringList() : kOrder.first(quantity ? 6 : 2);
}

// Why `value` is none of `words`, or nothing. A word that belongs elsewhere is a wrong form, any
// other one is newer than this program.
QString check(const QJsonValue &value, const QStringList &words) {
    const auto word = value.toString();
    if (words.contains(word))
        return {};
    const auto has = [&word](const QStringList &list) { return list.contains(word); };
    const bool known = has(kOrder) || has(kKinds) ||
                       has({"all", "any", "not", "actor", "actor_id"}) || kFields.contains(word) ||
                       kStates.contains(word) || std::ranges::any_of(kFields, has) ||
                       std::ranges::any_of(kStates, has);
    return value.isString() && !known ? kUnknown : kMalformed;
}

// The catalog's name of a word of the vocabulary. Some are in use elsewhere.
QString nameOf(const QString &word) {
    static const QHash<QString, QString> shared{{"subscription", "scene.support.kind.subscription"},
                                                {"connection_ref", "provider.connection"},
                                                {"schedule_ref", "rules.schedule"},
                                                {"bits", "guided.bits"},
                                                {"score_micro_points", "milestone.score"},
                                                {"paused", "timer.status.paused"},
                                                {"actor", "rules.person"},
                                                {"date", "time.day"},
                                                {"clock", "page.time"},
                                                {"amount", "rules.tip_amount"},
                                                {"currency", "rules.currency"},
                                                {"new", "rules.new_subscription"},
                                                {"1000", "rules.tier_1"},
                                                {"2000", "rules.tier_2"},
                                                {"3000", "rules.tier_3"},
                                                {"true", "provider.yes"},
                                                {"false", "provider.no"},
                                                {"ready", "scene.timer.lifecycle.ready"},
                                                {"active", "scene.timer.lifecycle.active"},
                                                {"finished", "scene.timer.lifecycle.finished"},
                                                {"main", "scene.timer.phase.main"},
                                                {"grace", "scene.timer.phase.grace"}};
    return shared.value(word, "rules." + word);
}

struct Node {
    Line line;
    QList<int> children; // indices into the same list, none for a comparison
};

bool isReference(const QJsonValue &value);

// Each reads one object into `out` and says why it cannot, or nothing.
QString read(const QJsonObject &action, Change &out) {
    if (action.size() != 3 || !areStrings(action, {"action_ref", "version_ref"}))
        return kMalformed;
    if (!action.contains("delta"))
        return kUnknown;
    const auto delta = action["delta"].toObject();
    if (!hasExactMembers(delta, {"unit", "target_ref", "fixed"}) ||
        !areStrings(delta, delta.keys()) || !isReference(delta["target_ref"]) ||
        !isDecimal(delta["fixed"].toString()))
        return kMalformed;
    out = {action["action_ref"].toString(), action["version_ref"].toString(),
           delta["unit"].toString(), delta["target_ref"].toString(), delta["fixed"].toString()};
    return out.unit == u"milliseconds" || out.unit == u"micro_points" ? QString() : kUnknown;
}

// A comparison of the kind `tag`.
QString read(const QString &tag, const QJsonObject &from, Line &out) {
    const auto word = [](const QString &name) { return Part{Part::Word, nameOf(name)}; };
    const bool person = tag == u"actor", state = kStates.contains(tag), money = tag == u"money";
    if (!person && !state && !kFields.contains(tag))
        return check(tag, {});
    const bool quantity = money || tag == u"count" || tag == u"integer";
    if (!hasExactMembers(from, person  ? QStringList{"provider", "source_account", "actor_id", "op"}
                               : state ? QStringList{"value", "op"}
                               : money ? QStringList{"field", "op", "amount", "currency"}
                                       : QStringList{"field", "op", "value"}))
        return kMalformed;
    if (const auto why = check(from["op"], quantity ? kOrder : kOrder.first(2)); !why.isEmpty())
        return why;
    const auto op = from["op"].toString();
    if (person) {
        out.person = true;
        out.fact = tag;
        out.parts = {word("actor_" + op)};
        for (const auto &name : kPersonParts) {
            if (from[name].toString().isEmpty())
                return kMalformed;
            out.parts << word(name) << Part{Part::Text, from[name].toString()};
        }
        return {};
    }
    const auto what = from[state ? "value" : "field"];
    if (const auto why = check(what, state ? kStates[tag] : kFields[tag]); !why.isEmpty())
        return why;
    const auto name = what.toString();
    out.fact = state ? tag : name;
    if (state) {
        out.parts = {word(tag), word(op), word(name)};
        return {};
    }
    const auto value = from[money ? "amount" : "value"];
    const auto text = value.toString();
    out.parts = {word(name), word(op)};
    if (tag == u"flag") {
        out.parts << Part{Part::Word, value.toBool() ? "provider.yes" : "provider.no"};
        return value.isBool() ? QString() : kMalformed;
    }
    if (tag == u"text") {
        out.parts << Part{Part::Text, text};
        return value.isString() ? QString() : kMalformed;
    }
    if (money) {
        const auto currency = from["currency"].toString();
        out.parts << Part{Part::Money, text} << Part{Part::Plain, currency};
        return isDecimal(text) && !currency.isEmpty() ? QString() : kMalformed;
    }
    if (tag == u"count") {
        out.parts << Part{Part::Plain, text};
        return isRight(text) ? QString() : kMalformed;
    }
    const auto whole = number(text);
    if (!whole)
        return kMalformed;
    if (!name.endsWith(u"utc_ms")) {
        out.parts << Part{name == u"score_micro_points" ? Part::Points : Part::Time, text};
    } else if (*whole >= 0 && *whole <= 253402300799999) { // the years 1970 to 9999
        out.parts << Part{Part::Plain, QDateTime::fromMSecsSinceEpoch(*whole, QTimeZone::UTC)
                                           .toString(u"yyyy-MM-dd HH:mm:ss.zzz 'UTC'")};
    } else {
        out.parts[0].value += "_number";
        out.parts << Part{Part::Plain, text};
    }
    return {};
}

// One node of a list of `size`.
QString read(const QJsonObject &node, qsizetype size, Node &out) {
    if (node.size() != 1)
        return kMalformed;
    const auto tag = node.constBegin().key();
    const auto value = node.constBegin().value();
    if (tag != u"all" && tag != u"any" && tag != u"not")
        return read(tag, value.toObject(), out.line);
    const auto children = tag == u"not" ? QJsonArray{value} : value.toArray();
    if (children.isEmpty() || children.size() > 4095)
        return kMalformed;
    out.line.parts = {Part{Part::Word, nameOf(tag)}};
    out.line.group = tag;
    for (const auto &child : children) {
        const auto at = number(child.toString());
        if (!at || *at < 1 || *at >= size)
            return kMalformed;
        out.children << int(*at);
    }
    return {};
}

// Adds the lines of the tree below `node`, which `path` leads to. False for a node that comes a
// second time and below 16 levels.
bool walk(QList<Node> &nodes, QSet<int> &seen, int node, const QString &path, int level,
          QList<Line> &out) {
    if (level > 16 || seen.contains(node))
        return false;
    seen << node;
    out << nodes[node].line;
    out.last().path = path;
    out.last().node = node;
    int place = 0;
    return std::ranges::all_of(nodes[node].children, [&](int child) {
        return walk(nodes, seen, child, path + '.' + QString::number(++place), level + 1, out);
    });
}

QString read(const QJsonArray &condition, QList<Line> &out) {
    if (condition.size() > 4096)
        return kMalformed;
    QList<Node> nodes;
    for (const auto &node : condition)
        if (const auto why = read(node.toObject(), condition.size(), nodes.emplace_back());
            !why.isEmpty())
            return why;
    QSet<int> seen;
    // The walk reaches every node, so that the page shows all that a change sends back.
    const bool whole =
        nodes.isEmpty() || (walk(nodes, seen, 0, nodes[0].children.isEmpty() ? "" : "1", 1, out) &&
                            seen.size() == nodes.size());
    return whole ? QString() : kMalformed;
}

QString read(const QJsonObject &trigger, Trigger &out) {
    if (!hasExactMembers(trigger, {"kind", "condition"}) || !trigger["condition"].isArray())
        return kMalformed;
    if (const auto why = check(trigger["kind"], kKinds); !why.isEmpty())
        return why;
    out.kind = trigger["kind"].toString();
    out.nameId = nameOf(out.kind);
    return read(trigger["condition"].toArray(), out.condition);
}

QString read(const QJsonObject &rule, Rule &out) {
    if (!hasExactMembers(rule, {"rule_ref", "version_ref", "name", "description", "enabled",
                                "priority", "exclusive_group_ref", "excluded_rule_refs",
                                "common_condition", "triggers", "actions"}) ||
        !areStrings(rule, {"rule_ref", "version_ref", "name", "description", "priority"}) ||
        !rule["enabled"].isBool() || !number(rule["priority"].toString()) ||
        !rule["excluded_rule_refs"].isArray() || !rule["common_condition"].isArray() ||
        !rule["triggers"].isArray() || !rule["actions"].isArray())
        return kMalformed;
    const auto triggers = rule["triggers"].toArray();
    if (triggers.isEmpty() || triggers.size() > 4096)
        return kMalformed;
    out.ref = rule["rule_ref"].toString();
    out.version = rule["version_ref"].toString();
    out.name = rule["name"].toString();
    out.description = rule["description"].toString();
    out.priority = rule["priority"].toString();
    out.enabled = rule["enabled"].toBool();
    out.wire = rule;
    if (const auto why = read(rule["common_condition"].toArray(), out.common); !why.isEmpty())
        return why;
    for (const auto &trigger : triggers)
        if (const auto why = read(trigger.toObject(), out.triggers.emplace_back()); !why.isEmpty())
            return why;
    for (const auto &action : rule["actions"].toArray())
        if (const auto why = read(action.toObject(), out.changes.emplace_back()); !why.isEmpty())
            return why;
    return {};
}

// The condition for all events (-1) or that of a trigger, as lines and as sent.
const QList<Line> &linesOf(const Rule &rule, int tree) {
    return tree < 0 ? rule.common : rule.triggers[tree].condition;
}
QJsonArray nodesOf(const Rule &rule, int tree) {
    return (tree < 0 ? rule.wire["common_condition"] : rule.wire["triggers"][tree]["condition"])
        .toArray();
}
QString pathOf(const Line &line) { return line.path.isEmpty() ? QString("1") : line.path; }

// The fields offered there, in which one of the events that arrive can differ. For all events these
// are only fields that every kind of trigger has, since the server takes no other one there,
// whatever triggers the rule has.
QStringList fieldsOf(const Rule &rule, int tree) {
    QStringList fields;
    const auto triggers = tree < 0 ? rule.triggers : rule.triggers.mid(tree, 1);
    for (const auto &[field, kinds, values] : kOffers)
        for (const auto &trigger : triggers)
            if (kinds.contains(trigger.kind) && !(tree < 0 && kOnly.contains(field)) &&
                !fields.contains(field))
                fields << field;
    return fields;
}

// Numbers the groups from 1 by the first rule of each.
void numberGroups(QList<Rule> &rules) {
    QStringList groups;
    for (auto &rule : rules) {
        const auto group = rule.wire["exclusive_group_ref"];
        if (group.isString() && !groups.contains(group.toString()))
            groups << group.toString();
        rule.group = group.isString() ? int(groups.indexOf(group.toString())) + 1 : 0;
    }
}

QString read(const QJsonObject &body, Rules &out) {
    if (!areStrings(body, {"configuration_ref"}) ||
        !number(body["maximum_chain_depth"].toString()) ||
        !number(body["maximum_generated_events"].toString()) || !body["definitions"].isArray())
        return kMalformed;
    out.configuration = body["configuration_ref"].toString();
    const auto definitions = body["definitions"].toArray();
    QHash<QString, int> places;
    for (const auto &definition : definitions) {
        const auto rule = definition.toObject();
        auto &next = out.definitions.emplace_back();
        if (const auto why = read(rule, next); !why.isEmpty())
            return why;
        if (places.contains(next.ref))
            return kMalformed;
        places[next.ref] = int(out.definitions.size()) - 1;
        const auto group = rule["exclusive_group_ref"];
        if (!group.isString() && !group.isNull())
            return kMalformed;
    }
    numberGroups(out.definitions);
    // An exclusion can name a later rule.
    for (qsizetype i = 0; i < definitions.size(); ++i)
        for (const auto &excluded : definitions[i]["excluded_rule_refs"].toArray()) {
            if (!excluded.isString() || !places.contains(excluded.toString()))
                return kMalformed;
            out.definitions[i].excludes << places[excluded.toString()];
        }
    return {};
}

} // namespace

QString refusal(const HttpReply &reply) {
    const int status = reply.status;
    const auto says = [&](const char *code) { return guided::failure(reply, status, code); };
    if (status == 403)
        return "time.denied";
    if (status == 503 && says("unavailable"))
        return "time.unavailable";
    if (status == 400 && (says("invalid_encoding") || says("invalid_json")))
        return "time.encoding";
    if (status == 400 && says("invalid_primitive"))
        return "time.invalid";
    if (QList{404, 405, 406, 415}.contains(status) && says("invalid_primitive"))
        return "time.unsupported";
    return QList{413, 431}.contains(status) && says("resource_limit") ? "time.large" : kMalformed;
}

namespace {
// A change with its sign.
QString signedAmount(bool time, qint64 whole, const QLocale &locale) {
    return time ? guided::duration(whole, locale, true)
                : (whole > 0 ? "+" : "") + milestone_json::signedPoints(whole, locale);
}

const QString kChanged = QStringLiteral("rules.changed");

// OpaqueBytes: even lowercase hex.
bool isReference(const QJsonValue &value) {
    static const QRegularExpression hex(QRegularExpression::anchoredPattern("(?:[0-9a-f]{2})+"));
    const auto text = value.toString();
    return text.size() <= 8192 && hex.match(text).hasMatch();
}

// The rules a trial was sent for. Without them, when the answer belongs to other settings, only its
// form counts.
struct Known {
    const Rules *rules;
    QHash<QString, int> places;
    bool holds(const QJsonValue &ref) const { return !rules || places.contains(ref.toString()); }
};

// Each reads one object of the answer to a trial into `out`, or says that it is malformed.
bool read(const QJsonObject &figures, guided::Trial &out) {
    const auto matched = number(figures["matched_rules"].toString()),
               change = number(figures["main_delta_ms"].toString()),
               after = number(figures["main_after_ms"].toString()),
               score = number(figures["score_delta_micro_points"].toString());
    if (!hasExactMembers(figures, {"matched_rules", "main_delta_ms", "main_after_ms",
                                   "score_delta_micro_points", "limited"}) ||
        !matched || *matched < 0 || *matched > 4096 || !change || !after || !score ||
        !figures["limited"].isBool())
        return false;
    out.matched = figures["matched_rules"].toString();
    out.change = *change;
    out.after = *after;
    out.score = *score;
    out.limited = figures["limited"].toBool();
    return true;
}

// What rule `place` does. The changes are only taken from a rule that takes effect, thus `counted`.
bool read(const QJsonObject &from, const Known &known, qsizetype place, bool counted,
          Decision &out) {
    static const QHash<QString, QString> names{{"selected", "rules.selected"},
                                               {"disabled", "rules.off"},
                                               {"condition_no_match", "rules.condition_no_match"},
                                               {"condition_unknown", "rules.condition_unknown"},
                                               {"excluded", "rules.excluded"},
                                               {"exclusive_group", "rules.exclusive_group"}};
    const auto decision = from["decision"].toString();
    const auto ref = from["rule_ref"], blocker = from["blocked_by"];
    const auto actions = from["actions"].toArray();
    const auto *rule = known.rules ? &known.rules->definitions[place] : nullptr;
    const bool blocked = decision == u"excluded" || decision == u"exclusive_group";
    counted = counted && decision == u"selected";
    if (!hasExactMembers(from, {"rule_ref", "decision", "blocked_by", "actions"}) ||
        !names.contains(decision) || !isReference(ref) || (rule && ref != rule->ref) ||
        !(blocked ? isReference(blocker) : blocker.isNull()) ||
        (rule && rule->enabled == (decision == u"disabled")) ||
        (decision != u"selected" && !actions.isEmpty()) || (blocked && !known.holds(blocker)) ||
        !from["actions"].isArray() || (rule && counted && actions.size() != rule->changes.size()))
        return false;
    out.nameId = names[decision];
    if (blocked)
        out.blocker = known.places.value(blocker.toString(), -1);
    for (qsizetype i = 0; i < actions.size(); ++i) {
        const auto action = actions[i].toObject();
        const auto action_ref = action["action_ref"], unit = action["unit"];
        const auto requested = number(action["requested"].toString()),
                   applied = number(action["applied"].toString());
        if (!hasExactMembers(action, {"action_ref", "unit", "requested", "applied", "limited"}) ||
            !isReference(action_ref) || (unit != "milliseconds" && unit != "micro_points") ||
            !requested || !applied || !action["limited"].isBool() ||
            (rule && counted &&
             (action_ref != rule->changes[i].ref || unit != rule->changes[i].unit)))
            return false;
        if (counted)
            out.effects << Effect{unit == "milliseconds", action["limited"].toBool(), *requested,
                                  *applied};
    }
    return true;
}

QString read(const QJsonObject &body, const Rules &rules, const QString &bits, Trial &out) {
    static const QStringList reasons{"limit_reached", "missing_fact", "unsupported_rule"};
    static const QJsonArray elsewhere{"other_events", "live_state", "permissions", "milestones",
                                      "providers"};
    const auto reason = body["reason"], totals = body["totals"], decisions = body["rules"];
    const auto ties = body["priority_ties"];
    const bool counted = reason.isNull();
    if (!body["simulated"].toBool() || body["bits"] != bits ||
        !isReference(body["configuration_ref"]) || body["not_covered"] != elsewhere ||
        !(decisions.isArray() || (decisions.isNull() && !counted)) || !ties.isArray() ||
        ties.toArray().size() > 2048 ||
        (counted ? !read(totals.toObject(), out.totals.emplace())
                 : !totals.isNull() || !reasons.contains(reason.toString())))
        return kMalformed;
    if (counted)
        out.totals->bits = bits;
    else
        out.reason = "guided." + reason.toString();

    Known known{body["configuration_ref"] == rules.configuration ? &rules : nullptr, {}};
    for (int i = 0; known.rules && i < rules.definitions.size(); ++i)
        known.places[rules.definitions[i].ref] = i;
    if (decisions.isArray()) {
        const auto list = decisions.toArray();
        if (known.rules && list.size() != rules.definitions.size())
            return kMalformed;
        auto &all = out.decisions.emplace();
        for (qsizetype i = 0; i < list.size(); ++i) {
            const auto one = list[i].toObject();
            if (!read(one, known, i, counted, all.emplace_back()) ||
                (!counted && !one["actions"].toArray().isEmpty()))
                return kMalformed;
        }
        for (int i = 0; known.rules && i < all.size(); ++i) {
            if (all[i].blocker < 0)
                continue;
            const auto &rule = rules.definitions[i], &by = rules.definitions[all[i].blocker];
            // A rule that blocks in both ways excludes.
            if (all[all[i].blocker].nameId != u"rules.selected" ||
                by.excludes.contains(i) != (all[i].nameId == u"rules.excluded") ||
                (all[i].nameId != u"rules.excluded" && (!rule.group || rule.group != by.group)))
                return kMalformed;
        }
    }
    for (const auto &tie : ties.toArray()) {
        if (tie.toArray().size() < 2 || tie.toArray().size() > 4096 || !decisions.isArray())
            return kMalformed;
        auto &members = out.ties.emplace_back();
        for (const auto &member : tie.toArray()) {
            if (!isReference(member) || !known.holds(member))
                return kMalformed;
            members << known.places.value(member.toString(), -1);
            if (known.rules && !known.rules->definitions[members.last()].enabled)
                return kMalformed;
        }
        for (int i = 1; known.rules && i < members.size(); ++i) {
            const auto &one = rules.definitions[members[i - 1]],
                       &next = rules.definitions[members[i]];
            if (members[i] <= members[i - 1] || !next.group || next.group != one.group ||
                next.priority != one.priority)
                return kMalformed;
        }
    }
    return known.rules ? QString() : kChanged;
}
const QStringList kTrial{"simulated", "bits",  "configuration_ref", "reason",
                         "totals",    "rules", "priority_ties",     "not_covered"};

// Whether `rule` has the part that `path` names, as ".actions[0].delta". The versions are not sent.
bool holds(const QJsonObject &rule, const QString &path) {
    static const QRegularExpression step(R"(\.([a-z_]+)(?:\[([0-9]+)\])?)");
    QJsonValue part = rule;
    for (const auto &at : step.globalMatch(path)) {
        part = part[at.captured(1)];
        if (at.hasCaptured(2))
            part = part[at.captured(2).toInt()];
    }
    return !part.isUndefined() && !path.endsWith(u"version_ref");
}

// Whether the exclusion `edge` of the rule at out.rule is wrong in the `changed` rules as `detail`
// says. The saved ones were right, so that only what the change did explains it: a rule that is
// gone, a new order, a new exclusion or another priority of one of both.
bool isBroken(const QString &detail, const Rules &rules, const Rules &changed, const Edit &edit,
              int edge, Refusal &out) {
    if (out.rule < 0 || out.rule >= changed.definitions.size())
        return false;
    const auto &from = changed.definitions[out.rule];
    const int target = from.excludes.value(edge, out.rule);
    const bool gone = edit.kind == Edit::Remove && target == -1 && detail == u"no such rule";
    bool higher =
        target >= 0 && detail == QString("rules.definitions[%1] does not rank lower").arg(target);
    if (higher) {
        const auto &to = changed.definitions[target];
        const auto source = number(from.priority), other = number(to.priority);
        // The first of two rules with the same priority ranks higher.
        higher = source == other && target < out.rule;
        if (edit.kind == Edit::Replace) {
            const auto &saved = rules.definitions[out.rule];
            higher = (higher || other > source) &&
                     (!saved.excludes.contains(target) || saved.priority != from.priority ||
                      rules.definitions[target].priority != to.priority);
        }
    }
    if (!gone && !higher)
        return false;
    out.nameId = gone ? "rules.excluded_removed" : "rules.excluded_rank";
    out.target = gone ? edit.index : target;
    out.targetName = (gone ? rules : changed).definitions[out.target].name;
    return true;
}

// What `path` names of the conditions of `rule`. A link names the condition that it leads to.
void cite(const Rule &rule, const QString &path, Refusal &out) {
    static const QRegularExpression entry(
        R"(^\.(?:common_)?condition\[([0-9]+)\](?:\.(all|any|not)(?:\[([0-9]+)\])?)?)");
    out.common = path.startsWith(u".common_condition");
    const auto at = entry.match(path);
    if (!at.hasMatch())
        return;
    const int tree = out.common ? -1 : out.trigger - 1, node = at.captured(1).toInt();
    auto link = nodesOf(rule, tree)[node].toObject().value(at.captured(2));
    if (at.hasCaptured(3))
        link = link[at.captured(3).toInt()];
    const int to = link.isString() ? link.toString().toInt() : node;
    const auto &lines = linesOf(rule, tree);
    const auto line = std::ranges::find(lines, to, &Line::node);
    if (line != lines.end())
        out.path = pathOf(*line);
    const auto last = path.section('.', -1);
    const bool arrival = last == u"value" && line != lines.end() && line->fact == kArrival;
    const bool part = kPersonParts.contains(last) || kInputs[kTip].contains(last);
    out.entryId = last == u"field"   ? QString("rules.field")
                  : last == u"op"    ? QString("rules.comparison")
                  : arrival          ? nameOf(kArrival)
                  : last == u"value" ? QString("rules.value")
                  : part             ? nameOf(last)
                                     : QString();
}

// Why the server would not save this change of `rules` (§6.3). The place is in the changed rule or
// the whole list, and a right that is missing is one for a rule that the change defines. A removal,
// a move or a replacement can break an exclusion, and that of any rule.
QString read(const QJsonObject &body, const Rules &rules, const Edit &edit, Refusal &out) {
    static const QStringList codes{"invalid_syntax", "unknown_key",       "missing_key",
                                   "invalid_value",  "unsupported_value", "resource_limit",
                                   "author_use",     "author_grant"};
    static const QRegularExpression places(QRegularExpression::anchoredPattern(
        R"(index|to|definition|rules(?:\.definitions(?:\[([0-9]{1,4})\])"
        R"((?:\.actions\[([0-9]{1,4})\]|\.triggers\[([0-9]{1,4})\])?)"
        R"(((?:\.[a-z_]+(?:\[[0-9]{1,4}\])?)*))?)?)"));
    static const QRegularExpression exclusion(
        QRegularExpression::anchoredPattern(R"(\.excluded_rule_refs\[([0-9]+)\])"));
    const auto code = body["code"].toString(), place = body["place"].toString();
    const auto parts = places.match(place);
    const bool moves = edit.kind == Edit::Move, defines = !moves && edit.kind != Edit::Remove;
    if (!codes.contains(code) || !parts.hasMatch() || (place == u"to" && !moves) ||
        (place == u"definition" && !defines))
        return kMalformed;
    const auto changed = proposed(rules, edit);
    const int changedAt = defines ? edit.index : edit.to; // -1 for a rule that is gone
    out.nameId = "rules." + code;
    if (parts.hasCaptured(1))
        out.rule = parts.captured(1).toInt();
    else if (!place.startsWith(u"rules"))
        out.rule = changedAt;
    const auto path = place.section(']', 1);
    const bool ranks = !defines || (edit.kind == Edit::Replace && body["detail"].isString());
    if (const auto edge = exclusion.match(path); ranks && edge.hasMatch())
        return code == u"invalid_value" && isBroken(body["detail"].toString(), rules, changed, edit,
                                                    edge.captured(1).toInt(), out)
                   ? QString()
                   : kMalformed;
    const auto wire = changedAt < 0 ? QJsonObject() : changed.definitions[changedAt].wire;
    // An older server asks for the target of an action, which the request leaves out if it is a new
    // one or got another unit.
    static const QRegularExpression aim(
        QRegularExpression::anchoredPattern(R"(\.actions\[[0-9]+\]\.delta\.target_ref)"));
    const bool target = code == u"missing_key" && aim.match(path).hasMatch();
    if (!body["detail"].isNull() || (out.rule != -1 && out.rule != changedAt) ||
        !holds(wire, target ? path.chopped(11) : path) || (target && holds(wire, path)))
        return kMalformed;
    if (parts.hasCaptured(2))
        out.action = parts.captured(2).toInt() + 1;
    if (parts.hasCaptured(3))
        out.trigger = parts.captured(3).toInt() + 1;
    if (out.rule >= 0)
        cite(changed.definitions[out.rule], parts.captured(4), out);
    const bool right = defines && out.action && parts.captured(4) == u".delta";
    return right || !code.startsWith(u"author") ? QString() : kMalformed;
}

// What is said otherwise of a trial than of the read.
QString ofTrial(const QString &why) {
    static const QHash<QString, QString> own{{"time.denied", "guided.trial_denied"},
                                             {"time.unavailable", "guided.trial_unavailable"},
                                             {kMalformed, "guided.trial_invalid"}};
    return own.value(why, why);
}
// The answers are all ASCII.
bool isPlain(const HttpReply &reply) {
    return reply.body.size() <= 65536 && !reply.body.contains("\xEF\xBB\xBF");
}
} // namespace

Reading decode(const HttpReply &reply) {
    if (reply.status != 200)
        return {{}, refusal(reply)};
    const auto body = http_json::successObject(reply, {"configuration_ref", "maximum_chain_depth",
                                                       "maximum_generated_events", "definitions"});
    Rules rules;
    const auto why = reply.body.size() > 65536 ? kMalformed : read(body, rules);
    return why.isEmpty() ? Reading{rules, {}} : Reading{{}, why};
}

QVariantMap display(const Change &change, const QLocale &locale) {
    const bool time = change.unit == u"milliseconds";
    QString amount = change.fixed, unit = time ? "rules.ms" : "rules.millionths";
    // The server may spell zero with a sign.
    if (const auto whole = number(change.fixed == u"-0" ? "0" : change.fixed)) {
        amount = signedAmount(time, *whole, locale);
        unit.clear();
    }
    return {{"nameId", time ? "page.time" : "rules.points"}, {"amount", amount}, {"unitId", unit}};
}

QString amountText(const Change &change, const QLocale &locale) {
    const auto shown = display(change, locale);
    const auto unit = shown["unitId"].toByteArray();
    return shown["amount"].toString() + (unit.isEmpty() ? "" : ' ' + qtTrId(unit.constData()));
}

Rule withChanges(Rule rule, const QList<Change> &changes) {
    QJsonArray actions;
    for (const auto &change : changes) {
        QJsonObject delta{{"unit", change.unit}, {"fixed", change.fixed}};
        if (!change.target.isEmpty())
            delta["target_ref"] = change.target;
        actions << QJsonObject{{"action_ref", change.ref}, {"delta", delta}};
    }
    rule.wire["actions"] = actions;
    rule.changes = changes;
    return rule;
}

Amount typedAmount(bool time, const QString &text) {
    static const QRegularExpression clock(QRegularExpression::anchoredPattern(
        "([+-]?)([0-9]+):([0-5][0-9]):([0-5][0-9])(?:[.,]([0-9]{3}))?")),
        decimal(QRegularExpression::anchoredPattern("([+-]?)([0-9]+)(?:[.,]([0-9]+))?"));
    const auto parts = (time ? clock : decimal).match(text);
    if (!parts.hasMatch())
        return {{}, time ? "rules.bad_time_amount" : "rules.bad_points_amount"};
    const auto part = [&parts](int index) { return parts.captured(index).toULongLong(); };
    const bool minus = parts.captured(1) == u"-";
    const quint64 unit = time ? 3600000 : 1000000;
    const quint64 rest = time ? (part(3) * 60 + part(4)) * 1000 + part(5)
                              : parts.captured(3).leftJustified(6, u'0').toULongLong();
    // The most that fits 64 bits with this sign. All of it is counted without one.
    const auto most = quint64(std::numeric_limits<qint64>::max()) + minus;
    bool fits = false;
    const auto whole = parts.captured(2).toULongLong(&fits);
    if (!fits || whole > (most - rest) / unit || (!time && parts.captured(3).size() > 6))
        return {{}, "rules.amount_limit"};
    const auto all = whole * unit + rest;
    if (!time && minus && all)
        return {{}, "rules.negative_points"};
    return {(minus ? "-" : "") + QString::number(all), {}};
}

QVariantList display(const QList<Line> &condition, const QLocale &locale,
                     const std::optional<QLocale> &format) {
    QVariantList shown;
    for (const auto &line : condition) {
        QVariantList parts;
        for (const auto &[kind, value] : line.parts) {
            auto said = value;
            if (kind == Part::Time || kind == Part::Points)
                said =
                    signedAmount(kind == Part::Time, value.toLongLong(), format.value_or(locale));
            else if (kind == Part::Money && format)
                said.replace('.', format->decimalPoint());
            parts << QVariantMap{{kind == Part::Word   ? "id"
                                  : kind == Part::Text ? "text"
                                                       : "value",
                                  said}};
        }
        shown << QVariantMap{{"path", line.path}, {"person", line.person}, {"parts", parts}};
    }
    return shown;
}

Attempt tryOut(const HttpReply &reply, const Rules &rules, const QString &bits) {
    Trial trial;
    const auto why = reply.status != 200 ? refusal(reply)
                     : !isPlain(reply)
                         ? kMalformed
                         : read(http_json::successObject(reply, kTrial), rules, bits, trial);
    return why.isEmpty() ? Attempt{trial, {}}
                         : Attempt{{}, why == u"time.invalid" ? "guided.refused" : ofTrial(why)};
}

bool isPriority(const QString &text) { return number(text).has_value(); }

Rule withTriggers(Rule rule, const QJsonArray &triggers) {
    rule.wire["triggers"] = triggers;
    rule.triggers.clear();
    for (const auto &trigger : triggers)
        read(trigger.toObject(), rule.triggers.emplace_back());
    return rule;
}

QList<Choice> choices(const Trigger &trigger) {
    QList<Choice> all;
    if (!trigger.kind.isEmpty() && !kReceived.contains(trigger.kind))
        return all;
    for (const auto &kind : kReceived) {
        if (kind == trigger.kind)
            continue;
        all << Choice{kind, nameOf(kind), {}};
        for (const auto &line : trigger.condition)
            if (const auto kinds = kOnly.value(line.fact);
                !kinds.isEmpty() && !kinds.contains(kind)) {
                all.last().fieldId = nameOf(line.fact);
                break;
            }
    }
    return all;
}

std::optional<Condition> conditionAt(const Rule &rule, int tree, int node, bool add,
                                     const QTimeZone &zone) {
    const auto fields =
        tree < -1 || tree >= rule.triggers.size() ? QStringList() : fieldsOf(rule, tree);
    if (fields.isEmpty())
        return {};
    const auto nodes = nodesOf(rule, tree);
    if (nodes.isEmpty() && node == -1 && add)
        return Condition{.tree = tree, .node = node, .add = add, .path = "1", .zone = zone};
    const auto &lines = linesOf(rule, tree);
    const auto line = std::ranges::find(lines, node, &Line::node);
    if (line == lines.end() || (!add && !fields.contains(line->fact)))
        return {};
    const QJsonValue one = nodes[node].toObject().constBegin().value();
    const auto path = pathOf(*line), op = one["op"].toString();
    if (!add) {
        const auto value = one["value"];
        Condition was{tree, node, add, path, line->fact, op, value.toVariant().toString()};
        was.empty = value == QString("");
        was.zone = zone;
        for (const auto &name : membersOf(was.field))
            was.parts[name] = one[name].toString();
        // The inputs take the years from 1970 to 9999. Any other moment stays a number.
        const auto utc = was.field == kArrival ? was.value.toLongLong() : -1;
        if (const auto at = utc < 0 ? std::nullopt : localTime(utc, zone);
            at && at->date.year() >= 1970 && at->date.year() <= 9999)
            was.parts = {{"date", at->date.toString(Qt::ISODate)}, {"clock", at->clock}};
        return was;
    }
    // One alone and the new one become the two of a group. The one below a "not" is no list.
    const auto size = nodes.size() == 1 ? 1 : one.toArray().size();
    if (!size || nodes.size() == 4096)
        return {};
    return Condition{.tree = tree,
                     .node = node,
                     .add = add,
                     .path = path + '.' + QString::number(size + 1),
                     .zone = zone};
}

// A node of a condition with all below it. The links follow from their order.
struct Branch {
    int node; // its index as sent
    QJsonObject wire;
    QString group; // "all", "any" or "not", or none for a comparison
    QList<Branch> below;
};
// None of these is an index: what stands above the root, a new group, and what has moved away.
constexpr int kTop = -3, kNew = -1, kMoved = -2;

static Branch branchAt(const QJsonArray &nodes, int node) {
    const auto wire = nodes[node].toObject();
    const auto group = wire.constBegin().key();
    const auto links = wire.constBegin().value();
    if (links.isObject())
        return {node, wire, {}, {}};
    QList<Branch> below;
    for (const auto &link : links.isArray() ? links.toArray() : QJsonArray{links})
        below << branchAt(nodes, link.toString().toInt());
    return {node, wire, group, below};
}
static Branch treeOf(const QJsonArray &nodes) { return {kTop, {}, {}, {branchAt(nodes, 0)}}; }

// Adds it to `nodes`, each group before what is below it.
static void write(const Branch &branch, QJsonArray &nodes) {
    const auto at = nodes.size();
    nodes << branch.wire;
    QJsonArray links;
    for (const auto &one : branch.below) {
        links << QString::number(nodes.size());
        write(one, nodes);
    }
    if (!links.isEmpty())
        nodes[at] =
            QJsonObject{{branch.group, branch.group == u"not" ? links.first() : QJsonValue(links)}};
}
static QJsonArray written(const Branch &branch) {
    QJsonArray nodes;
    write(branch, nodes);
    return nodes;
}

static int levelsOf(const Branch &branch) {
    int most = 0;
    for (const auto &one : branch.below)
        most = std::max(most, levelsOf(one));
    return most + 1;
}
// The place of `node` below `branch`, which `path` leads to, or nothing.
static QString pathTo(const Branch &branch, int node, const QString &path = {}) {
    QString found;
    for (int i = 0; i < branch.below.size() && found.isEmpty(); ++i) {
        const auto here = path + QString::number(i + 1);
        found = branch.below[i].node == node ? here : pathTo(branch.below[i], node, here + '.');
    }
    return found;
}
// What `node` stands right below, if it is below `branch`.
static Branch *above(Branch &branch, int node) {
    if (std::ranges::find(branch.below, node, &Branch::node) != branch.below.end())
        return &branch;
    Branch *found = nullptr;
    for (auto &one : branch.below)
        if (!found)
            found = above(one, node);
    return found;
}

// Does what `word` says with `node`, see Arrangement. The first and the last node that are at the
// new place then, or nothing if it cannot be done or changes nothing.
static std::optional<std::pair<int, int>> arrange(Branch &top, int node, const QString &word) {
    auto &row = above(top, node)->below;
    const auto parent = above(top, node)->group;
    const auto at = std::ranges::find(row, node, &Branch::node) - row.begin();
    const auto one = row[at];
    const auto what = word.section('_', 0, 0), kind = word.section('_', 1);
    if (what == u"wrap") {
        row[at] = {kNew, {}, kind, {one}};
    } else if (what == u"use") {
        if (one.group != (kind == u"all" ? u"any" : u"all"))
            return {};
        row[at].group = kind;
    } else if (what == u"ungroup" || what == u"remove") {
        if (one.below.isEmpty() || (one.group == u"not") != (what == u"remove") ||
            (one.below.size() > 1 && one.group != parent))
            return {};
        row = row.first(at) + one.below + row.sliced(at + 1);
        return {{one.below.first().node, one.below.last().node}};
    } else if (what == u"move") {
        const auto to = kind == u"up" ? at - 1 : at + 1;
        if (to < 0 || to >= row.size() || written(row[to]) == written(one))
            return {};
        row.swapItemsAt(at, to);
    } else {
        const int target = word.section('/', 1).toInt();
        auto &others = above(top, target)->below;
        auto &group = *std::ranges::find(others, target, &Branch::node);
        if (target == node || &group.below == &row || pathTo(one, target).size())
            return {};
        row[at].node = kMoved;
        group.below << one;
        // A group that is empty then goes too, but not a "not". The target stays with all above it.
        for (auto *left = above(top, kMoved);; left = above(top, kMoved)) {
            if (left->group == u"not")
                return {};
            if (left->below.size() > 1) {
                left->below.removeIf([](const Branch &gone) { return gone.node == kMoved; });
                break;
            }
            left->node = kMoved;
            left->below.clear();
        }
    }
    return {{node, node}};
}

std::optional<Condition> arrangementAt(const Rule &rule, int tree, int node) {
    if (tree < -1 || tree >= rule.triggers.size() || fieldsOf(rule, tree).isEmpty())
        return {};
    const auto &lines = linesOf(rule, tree);
    const auto line = std::ranges::find(lines, node, &Line::node);
    if (line == lines.end())
        return {};
    Condition one{tree, node, false, pathOf(*line), {}, {}, {}, {*line}};
    one.gone.first().path = one.path;
    one.arranges = true;
    const auto nodes = nodesOf(rule, tree);
    const auto whole = treeOf(nodes);
    const auto offer = [&](Arrangement way) {
        auto top = whole;
        const auto placed = arrange(top, node, way.word);
        const bool deep = levelsOf(top) > 17; // with what stands above the root
        if (!placed)
            return;
        if (deep || (nodes.size() == 4096 && way.word.startsWith("wrap_"))) {
            one.limitId = deep ? "rules.group_depth" : "rules.resource_limit";
            return;
        }
        way.to = pathTo(top, placed->first);
        if (placed->first != placed->second)
            way.to += QChar(0x2013) + pathTo(top, placed->second);
        one.ways << way;
    };
    for (const char *word : {"wrap_all", "wrap_not", "use_all", "use_any", "ungroup", "remove_not",
                             "move_up", "move_down"})
        offer({word});
    for (const auto &other : lines)
        if (other.group == u"all" || other.group == u"any")
            offer({"into/" + QString::number(other.node), pathOf(other), nameOf(other.group)});
    return one;
}

std::optional<Condition> removalAt(const Rule &rule, int tree, int node) {
    if (tree < -1 || tree >= rule.triggers.size())
        return {};
    const auto &lines = linesOf(rule, tree);
    const auto at = std::ranges::find(lines, node, &Line::node) - lines.begin();
    if (at == lines.size() || !lines[at].group.isEmpty())
        return {};
    // A group stands right above its first line. A second one would come after this condition.
    auto top = at;
    while (lines[top].path.endsWith(u".1") &&
           lines.value(at + 1).path != lines[top - 1].path + ".2")
        --top;
    auto gone = lines.sliced(top, at - top + 1);
    gone.first().path = pathOf(gone.first());
    return Condition{tree, node, false, pathOf(lines[at]), {}, {}, {}, gone};
}

// `nodes` without those of `gone`. All links follow the nodes that they lead to.
static QJsonArray without(const QJsonArray &nodes, const QList<Line> &gone) {
    const auto isGone = [&gone](int node) {
        return std::ranges::find(gone, node, &Line::node) != gone.end();
    };
    const auto moved = [&gone](int node) {
        const auto before = [node](const Line &one) { return one.node < node; };
        return QString::number(node - int(std::ranges::count_if(gone, before)));
    };
    QJsonArray left;
    for (int i = 0; i < nodes.size(); ++i) {
        if (isGone(i))
            continue;
        auto node = nodes[i].toObject();
        auto links = node.begin().value(); // or a comparison, which is an object
        if (links.isString()) {
            links = moved(links.toString().toInt());
        } else if (links.isArray()) {
            QJsonArray others;
            for (const QJsonValue link : links.toArray())
                if (const int to = link.toString().toInt(); !isGone(to))
                    others << moved(to);
            links = others;
        }
        left << node;
    }
    return left;
}

QString textProblem(const QString &text) {
    return !text.isValidUtf16()          ? "rules.invalid_value"
           : text.toUtf8().size() > 4096 ? "rules.resource_limit"
                                         : "";
}
// What is wrong with an input. One that is not entered yet is only missing.
static QString partProblem(const Condition &one, const QString &name) {
    if (one.field != kPerson)
        return one.problems[name];
    const auto part = one.parts.constFind(name);
    return part != one.parts.constEnd() && part->isEmpty() ? "rules.invalid_value"
                                                           : textProblem(one.parts[name]);
}
// What it shows. Only a right amount gets the decimal sign of `locale`.
static QString partText(const Condition &one, const QString &name, const QLocale &locale) {
    auto text = one.parts[name];
    return name == u"amount" && one.problems[name].isEmpty()
               ? text.replace('.', locale.decimalPoint())
               : text;
}

// Checks the inputs of an arrival, which are one moment.
static void setMoment(Condition &one) {
    const auto moment = endEntry(one.parts["date"], one.parts["clock"], one.zone);
    one.value = moment.utc.toString();
    one.problems.clear();
    if (one.value.isEmpty())
        one.problems[moment.field == QByteArrayView("timeClock") ? "clock" : "date"] =
            moment.why == QByteArrayView("time.zone_error") ? "time.zone_error"
                                                            : "rules.bad_arrival";
}
// Checks an input of a tip. A right amount is kept as the server spells it.
static void setTip(Condition &one, const QString &name, const QLocale &locale) {
    static const QRegularExpression sum(
        QRegularExpression::anchoredPattern("(0|[1-9][0-9]*)(?:([.,])([0-9]+))?")),
        code(QRegularExpression::anchoredPattern("[A-Z]{3}"));
    auto &text = one.parts[name];
    one.problems.remove(name);
    if (name == u"currency") {
        if (!code.match(text).hasMatch())
            one.problems[name] = "rules.bad_currency";
        return;
    }
    const auto parts = sum.match(text);
    const auto sign = parts.captured(2);
    if (!parts.hasMatch() || (!sign.isEmpty() && sign != locale.decimalPoint()))
        one.problems[name] = "rules.bad_tip_amount";
    else if (parts.capturedLength(1) + parts.capturedLength(3) > 256)
        one.problems[name] = "rules.amount_limit";
    else
        text.replace(',', '.');
}

std::optional<Condition> edited(const Rule &rule, Condition one, const QString &entry,
                                const QString &value, const QLocale &locale,
                                const QString &currency) {
    if (one.arranges) {
        const auto way = std::ranges::find(one.ways, value, &Arrangement::word);
        if (entry != u"arrange" || way == one.ways.end())
            return {};
        one.way = int(way - one.ways.begin());
        return one;
    }
    const auto values = valuesOf(one.field);
    if (entry == u"field") { // the others mean nothing for another field
        if (value == one.field || !fieldsOf(rule, one.tree).contains(value))
            return {};
        one = {.tree = one.tree,
               .node = one.node,
               .add = one.add,
               .path = one.path,
               .field = value,
               .zone = one.zone};
        if (value == kPerson)
            one.parts["provider"] = "twitch"; // the only service whose events name the person
        if (value == kTip && !currency.isEmpty())
            one.parts["currency"] = currency;
    } else if (entry == u"comparison" && ordersOf(one.field).contains(value)) {
        one.op = value;
    } else if (kInputs[one.field].contains(entry) && value != partText(one, entry, locale)) {
        one.parts[entry] = value;
        if (one.field == kArrival)
            setMoment(one);
        else if (one.field == kTip)
            setTip(one, entry, locale);
    } else if (one.field == kName && entry == u"empty" && value == u"true") {
        one.value.clear();
        one.empty = true;
    } else if (entry == u"value" && value != one.value &&
               (isCount(one.field) || one.field == kName || values.contains(value))) {
        one.value = value;
        one.empty = false;
    } else {
        return {};
    }
    return one;
}

// The comparison as the server spells it, or nothing while an entry is missing or wrong.
static QJsonObject leafOf(const Condition &one) {
    const bool count = isCount(one.field), flag = one.field == u"paused";
    if (one.op.isEmpty())
        return {};
    if (const auto members = membersOf(one.field); !members.isEmpty()) {
        QJsonObject parts{{"op", one.op}};
        for (const auto &name : members) {
            if (one.parts[name].isEmpty() || !partProblem(one, name).isEmpty())
                return {};
            parts[name] = one.parts[name];
        }
        if (one.field == kPerson)
            return {{kPerson, parts}};
        parts["field"] = one.field;
        return {{"money", parts}};
    }
    if ((one.value.isEmpty() && !one.empty) || (count && !isRight(one.value)) ||
        !textProblem(one.value).isEmpty())
        return {};
    const auto value = flag ? QJsonValue(one.value == u"true") : QJsonValue(one.value);
    return {{count                   ? "count"
             : flag                  ? "flag"
             : one.field == kArrival ? "integer"
                                     : "text",
             QJsonObject{{"field", one.field}, {"op", one.op}, {"value", value}}}};
}

std::optional<Rule> withCondition(Rule rule, const Condition &one) {
    const bool removes = !one.gone.isEmpty();
    const auto leaf = removes ? QJsonObject() : leafOf(one);
    if (one.arranges ? one.way < 0 : !removes && leaf.isEmpty())
        return {};
    auto nodes = nodesOf(rule, one.tree);
    if (one.arranges) {
        auto top = treeOf(nodes);
        QList<Line> lines;
        arrange(top, one.node, one.ways[one.way].word);
        nodes = written(top.below.first());
        if (!read(nodes, lines).isEmpty())
            return {};
    } else if (removes) {
        nodes = without(nodes, one.gone);
    } else if (!one.add) {
        if (nodes[one.node] == leaf)
            return {};
        nodes[one.node] = leaf;
    } else {
        if (nodes.size() == 1)
            nodes.prepend(QJsonObject{{"all", QJsonArray{"1"}}});
        if (!nodes.isEmpty()) {
            auto group = nodes[one.node].toObject();
            auto links = group.begin().value().toArray();
            links << QString::number(nodes.size());
            group.begin().value() = links;
            nodes[one.node] = group;
        }
        nodes << leaf;
    }
    auto triggers = rule.wire["triggers"].toArray();
    if (one.tree < 0) {
        rule.wire["common_condition"] = nodes;
        rule.common.clear();
        read(nodes, rule.common);
    } else {
        auto trigger = triggers[one.tree].toObject();
        trigger["condition"] = nodes;
        triggers[one.tree] = trigger;
    }
    return withTriggers(rule, triggers);
}

QString freeReference(const QByteArray &word, const QStringList &taken) {
    QString ref;
    int number = 0;
    do
        ref = QString::fromLatin1((word + '/' + QByteArray::number(++number)).toHex());
    while (taken.contains(ref));
    return ref;
}

QString newAction(const Rule &rule) {
    QStringList taken;
    for (const auto &change : rule.changes)
        taken << change.ref;
    return freeReference("action", taken);
}

QString newGroup(const Rules &rules) {
    QStringList taken;
    for (const auto &rule : rules.definitions)
        taken << rule.wire["exclusive_group_ref"].toString();
    return freeReference("group", taken);
}

Rule addedRule(const Rules &rules, int source) {
    Rule added;
    if (source >= 0)
        added = rules.definitions[source];
    else
        read(QJsonDocument::fromJson(R"({"rule_ref": "", "version_ref": "", "name": "",
            "description": "", "enabled": false, "priority": "0", "exclusive_group_ref": null,
            "excluded_rule_refs": [], "common_condition": [],
            "triggers": [{"kind": "cheer", "condition": []}], "actions": []})")
                 .object(),
             added);
    QStringList taken;
    for (const auto &rule : rules.definitions)
        taken << rule.ref;
    added.ref = freeReference("rule", taken);
    added.enabled = false;
    added.wire["enabled"] = false;
    added.wire["rule_ref"] = added.ref;
    return added;
}

Rules proposed(Rules rules, const Edit &edit) {
    auto &all = rules.definitions;
    switch (edit.kind) {
    case Edit::Switch:
        all[edit.index].enabled = !all[edit.index].enabled;
        all[edit.index].wire["enabled"] = all[edit.index].enabled;
        break;
    case Edit::Replace:
        all[edit.index] = *edit.rule;
        break;
    case Edit::New:
        all.insert(edit.index, *edit.rule);
        break;
    case Edit::Move:
        all.move(edit.index, edit.to);
        break;
    case Edit::Remove:
        all.removeAt(edit.index);
        break;
    }
    numberGroups(all);
    QHash<QString, int> places;
    for (int i = 0; i < all.size(); ++i)
        places[all[i].ref] = i;
    for (auto &rule : all) {
        rule.excludes.clear();
        for (const auto &excluded : rule.wire["excluded_rule_refs"].toArray())
            rule.excludes << places.value(excluded.toString(), -1);
    }
    return rules;
}

// The members that the trial and the save of a change have in common, or nothing.
static QJsonObject changeOf(const Rules &rules, const Edit &edit, bool live) {
    static const QStringList kinds{"replace", "replace", "new", "move", "remove"};
    if (rules.configuration.size() > 512 || !isReference(rules.configuration))
        return {};
    QJsonObject change{{"configuration_ref", rules.configuration},
                       {"kind", kinds[edit.kind]},
                       {"index", QString::number(edit.index)}};
    if (live)
        change["scope"] = "live";
    if (edit.kind == Edit::Move)
        change["to"] = QString::number(edit.to);
    if (edit.kind == Edit::Move || edit.kind == Edit::Remove)
        return change;
    // The server gives the versions; everything else goes back as it came.
    auto rule = proposed(rules, edit).definitions[edit.index].wire;
    rule.remove("version_ref");
    QJsonArray actions;
    for (const auto &action : rule["actions"].toArray()) {
        auto unversioned = action.toObject();
        unversioned.remove("version_ref");
        actions << unversioned;
    }
    rule["actions"] = actions;
    const auto text = QJsonDocument(rule).toJson(QJsonDocument::Compact);
    change["definition"] = QString::fromUtf8(text);
    return change;
}

Request sized(const QJsonObject &request, QByteArrayView path, const QByteArray &authorization,
              const QByteArray &host) {
    if (!request.contains("kind"))
        return {{}, "guided.trial_invalid"};
    const auto body = QJsonDocument(request).toJson(QJsonDocument::Compact);
    // What is certain of the size that the server counts (reference HTTP §4). A proxy adds fields.
    const auto length = QByteArray::number(body.size());
    auto size = QByteArrayView("POST").size() + path.size() + 12 + 2 + body.size();
    for (const auto &[name, value] :
         {std::pair<QByteArrayView, QByteArrayView>("Authorization", authorization),
          {"Accept", "application/json"},
          {"Accept-Encoding", "identity"},
          {"Content-Type", "application/json"},
          {"Accept-Language", "*"},
          {"User-Agent", "Mozilla/5.0"},
          {"Connection", "Keep-Alive"},
          {"Host", host},
          {"Content-Length", length}})
        size += name.size() + value.size() + 4;
    return size > 4096 ? Request{{}, "time.large"} : Request{body, {}};
}

Request switchRequest(const Rules &rules, const Edit &edit, const QString &bits,
                      const QByteArray &authorization, const QByteArray &host, bool live) {
    auto request = changeOf(rules, edit, live);
    request["bits"] = bits;
    return sized(request, "/api/v1/setup/rules/draft", authorization, host);
}

// Why the server would not save the change, as the answer to both requests.
static QString refused(const HttpReply &reply, const Rules &rules, const Edit &edit, Trial &out) {
    const auto body = http_json::successObject(reply, {"accepted", "code", "place", "detail"});
    return isPlain(reply) && body["accepted"] == false
               ? read(body, rules, edit, out.refusal.emplace())
               : kMalformed;
}

// Whether an accepted change has the version that it needs: none for a removal.
static bool isVersion(const QJsonValue &version, const Edit &edit) {
    return edit.kind == Edit::Remove ? version.isNull() : isReference(version);
}

Attempt trySwitched(const HttpReply &reply, const Rules &rules, const Edit &edit,
                    const QString &bits) {
    if (guided::failure(reply, 409, "conflict"))
        return {{}, "rules.draft_conflict"};
    if (reply.status != 200)
        return {{}, ofTrial(refusal(reply))};
    QString why = kMalformed;
    Trial trial;
    const auto accepted =
        http_json::successObject(reply, {"accepted", "revision", "version_ref", "trial"});
    if (isPlain(reply) && accepted["accepted"] == true) {
        const auto body = accepted["trial"].toObject();
        const auto revision = number(accepted["revision"].toString());
        // These are the rules of other settings: those with the change.
        auto changed = proposed(rules, edit);
        changed.configuration = body["configuration_ref"].toString();
        // Nothing could be saved after the last revision there is, so that no trial is accepted.
        if (revision && *revision >= 0 && *revision < std::numeric_limits<qint64>::max() &&
            isVersion(accepted["version_ref"], edit) &&
            changed.configuration != rules.configuration && hasExactMembers(body, kTrial))
            why = read(body, changed, bits, trial);
        trial.revision = accepted["revision"].toString();
        trial.configuration = changed.configuration;
        trial.version = accepted["version_ref"].toString();
    } else {
        why = refused(reply, rules, edit, trial);
    }
    return why.isEmpty() ? Attempt{trial, {}} : Attempt{{}, ofTrial(why)};
}

Request saveRequest(const Rules &rules, const Edit &edit, const Trial &accepted,
                    const QString &operation, const QByteArray &authorization,
                    const QByteArray &host, bool live) {
    auto request = changeOf(rules, edit, live);
    request["operation_id"] = operation;
    request["expected_revision"] = accepted.revision;
    return sized(request, "/api/v1/setup/rules/save", authorization, host);
}

Attempt trySaved(const HttpReply &reply, const Rules &rules, const Edit &edit,
                 const Trial &accepted) {
    if (guided::failure(reply, 409, "conflict"))
        return {{}, "rules.save_conflict"};
    if (reply.status == 403)
        return {{}, "time.forbidden"};
    if (reply.status != 200) {
        // Neither a full queue nor an answer that says nothing proves that nothing is stored.
        const auto why = refusal(reply);
        return {{}, why == u"time.unavailable" || why == kMalformed ? "time.unsure" : why};
    }
    const auto saved = http_json::successObject(
        reply, {"accepted", "revision", "configuration_ref", "version_ref"});
    const auto revision = number(accepted.revision);
    if (isPlain(reply) && saved["accepted"] == true && revision &&
        *revision < std::numeric_limits<qint64>::max() &&
        saved["revision"] == QString::number(*revision + 1) &&
        saved["configuration_ref"] == accepted.configuration &&
        isVersion(saved["version_ref"], edit) &&
        saved["version_ref"].toString() == accepted.version)
        return {{}, "time.saved"};
    Trial trial;
    return refused(reply, rules, edit, trial).isEmpty() ? Attempt{trial, {}}
                                                        : Attempt{{}, "time.unsure"};
}

QVariantMap display(const Rule &rule, const std::optional<Condition> &one, bool done,
                    const QLocale &locale, const std::optional<QLocale> &format) {
    QVariantList trees;
    for (int tree = -1; tree < rule.triggers.size(); ++tree) {
        const auto can = [&](int node, bool add) {
            return !one && conditionAt(rule, tree, node, add);
        };
        const auto &lines = linesOf(rule, tree);
        const bool arrange = !one && !fieldsOf(rule, tree).isEmpty();
        auto shown = display(lines, locale, format);
        for (int i = 0; i < lines.size(); ++i) {
            auto line = shown[i].toMap();
            const int node = lines[i].node;
            const bool change = can(node, false), remove = !one && lines[i].group.isEmpty();
            line.insert({{"path", pathOf(lines[i])},
                         {"node", node},
                         {"change", change},
                         {"add", can(node, true)},
                         {"remove", remove},
                         {"arrange", arrange},
                         {"readonly", remove && !change}});
            shown[i] = line;
        }
        trees << QVariantMap{
            {"nameId", tree < 0 ? QString("rules.common") : rule.triggers[tree].nameId},
            {"add", can(-1, true)},
            {"full", nodesOf(rule, tree).size() == 4096},
            {"lines", shown}};
    }
    if (!one)
        return {{"trees", trees}, {"form", QVariantMap()}};
    const auto listed = [](const QStringList &words, const QString &chosen) {
        QVariantList all;
        for (const auto &word : words)
            all << QVariantMap{{"word", word}, {"nameId", nameOf(word)}, {"on", word == chosen}};
        return all;
    };
    const auto &[tree, node, add, path, field, op, value, gone, isEmpty, parts, problems, zone,
                 arranges, ways, way, limitId] = *one;
    const bool count = isCount(field), wrong = count && !value.isEmpty() && !isRight(value);
    auto values = listed(valuesOf(field), value);
    if (!values.isEmpty() && !valuesOf(field).contains(value) && (isEmpty || !value.isEmpty()))
        values << QVariantMap{{"word", value}, {"text", value}, {"on", true}}; // only as saved
    QVariantList texts, empty;
    if (field == kName) {
        texts << QVariantMap{{"word", "value"},
                             {"nameId", "rules.value"},
                             {"text", value},
                             {"problemId", textProblem(value)}};
        empty = {QVariantMap{{"nameId", "rules.no_text"}, {"on", isEmpty}}};
    }
    for (const auto &name : kInputs[field])
        texts << QVariantMap{{"word", name},
                             {"nameId", nameOf(name)},
                             {"text", partText(*one, name, locale)},
                             {"problemId", partProblem(*one, name)}};
    QVariantMap provider;
    if (field == kPerson) {
        const bool twitch = parts["provider"] == u"twitch";
        provider[twitch ? "id" : "text"] = twitch ? "provider.twitch" : parts["provider"];
    }
    // The moment of an arrival, or its number if the inputs cannot show it.
    const bool arrives = field == kArrival && !value.isEmpty(), plain = parts["date"].isEmpty();
    const auto moment = !arrives ? QString()
                        : plain  ? value
                                 : inWords(value, zone, format.value_or(locale));
    const auto fields = gone.isEmpty() ? fieldsOf(rule, tree) : QStringList();
    QVariantList offered;
    for (const auto &[word, target, kindId, to] : ways)
        offered << QVariantMap{{"word", word},
                               {"nameId", nameOf(word.section('/', 0, 0))},
                               {"path", target},
                               {"kindId", kindId},
                               {"to", to}};
    const QVariantMap form{{"changeId", arranges          ? "rules.arrange"
                                        : !gone.isEmpty() ? "rules.remove_condition"
                                        : add             ? "rules.add_condition"
                                                          : "rules.change_condition"},
                           {"tree", tree + 1},
                           {"path", path},
                           {"removed", display(gone, locale, format)},
                           {"fields", listed(fields, field)},
                           {"comparisons", listed(ordersOf(field), op)},
                           {"values", values},
                           {"count", count},
                           {"text", count ? value : QString()},
                           {"problemId", wrong ? "rules.bad_count" : ""},
                           {"texts", texts},
                           {"empty", empty},
                           {"provider", provider},
                           {"hintId", field == kName            ? "rules.display_name_hint"
                                      : provider.contains("id") ? "rules.person_hint"
                                      : field == kArrival       ? "rules.arrival_format"
                                      : field == kTip           ? "rules.tip_hint"
                                                                : ""},
                           {"moment", moment},
                           {"momentId", arrives && plain ? "rules.arrival_utc_ms_number" : ""},
                           {"ways", way < 0 ? offered : QVariantList()},
                           {"way", offered.value(way).toMap()},
                           {"limitId", way < 0 ? limitId : QString()},
                           {"done", done}};
    return {{"trees", trees}, {"form", form}};
}

QVariantMap display(const Trial &trial, const QLocale &locale) {
    if (const auto &why = trial.refusal) {
        QVariantMap refusal{{"nameId", why->nameId},
                            {"rule", why->rule},
                            {"action", why->action},
                            {"trigger", why->trigger}};
        refusal.insert({{"common", why->common}, {"path", why->path}, {"entryId", why->entryId}});
        if (why->target >= 0)
            refusal.insert({{"target", why->target}, {"targetName", why->targetName}});
        return {{"refusal", refusal}};
    }
    const auto yes = [](bool limited) { return limited ? "provider.yes" : "provider.no"; };
    QVariantMap shown;
    if (trial.totals) {
        auto totals = trial.totals->display(locale);
        totals["score"] = signedAmount(false, trial.totals->score, locale);
        shown["totals"] = totals;
    }
    if (trial.decisions) {
        QVariantList rules;
        for (const auto &decision : *trial.decisions) {
            QVariantList changes;
            for (const auto &effect : decision.effects) {
                QVariantMap change{
                    {"nameId", effect.time ? "page.time" : "rules.points"},
                    {"requested", signedAmount(effect.time, effect.requested, locale)},
                    {"applied", signedAmount(effect.time, effect.applied, locale)}};
                if (effect.time)
                    change["limitedId"] = yes(effect.limited);
                changes << change;
            }
            rules << QVariantMap{
                {"nameId", decision.nameId}, {"blocker", decision.blocker}, {"changes", changes}};
        }
        shown["rules"] = rules;
    }
    QVariantList ties;
    for (const auto &tie : trial.ties)
        ties << QVariant(QVariantList(tie.begin(), tie.end()));
    shown["ties"] = ties;
    return shown;
}

} // namespace subathon::desktop::rules_json
