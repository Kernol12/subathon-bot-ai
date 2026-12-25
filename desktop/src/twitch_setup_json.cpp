// SPDX-License-Identifier: GPL-3.0-or-later
#include "twitch_setup_json.hpp"
#include "http_json.hpp"

namespace subathon::desktop::twitch_setup {
namespace {
using namespace http_json;

constexpr qsizetype kMaxText = 256;

bool oneOf(const QJsonValue &value, const QStringList &words) {
    return value.isString() && words.contains(value.toString());
}
// Null or a text that is not empty. The copy that Qt makes of it is wiped.
bool textOrNull(const QJsonValue &value) {
    auto text = value.toString();
    const bool valid = value.isNull() || !text.isEmpty();
    text.fill(QChar::Null);
    return valid;
}

void append(QByteArray &body, const QByteArray &text) {
    for (const char c : text) {
        if (c >= 0 && c < ' ') {
            body.append("\\u00").append(c < 16 ? '0' : '1').append("0123456789abcdef"[c % 16]);
            continue;
        }
        if (c == '"' || c == '\\')
            body.append('\\');
        body.append(c);
    }
}

} // namespace

std::optional<TwitchState> state(const HttpReply &reply) {
    const auto object = successObject(
        reply, {"revision", "application", "link", "attempt", "callback_address", "last_command"});
    const auto link = object["link"].toObject(), attempt = object["attempt"].toObject();
    const auto last = object["last_command"], callback = object["callback_address"];
    const auto command = last.toObject();
    const auto number = object["revision"].toString();
    const TwitchState found{
        number.toLongLong(),
        object["application"].toString(),
        callback.toString(),
        command["kind"].toString(),
        command["state"] == "running",
        command["refusal"].toString(),
        {link["state"].toString(), link["reason"].toString(), link["login"].toString()}};
    // A decimal string from 1 on in its only spelling.
    if (found.revision < 1 || QString::number(found.revision) != number ||
        !oneOf(object["application"], {"none", "checking", "ready", "unreadable", "unknown"}) ||
        !textOrNull(callback))
        return {};
    if (!hasExactMembers(link, {"state", "reason", "login"}) ||
        !oneOf(link["state"], {"none", "linked", "link_again", "unverified", "uncertain"}) ||
        !(link["reason"].isNull() ||
          oneOf(link["reason"], {"rejected", "application_changed", "refresh_uncertain"})) ||
        !textOrNull(link["login"]))
        return {};
    if (!hasExactMembers(attempt, {"state", "address"}) ||
        !oneOf(attempt["state"], {"none", "waiting", "expired"}) ||
        !textOrNull(attempt["address"]) ||
        !(attempt["address"].isNull() || attempt["state"] == "waiting"))
        return {};
    static const auto refusals =
        QStringLiteral("denied resource_limit invalid_input callback_unconfigured "
                       "application_missing unknown_state attempt_expired "
                       "authorization_not_completed stale_application transport clock_unavailable "
                       "provider_unclassified client_mismatch account_changed bot_is_broadcaster "
                       "scope_mismatch grant_unavailable credential_unreadable store_failed")
            .split(' ');
    if (!last.isNull() &&
        (!hasExactMembers(command, {"kind", "state", "refusal"}) ||
         !oneOf(command["kind"], {"application", "start", "complete"}) ||
         !oneOf(command["state"], {"running", "done"}) ||
         !(command["refusal"].isNull() || (!found.running && oneOf(command["refusal"], refusals)))))
        return {};
    if ((found.application == u"checking") != (found.running && found.command == u"application"))
        return {};
    // Without a return address the server reads nothing and always answers the same.
    if (callback.isNull() &&
        (found.revision != 1 || found.application != u"unknown" || link["state"] != "uncertain" ||
         !link["reason"].isNull() || !link["login"].isNull() || attempt["state"] != "none" ||
         !last.isNull()))
        return {};
    return found;
}

QByteArray command(qint64 revision, QStringView id, QStringView secret) {
    auto name = id.trimmed().toUtf8(), key = secret.trimmed().toUtf8();
    QByteArray body;
    const auto fits = [](const QByteArray &text) {
        return !text.isEmpty() && text.size() <= kMaxText;
    };
    if (fits(name) && fits(key)) {
        // The room comes first, so that appending leaves no second copy behind.
        body.reserve(6 * (name.size() + key.size()) + 96);
        body.append(R"({"expected_revision":")").append(QByteArray::number(revision));
        body.append(R"(","client_id":")");
        append(body, name);
        body.append(R"(","client_secret":")");
        append(body, key);
        body.append(R"("})");
    }
    name.fill('\0');
    key.fill('\0');
    return body;
}

} // namespace subathon::desktop::twitch_setup
