// SPDX-License-Identifier: GPL-3.0-or-later
#include "rules_setup_json.hpp"
#include "guided_setup_json.hpp"
#include "http_json.hpp"
#include "milestone_progress_json.hpp"

#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>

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

// Each reads one object into `out` and says why it cannot, or nothing.
QString read(const QJsonObject &action, Change &out) {
    if (action.size() != 3 || !areStrings(action, {"action_ref", "version_ref"}))
        return kMalformed;
    if (!action.contains("delta"))
        return kUnknown;
    const auto delta = action["delta"].toObject();
    static const QRegularExpression decimal(
        QRegularExpression::anchoredPattern("-?(0|[1-9][0-9]*)(\\.[0-9]+)?([eE][+-]?[0-9]+)?"));
    if (!hasExactMembers(delta, {"unit", "target_ref", "fixed"}) ||
        !areStrings(delta, delta.keys()) || !decimal.match(delta["fixed"].toString()).hasMatch())
        return kMalformed;
    out = {action["action_ref"].toString(), action["version_ref"].toString(),
           delta["unit"].toString(), delta["target_ref"].toString(), delta["fixed"].toString()};
    return out.unit == u"milliseconds" || out.unit == u"micro_points" ? QString() : kUnknown;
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
    out.ref = rule["rule_ref"].toString();
    out.version = rule["version_ref"].toString();
    out.name = rule["name"].toString();
    out.description = rule["description"].toString();
    out.priority = rule["priority"].toString();
    out.enabled = rule["enabled"].toBool();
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
        amount = time ? guided::duration(*whole, locale, true)
                      : (*whole > 0 ? "+" : "") + milestone_json::signedPoints(*whole, locale);
        unit.clear();
    }
    return {{"nameId", time ? "page.time" : "rules.points"}, {"amount", amount}, {"unitId", unit}};
}

} // namespace subathon::desktop::rules_json
