// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

#include <QJsonObject>

namespace subathon::desktop::http_json {

bool hasExactlyOne(const HttpReply &reply, const QByteArray &name, const QByteArray &value,
                   Qt::CaseSensitivity valueCase);
std::optional<QJsonObject> strictObject(const QByteArray &body);
bool hasExactMembers(const QJsonObject &object, QStringList names);
std::optional<QString> failureCode(const HttpReply &reply);
// The body of a 200 with exactly these members, otherwise an empty object.
QJsonObject successObject(const HttpReply &reply, const QStringList &members);
// A 200 that says nothing but the revision after `revision`.
bool nextRevision(const HttpReply &reply, qint64 revision);
// A refusal of the request itself: nothing was stored.
bool requestRefused(const HttpReply &reply);

} // namespace subathon::desktop::http_json
