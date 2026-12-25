// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/twitch_setup_model.hpp"

// The state and the three commands of http-api-twitch-setup-v1.
namespace subathon::desktop::twitch_setup {

// The state of a valid 200 to a read, otherwise nothing. `address`, empty before, gets Twitch's
// address of an attempt that has one, unshared. No other copy of it is left here; the caller wipes
// the body.
std::optional<TwitchState> state(const HttpReply &reply, QString &address);
// The command's body, or empty when a text is not 1 to 256 bytes of UTF-8. Spaces and line breaks
// around it do not count. The caller wipes the body; no other copy is left here.
QByteArray command(qint64 revision, QStringView id, QStringView secret);
QByteArray startCommand(qint64 revision, bool replace);
// The same for the pasted address, which is 1 to 2,048 bytes with a "?".
QByteArray finishCommand(qint64 revision, QStringView address);

} // namespace subathon::desktop::twitch_setup
