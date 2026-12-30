// SPDX-License-Identifier: GPL-3.0-or-later
#include "provider_status_json.hpp"
#include "http_json.hpp"

#include <QJsonArray>
#include <QRegularExpression>

namespace subathon::desktop {
namespace {
using namespace http_json;

const QStringList features{
    "history",       "gap_replay",    "refunds",      "application_registration",
    "api_key_setup", "webhook_setup", "browser_link", "public_client_setup",
    "send_chat"};
const QStringList twitchReasons{"closed",  "keepalive_expired", "welcome_expired", "protocol_error",
                                "revoked", "token_ended",       "create_failed",   "restart"};
const QStringList elementReasons{"closed", "deadline", "reconnect_rejected", "handoff_lost",
                                 "restart"};
const QStringList refusals{"unauthorized", "bad_request", "message_type", "internal",
                           "deadline",     "rate_limit",  "other",        "channel_mismatch"};

QVariantMap metric(const QString &label, const QString &value) {
    return {{"label", "provider." + label}, {"value", "provider." + value}};
}

QVariantMap literal(const QString &label, const QString &text) {
    return {{"label", "provider." + label}, {"literal", text}};
}

QString flag(const QJsonValue &value) {
    return value.isNull() ? "unknown" : value.toBool() ? "yes" : "no";
}

bool grants(QVariantList &rows, const QJsonValue &list, const QJsonValue &linked, bool twitch) {
    if (!twitch || linked.isNull()) {
        rows.append(metric("grants", "unknown"));
        return list.isNull();
    }
    if (!list.isArray())
        return false;
    const QJsonArray both{"bits:read", "channel:read:subscriptions"};
    if (list == both)
        rows.append(literal("grants", "bits:read, channel:read:subscriptions"));
    else if (!linked.toBool())
        return false;
    else if (list == QJsonArray{})
        rows.append(metric("grants", "complete"));
    else if (list == QJsonArray{"bits:read"})
        rows.append(literal("grants", "bits:read"));
    else if (list == QJsonArray{"channel:read:subscriptions"})
        rows.append(literal("grants", "channel:read:subscriptions"));
    else
        return false;
    return true;
}

bool timestamp(QVariantList &rows, const QString &label, const QJsonValue &value) {
    if (value.isNull()) {
        rows.append(metric(label, "unknown"));
        return true;
    }
    const auto text = value.toString();
    bool ok = false;
    const auto number = text.toLongLong(&ok);
    if (!ok || QString::number(number) != text)
        return false;
    rows.append(literal(label, text));
    return true;
}

bool coverage(QVariantList &rows, const QJsonObject &provider, bool twitch) {
    const auto gap = provider.value("gap").toString();
    const auto count = provider.value("gap_count");
    const auto recent = provider.value("recent_gaps");
    if (!recent.isArray() || recent.toArray().size() > 16)
        return false;
    const auto intervals = recent.toArray();
    rows.append(metric("gaps", gap));
    if (gap == "unknown") {
        rows.append(metric("total", "unknown"));
        return count.isNull() && intervals.isEmpty();
    }
    if (gap != "none" && gap != "open" && gap != "unrecoverable" && gap != "recovered")
        return false;
    static const QRegularExpression decimal(QRegularExpression::anchoredPattern("0|[1-9][0-9]*"));
    const auto digits = count.toString();
    // The total can exceed 64 bits. Compare it to the short list without narrowing.
    const auto minimum = QString::number(intervals.size());
    if (!decimal.match(digits).hasMatch() || (digits == "0") != (gap == "none") ||
        digits.size() < minimum.size() || (digits.size() == minimum.size() && digits < minimum))
        return false;
    rows.append(literal("total", digits));
    const auto &reasons = twitch ? twitchReasons : elementReasons;
    for (const auto &item : intervals) {
        const auto interval = item.toObject();
        const auto reason = interval.value("reason").toString();
        const auto open = interval.value("open");
        if (!hasExactMembers(interval, {"reason", "open", "started_at_ms", "ended_at_ms"}) ||
            !reasons.contains(reason) || !open.isBool())
            return false;
        rows.append(metric(reason == "closed" ? "connection_closed" : reason,
                           open.toBool() ? "open" : "closed"));
        if (!timestamp(rows, "start", interval.value("started_at_ms")) ||
            !timestamp(rows, "end", interval.value("ended_at_ms")))
            return false;
    }
    return true;
}

bool appendProvider(QVariantList &rows, const QJsonObject &provider, bool twitch) {
    const QString name = twitch ? "twitch" : "streamelements";
    const auto configured = provider.value("configured");
    const auto linked = provider.value("linked");
    const auto health = provider.value("health").toString();
    // The two optional members.
    auto required = provider;
    const auto refusal = required.take("refusal");
    const bool refused = !refusal.isUndefined();
    const auto channel = required.take("reported_channel_id");
    const bool named = !channel.isUndefined();
    if (!hasExactMembers(required, {"provider", "configured", "linked", "health", "missing_grants",
                                    "capabilities", "gap", "gap_count", "recent_gaps"}) ||
        provider.value("provider").toString() != name || !configured.isBool() ||
        (!linked.isBool() && !linked.isNull()))
        return false;
    if (!configured.toBool() &&
        (!linked.isNull() || health != "unknown" || provider.value("gap").toString() != "unknown"))
        return false;
    if (!twitch && linked.isBool() && !linked.toBool() && health != "setup_required")
        return false;
    if (refused && (twitch || !linked.toBool() || health != "disconnected" ||
                    !refusals.contains(refusal.toString())))
        return false;
    static const QRegularExpression shown(
        QRegularExpression::anchoredPattern("[A-Za-z0-9_-]{1,64}"));
    if (named &&
        (refusal.toString() != "channel_mismatch" || !shown.match(channel.toString()).hasMatch()))
        return false;
    rows.append(QVariantMap{{"value", "provider." + name}});
    rows.append(metric(twitch ? "return_address" : "configured", flag(configured)));
    rows.append(metric(twitch ? "linked" : "stored", flag(linked)));
    if (health == "unknown" || (twitch && health == "setup_required"))
        rows.append(metric("connection", health));
    else if (health == "setup_required") // StreamElements is optional
        rows.append(metric("connection", "not_set_up"));
    else if (health == "connected" || health == "connecting" || health == "disconnected")
        rows.append(QVariantMap{{"label", "provider.connection"},
                                {"value", "connection.status." + health}});
    else
        return false;
    if (refused) {
        auto connection = rows.last().toMap();
        connection["refusalId"] = "provider.refusal." + refusal.toString();
        if (named) // data, never a text ID
            connection["reportedChannelId"] = channel.toString();
        rows.last() = connection;
    }
    if (!grants(rows, provider.value("missing_grants"), linked, twitch))
        return false;

    const auto caps = provider.value("capabilities").toObject();
    if (!hasExactMembers(caps, features))
        return false;
    for (const auto &feature : features) {
        const auto support = caps.value(feature).toString();
        if (support != "unknown" &&
            (!configured.toBool() || (support != "supported" && support != "unsupported")))
            return false;
        rows.append(metric(feature, support));
    }
    return coverage(rows, provider, twitch);
}
} // namespace

QVariantList providerRows(const HttpReply &reply) {
    if (reply.status != 200 || reply.body.size() > 65536 ||
        !http_json::hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive))
        return {};
    const auto body = http_json::strictObject(reply.body);
    if (!body || !http_json::hasExactMembers(*body, {"providers"}))
        return {};
    const auto pair = body->value("providers").toArray();
    QVariantList rows;
    if (pair.size() != 2 || !appendProvider(rows, pair.at(0).toObject(), true) ||
        !appendProvider(rows, pair.at(1).toObject(), false))
        return {};
    return rows;
}
} // namespace subathon::desktop
