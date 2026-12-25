// SPDX-License-Identifier: GPL-3.0-or-later
#include "twitch_setup_json.hpp"
#include "http_json.hpp"

#include <algorithm>

namespace subathon::desktop::twitch_setup {
namespace {
using namespace http_json;

constexpr qsizetype kMaxText = 256, kMaxAddress = 2048;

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
// The page at Twitch where the owner approves: exactly this beginning, then printable ASCII that
// cannot lead anywhere else.
bool isTwitchPage(QStringView address) {
    constexpr QStringView start = u"https://id.twitch.tv/oauth2/authorize?";
    return address.size() > start.size() && address.startsWith(start) &&
           std::ranges::all_of(
               address, [](QChar c) { return c > u' ' && c <= u'~' && c != u'#' && c != u'\\'; });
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

std::optional<TwitchState> state(const HttpReply &reply, QString &address) {
    const auto object = successObject(
        reply, {"revision", "application", "link", "attempt", "callback_address", "last_command"});
    const auto link = object["link"].toObject(), attempt = object["attempt"].toObject();
    const auto last = object["last_command"], callback = object["callback_address"];
    const auto command = last.toObject();
    const auto number = object["revision"].toString();
    TwitchState found{
        number.toLongLong(),
        object["application"].toString(),
        callback.toString(),
        command["kind"].toString(),
        command["state"] == "running",
        command["refusal"].toString(),
        {link["state"].toString(), link["reason"].toString(), link["login"].toString()},
        attempt["state"].toString()};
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
        !(attempt["address"].isNull() ||
          (attempt["address"].isString() && attempt["state"] == "waiting")))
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
    auto page = attempt["address"].toString();
    found.addressed = isTwitchPage(page);
    if (found.addressed)
        address.swap(page);
    const bool valid = found.addressed || attempt["address"].isNull();
    page.fill(QChar::Null);
    return valid ? std::optional(found) : std::nullopt;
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

QByteArray startCommand(qint64 revision, bool replace) {
    return R"({"expected_revision":")" + QByteArray::number(revision) + R"(","replace_account":)" +
           (replace ? "true}" : "false}");
}

QByteArray finishCommand(qint64 revision, QStringView address) {
    auto text = address.trimmed().toUtf8();
    QByteArray body;
    if (text.size() <= kMaxAddress && text.contains('?')) {
        body.reserve(6 * text.size() + 64);
        body.append(R"({"expected_revision":")").append(QByteArray::number(revision));
        body.append(R"(","address":")");
        append(body, text);
        body.append(R"("})");
    }
    text.fill('\0');
    return body;
}

} // namespace subathon::desktop::twitch_setup
