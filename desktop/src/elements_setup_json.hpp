// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/elements_setup_model.hpp"

// The answers and the one command of http-api-streamelements-setup-v1.
namespace subathon::desktop::elements_setup {

// The state of a valid 200 to a read, otherwise nothing.
std::optional<ElementsState> state(const HttpReply &reply);
// A valid 200 to a command that expected `revision`.
bool stored(const HttpReply &reply, qint64 revision);
// A refusal of the request itself: nothing was stored.
bool refused(const HttpReply &reply);
// The command's body, or empty when the token is not 1 to 2,048 bytes 0x21-0x7E. Spaces and line
// breaks around it do not count. The caller wipes the body; no other copy is left here.
QByteArray command(qint64 revision, QStringView token);

} // namespace subathon::desktop::elements_setup
