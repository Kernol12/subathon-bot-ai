// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/elements_setup_model.hpp"

// The answers and the commands of http-api-streamelements-setup-v1.
namespace subathon::desktop::elements_setup {

// The state of a valid 200 to a read, otherwise nothing.
std::optional<ElementsState> state(const HttpReply &reply);

// What a command answers, with exactly the members of its state: `state` is pending, accepted or
// stored, and `endId` the message for every other one. Both are empty when it is anything else,
// also with an ID that contains the token. An empty `current` is one that is unknown.
struct Result {
    QString state;
    QString endId;
    QByteArray handle;
    QString channel;
    QString current;
    qint64 revision = 0;
};
Result result(const HttpReply &reply, const QByteArray &token);

// The bytes of a token, or none when they are not 1 to 2,048 from 0x21 to 0x7E. Spaces and line
// breaks around it do not count. The caller wipes them; no other copy is left here.
QByteArray token(QStringView typed);
// The body that begins a check, or with a channel its save. The caller wipes it.
QByteArray begin(const QByteArray &token, const QString &channel, qint64 revision);
// The body for a check that has begun: `member` is "check_id" to read it and "cancel" to end it.
QByteArray follow(const char *member, const QByteArray &handle);

} // namespace subathon::desktop::elements_setup
