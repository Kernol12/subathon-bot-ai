// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_links_json.hpp"
#include "http_json.hpp"

#include <QJsonArray>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QUrl>

#include <algorithm>

namespace subathon::desktop::overlay_links {
namespace {
using namespace http_json;

constexpr QByteArrayView kMarker = "#credential=ov1.";
constexpr qsizetype kSecret = 64;

// The body of a 200 with exactly these members, otherwise an empty object.
QJsonObject success(const HttpReply &reply, const QStringList &members) {
    if (reply.status != 200 ||
        !hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive))
        return {};
    const auto object = strictObject(reply.body);
    return object && hasExactMembers(*object, members) ? *object : QJsonObject{};
}

// A decimal string in its only spelling.
std::optional<qint64> number(const QJsonValue &value) {
    const auto text = value.toString();
    bool ok = false;
    const auto parsed = text.toLongLong(&ok);
    return ok && QString::number(parsed) == text ? std::optional(parsed) : std::nullopt;
}

bool concerns(const QJsonObject &object, const QString &overlay, qint64 generation) {
    return object.value("overlay") == overlay &&
           object.value("generation") == QString::number(generation);
}

} // namespace

// Only an issue may answer with a link. Elsewhere a body that holds one is not even parsed, because
// the copies of the parser are not wiped.
QList<State> states(const HttpReply &reply) {
    if (reply.body.contains(kMarker))
        return {};
    const auto list = success(reply, {"overlays"}).value("overlays").toArray();
    QList<State> found;
    for (const auto &entry : list) {
        const auto object = entry.toObject();
        const auto name = object.value("state").toString();
        const auto revision = number(object.value("generation"));
        const auto changed = number(object.value("changed_utc_ms"));
        const bool valid =
            name == u"none"
                ? revision == 0 && object.value("changed_utc_ms").isNull()
                : (name == u"active" || name == u"revoked") && revision && *revision > 0 && changed;
        if (!valid || object.value("overlay") != kNames.value(found.size()) ||
            !hasExactMembers(object, {"overlay", "state", "generation", "changed_utc_ms"}))
            return {};
        found.append({name, *revision, changed});
    }
    return found.size() == kNames.size() ? found : QList<State>{};
}

std::optional<QByteArray> issuedLink(HttpReply &reply, const QString &overlay, qint64 revision) {
    auto &body = reply.body;
    const auto start = body.indexOf(kMarker) + kMarker.size();
    if (body.count(kMarker) != 1 || body.size() - start < kSecret)
        return {};
    auto secret = body.sliced(start, kSecret);
    const auto wipe = qScopeGuard([&secret] { secret.fill('\0'); });
    if (!std::ranges::all_of(
            secret, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
        return {};
    std::fill_n(body.data() + start, kSecret, '0');

    const auto object = success(reply, {"overlay", "generation", "link"});
    const auto text = object.value("link").toString();
    const QRegularExpression form(QRegularExpression::anchoredPattern(
        "https://[^/?#@\\s]+/overlay/" + overlay + "#credential=ov1\\.0{64}"));
    const QUrl url(text, QUrl::StrictMode); // It must open, also with a port.
    if (!concerns(object, overlay, revision + 1) || !form.match(text).hasMatch() ||
        !url.isValid() || url.host().isEmpty())
        return {};
    // The room comes first, so that appending leaves no second copy behind.
    QByteArray link;
    link.reserve(text.toUtf8().size());
    link.append(text.toUtf8().chopped(kSecret)).append(secret);
    return link;
}

std::optional<bool> revoked(const HttpReply &reply, const QString &overlay, qint64 revision) {
    if (reply.body.contains(kMarker))
        return {};
    const auto object = success(reply, {"overlay", "generation", "disposition"});
    const bool ended = object.value("disposition") == "revoked";
    if ((!ended && object.value("disposition") != "unchanged") ||
        !concerns(object, overlay, ended ? revision + 1 : revision))
        return {};
    return ended;
}

} // namespace subathon::desktop::overlay_links
