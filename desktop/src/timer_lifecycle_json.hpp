// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/timer_view_model.hpp"

namespace subathon::desktop::timer_json {

struct Observation {
    TimerSnapshot sample;
    std::optional<qint64> utcMs;
    QStringList reasons;
};

std::optional<Observation> observation(const HttpReply &reply);
QString readError(const HttpReply &reply);
// Empty for an unconfirmed outcome. The caller retains the original intent for reconciliation.
QString commandMessage(TimerTransport::Kind kind, const HttpReply &reply);

} // namespace subathon::desktop::timer_json
