// SPDX-License-Identifier: GPL-3.0-or-later
#include "rules_setup_json.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "milestone_progress_json.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QTimeZone>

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

// Why `value` is none of `words`, or nothing. A word that belongs elsewhere is a wrong form, any
// other one is newer than this program.
QString check(const QJsonValue &value, const QStringList &words) {
    const auto word = value.toString();
    if (words.contains(word))
        return {};
    const auto has = [&word](const QStringList &list) { return list.contains(word); };
    const bool known = has(kOrder) || has(kKinds) || std::ranges::any_of(kFields, has) ||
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

// Each reads one object into `out` and says why it cannot, or nothing.
QString read(const QJsonObject &action, Change &out) {
    if (action.size() != 3 || !areStrings(action, {"action_ref", "version_ref"}))
        return kMalformed;
    if (!action.contains("delta"))
        return kUnknown;
    const auto delta = action["delta"].toObject();
    if (!hasExactMembers(delta, {"unit", "target_ref", "fixed"}) ||
        !areStrings(delta, delta.keys()) || !isDecimal(delta["fixed"].toString()))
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
        out.parts = {word("actor_" + op)};
        for (const char *name : {"provider", "source_account", "actor_id"}) {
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
        out.parts << Part{Part::Plain, text} << Part{Part::Plain, currency};
        return isDecimal(text) && !currency.isEmpty() ? QString() : kMalformed;
    }
    if (tag == u"count") {
        out.parts << Part{Part::Plain, text};
        return QString::number(text.toULongLong()) == text ? QString() : kMalformed;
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
    const bool whole =
        nodes.isEmpty() || walk(nodes, seen, 0, nodes[0].children.isEmpty() ? "" : "1", 1, out);
    return whole ? QString() : kMalformed;
}

QString read(const QJsonObject &trigger, Trigger &out) {
    if (!hasExactMembers(trigger, {"kind", "condition"}) || !trigger["condition"].isArray())
        return kMalformed;
    if (const auto why = check(trigger["kind"], kKinds); !why.isEmpty())
        return why;
    out.nameId = nameOf(trigger["kind"].toString());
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

QString read(const QJsonObject &body, Rules &out) {
    if (!areStrings(body, {"configuration_ref"}) ||
        !number(body["maximum_chain_depth"].toString()) ||
        !number(body["maximum_generated_events"].toString()) || !body["definitions"].isArray())
        return kMalformed;
    out.configuration = body["configuration_ref"].toString();
    const auto definitions = body["definitions"].toArray();
    QHash<QString, int> places;
    QStringList groups;
    for (const auto &definition : definitions) {
        const auto rule = definition.toObject();
        auto &next = out.definitions.emplace_back();
        if (const auto why = read(rule, next); !why.isEmpty())
            return why;
        if (places.contains(next.ref))
            return kMalformed;
        places[next.ref] = int(out.definitions.size()) - 1;
        const auto group = rule["exclusive_group_ref"];
        if (group.isString()) {
            if (!groups.contains(group.toString()))
                groups << group.toString();
            next.group = int(groups.indexOf(group.toString())) + 1;
        } else if (!group.isNull()) {
            return kMalformed;
        }
    }
    // An exclusion can name a later rule.
    for (qsizetype i = 0; i < definitions.size(); ++i)
        for (const auto &excluded : definitions[i]["excluded_rule_refs"].toArray()) {
            if (!excluded.isString() || !places.contains(excluded.toString()))
                return kMalformed;
            out.definitions[i].excludes << places[excluded.toString()];
        }
    return {};
}

// What a refusal says. Without the server's own code it says nothing, except for a 403, which comes
// without its body.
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

// A change with its sign.
QString signedAmount(bool time, qint64 whole, const QLocale &locale) {
    return time ? guided::duration(whole, locale, true)
                : (whole > 0 ? "+" : "") + milestone_json::signedPoints(whole, locale);
}
} // namespace

Reading decode(const HttpReply &reply) {
    if (reply.status != 200)
        return {{}, refusal(reply)};
    auto body = http_json::successObject(reply, {"configuration_ref", "maximum_chain_depth",
                                                 "maximum_generated_events", "definitions"});
    // Qt drops a U+FEFF at the start of a text, unless it is escaped.
    if (!body.isEmpty() && reply.body.contains("\xEF\xBB\xBF"))
        body = QJsonDocument::fromJson(QByteArray(reply.body).replace("\xEF\xBB\xBF", "\\ufeff"))
                   .object();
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

QVariantList display(const QList<Line> &condition, const QLocale &locale) {
    QVariantList shown;
    for (const auto &line : condition) {
        QVariantList parts;
        for (const auto &[kind, value] : line.parts) {
            const bool amount = kind == Part::Time || kind == Part::Points;
            parts << QVariantMap{
                {kind == Part::Word   ? "id"
                 : kind == Part::Text ? "text"
                                      : "value",
                 amount ? signedAmount(kind == Part::Time, value.toLongLong(), locale) : value}};
        }
        shown << QVariantMap{{"path", line.path}, {"person", line.person}, {"parts", parts}};
    }
    return shown;
}

Attempt tryOut(const HttpReply &, const Rules &, const QString &) { return {}; }
QVariantMap display(const Trial &, const QLocale &) { return {}; }

} // namespace subathon::desktop::rules_json
