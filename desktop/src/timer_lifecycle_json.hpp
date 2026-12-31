// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/timer_view_model.hpp"

namespace subathon::desktop::timer_json {

struct Observation {
    TimerSnapshot sample;
    std::optional<qint64> utcMs;
    QStringList reasons;
    QString revision; // only of an adjustment read
};

// What a correction became. Unconfirmed unless the answer can be trusted.
struct Correction {
    TimerViewModel::CorrectionState state = TimerViewModel::CorrectionState::Unconfirmed;
    QString message;
    qint64 main = 0, repaid = 0, added = 0, limited = 0, unapplied = 0;
};

// The adjustment read has the same observation next to its revision.
std::optional<Observation> observation(const HttpReply &reply, bool adjustment);
// `policy` is the one that a removal was sent with.
Correction correction(const HttpReply &reply, qint64 requestedMs,
                      std::optional<TimerViewModel::RemovalPolicy> policy);
QString readError(const HttpReply &reply);
// Empty for an unconfirmed outcome. The caller retains the original intent for reconciliation.
QString commandMessage(TimerTransport::Kind kind, const HttpReply &reply);

} // namespace subathon::desktop::timer_json
