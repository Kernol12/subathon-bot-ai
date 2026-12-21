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

} // namespace subathon::desktop::http_json
