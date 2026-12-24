// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/negotiate_client.hpp"

namespace subathon::desktop::overlay_links {

// The link of a valid 200 to an issue that expected `revision`, otherwise nothing. The 64
// characters of a well-formed credential are taken out of `reply` (overwritten with "0") before
// anything parses the body. The caller wipes the rest.
std::optional<QByteArray> issuedLink(HttpReply &reply, const QString &overlay, qint64 revision);

} // namespace subathon::desktop::overlay_links
