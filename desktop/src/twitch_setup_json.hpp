// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/twitch_setup_model.hpp"

// The state and the application command of http-api-twitch-setup-v1.
namespace subathon::desktop::twitch_setup {

// The state of a valid 200 to a read, otherwise nothing. No copy of an attempt's address is left
// here; the caller wipes the body.
std::optional<TwitchState> state(const HttpReply &reply);
// The command's body, or empty when a text is not 1 to 256 bytes of UTF-8. Spaces and line breaks
// around it do not count. The caller wipes the body; no other copy is left here.
QByteArray command(qint64 revision, QStringView id, QStringView secret);

} // namespace subathon::desktop::twitch_setup
