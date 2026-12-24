// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

namespace subathon::desktop::overlay_links {

// The two overlays in the order of the server's answer.
inline const QStringList kNames{QStringLiteral("timer"), QStringLiteral("progress")};

struct State {
    QString name; // none, active or revoked
    qint64 revision = 0;
    std::optional<qint64> changedUtcMs; // without a value only for none
};

// Both states of a valid 200 to a read, in the order of kNames, otherwise an empty list.
QList<State> states(const HttpReply &reply);

// The link of a valid 200 to an issue that expected `revision`, otherwise nothing. The 64
// characters of a well-formed credential are taken out of `reply` (overwritten with "0") before
// anything parses the body. The caller wipes the rest.
std::optional<QByteArray> issuedLink(HttpReply &reply, const QString &overlay, qint64 revision);

// A valid 200 to a revoke that expected `revision`: true when it ended a link, false when there
// was nothing to end. Otherwise nothing.
std::optional<bool> revoked(const HttpReply &reply, const QString &overlay, qint64 revision);

} // namespace subathon::desktop::overlay_links
