// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/timer_view_model.hpp"

namespace subathon::desktop::timer_json {

struct Observation {
    TimerSnapshot sample;
    std::optional<qint64> utcMs;
    QStringList reasons;
    QString revision;             // not of a plain read
    std::optional<qint64> debtMs; // only of a read with the debt
};

// What a correction became. Unconfirmed unless the answer can be trusted.
struct Correction {
    TimerViewModel::CorrectionState state = TimerViewModel::CorrectionState::Unconfirmed;
    QString message;
    qint64 main = 0, repaid = 0, added = 0, limited = 0, unapplied = 0;
};

// Each of the three reads has its own closed shape around the same observation.
std::optional<Observation> observation(const HttpReply &reply, TimerTransport::Kind kind);
// `policy` is the one that a removal was sent with.
Correction correction(const HttpReply &reply, qint64 requestedMs,
                      std::optional<TimerViewModel::RemovalPolicy> policy);
QString readError(const HttpReply &reply);
// Empty for an unconfirmed outcome. The caller retains the original intent for reconciliation.
QString commandMessage(TimerTransport::Kind kind, const HttpReply &reply);

} // namespace subathon::desktop::timer_json
