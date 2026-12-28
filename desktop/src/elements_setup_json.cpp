// SPDX-License-Identifier: GPL-3.0-or-later
#include "elements_setup_json.hpp"
#include "http_json.hpp"

#include <QRegularExpression>

#include <algorithm>

namespace subathon::desktop::elements_setup {
namespace {
using http_json::successObject;

// A decimal string from 1 on in its only spelling, otherwise 0.
qint64 revision(const QJsonObject &object) {
    const auto text = object.value("revision").toString();
    const auto number = text.toLongLong();
    return number > 0 && QString::number(number) == text ? number : 0;
}

bool matches(const QString &text, const char *pattern) {
    return QRegularExpression(QRegularExpression::anchoredPattern(QLatin1StringView(pattern)))
        .match(text)
        .hasMatch();
}
} // namespace

std::optional<ElementsState> state(const HttpReply &reply) {
    const auto object = successObject(reply, {"configured", "revision", "token"});
    ElementsState found{object.value("configured").toBool(), revision(object),
                        object.value("token").toString()};
    if (!object.value("configured").isBool() || !found.revision ||
        !QStringList{"none", "stored", "unreadable", "unknown"}.contains(found.token))
        return {};
    if (found.configured)
        return found;
    // Without a channel the server reads no store and always answers the same. That revision only
    // fills the place.
    if (found.revision != 1 || found.token != u"unknown")
        return {};
    found.revision = 0;
    return found;
}

Result result(const HttpReply &reply, const QByteArray &token) {
    static const QStringList ends{
        "refused",         "timeout",           "lost",      "invalid_reply",
        "missing_channel", "first_after_start", "cancelled", "different_after_start"};
    // Only the object with exactly these members has a state here.
    const auto is = [](const QJsonObject &object, const char *state) {
        return object.value("state") == QLatin1StringView(state);
    };
    if (const auto end = successObject(reply, {"state"}).value("state").toString();
        ends.contains(end)) {
        const auto word = end == u"refused" ? QStringLiteral("rejected") : end;
        return {{}, "elements." + word, {}, {}, {}, 0};
    }
    if (const auto object = successObject(reply, {"state", "check_id"}); is(object, "pending")) {
        const auto handle = object.value("check_id").toString();
        if (matches(handle, "[0-9a-f]{32}"))
            return {"pending", {}, handle.toLatin1(), {}, {}, 0};
    }
    if (const auto object = successObject(reply, {"state", "revision"});
        is(object, "stored") && revision(object))
        return {"stored", {}, {}, {}, {}, revision(object)};
    const auto object =
        successObject(reply, {"state", "channel_id", "current_channel_id", "revision"});
    const auto usable = [&token](const QString &id) {
        return matches(id, "[A-Za-z0-9_-]{1,256}") &&
               (token.isEmpty() || !id.contains(QLatin1StringView(token)));
    };
    const auto channel = object.value("channel_id").toString();
    const auto current = object.value("current_channel_id");
    if (is(object, "accepted") && revision(object) && usable(channel) &&
        (current.isNull() || usable(current.toString())))
        return {"accepted", {}, {}, channel, current.toString(), revision(object)};
    return {};
}

QByteArray token(QStringView typed) {
    auto secret = typed.trimmed().toUtf8();
    if (secret.size() > 2048 ||
        !std::ranges::all_of(secret, [](char c) { return c > ' ' && c < '\x7f'; })) {
        secret.fill('\0');
        secret.clear();
    }
    return secret;
}

QByteArray begin(const QByteArray &token, const QString &channel, qint64 revision) {
    QByteArray body;
    // The room comes first, so that appending leaves no second copy behind.
    body.reserve(2 * token.size() + channel.size() + 96);
    body.append(R"({"token":")");
    for (const char c : token) {
        if (c == '"' || c == '\\')
            body.append('\\');
        body.append(c);
    }
    if (!channel.isEmpty()) {
        body.append(R"(","channel_id":")").append(channel.toLatin1());
        body.append(R"(","expected_revision":")").append(QByteArray::number(revision));
    }
    return body.append(R"("})");
}

QByteArray follow(const char *member, const QByteArray &handle) {
    return QByteArray("{\"").append(member).append("\":\"").append(handle).append("\"}");
}

} // namespace subathon::desktop::elements_setup
