// SPDX-License-Identifier: GPL-3.0-or-later
#include "elements_setup_json.hpp"
#include "http_json.hpp"

#include <algorithm>
#include <limits>

namespace subathon::desktop::elements_setup {
namespace {
using namespace http_json;

bool isJson(const HttpReply &reply) {
    return hasExactlyOne(reply, "content-type", "application/json", Qt::CaseInsensitive);
}

// The body of a 200 with exactly these members, otherwise an empty object.
QJsonObject success(const HttpReply &reply, const QStringList &members) {
    const auto object =
        reply.status == 200 && isJson(reply) ? strictObject(reply.body) : std::nullopt;
    return object && hasExactMembers(*object, members) ? *object : QJsonObject{};
}

} // namespace

std::optional<ElementsState> state(const HttpReply &reply) {
    const auto object = success(reply, {"configured", "revision", "token"});
    const auto revision = object.value("revision").toString();
    const ElementsState found{object.value("configured").toBool(), revision.toLongLong(),
                              object.value("token").toString()};
    // A decimal string from 1 on in its only spelling.
    if (!object.value("configured").isBool() || found.revision < 1 ||
        QString::number(found.revision) != revision ||
        !QStringList{"none", "stored", "unreadable", "unknown"}.contains(found.token))
        return {};
    // Without a channel the server reads no store and always answers the same.
    if (!found.configured && (found.revision != 1 || found.token != u"unknown"))
        return {};
    return found;
}

bool stored(const HttpReply &reply, qint64 revision) {
    return revision < std::numeric_limits<qint64>::max() &&
           success(reply, {"revision"}).value("revision") == QString::number(revision + 1);
}

bool refused(const HttpReply &reply) {
    const auto code = isJson(reply) ? failureCode(reply) : std::nullopt;
    return reply.status == 400
               ? code == u"invalid_encoding" || code == u"invalid_json" ||
                     code == u"invalid_primitive"
               : (reply.status == 413 || reply.status == 431) && code == u"resource_limit";
}

QByteArray command(qint64 revision, QStringView token) {
    auto secret = token.trimmed().toUtf8();
    QByteArray body;
    if (!secret.isEmpty() && secret.size() <= 2048 &&
        std::ranges::all_of(secret, [](char c) { return c > ' ' && c < '\x7f'; })) {
        // The room comes first, so that appending leaves no second copy behind.
        body.reserve(2 * secret.size() + 64);
        body.append(R"({"expected_revision":")").append(QByteArray::number(revision));
        body.append(R"(","token":")");
        for (const char c : std::as_const(secret)) {
            if (c == '"' || c == '\\')
                body.append('\\');
            body.append(c);
        }
        body.append(R"("})");
    }
    secret.fill('\0');
    return body;
}

} // namespace subathon::desktop::elements_setup
