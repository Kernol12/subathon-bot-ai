// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1877: what the owner sees and decides on a restored copy that waits
// (docs/contracts/storage-007-restore-v1.md §8). Both calls run on the Qt owner thread, each in one
// transaction on the idle writer that the restricted activation lent. In it they check the policy
// pin, the session, the account and the ownership. The time is the one of the session clock.
#include "program.hpp"

#include <subathon/core/pause_policy.hpp>
#include <subathon/server/session_resolution.hpp>

namespace subathon::server::program::restore_review {
// conflict and unknown come only from proceed. After unknown the server stops, and the next start
// finds the decision or the wait.
enum class Failure { unauthorized, denied, conflict, unavailable, unknown };

struct Timer {
    core::TimerState state; // With the saved heartbeat. Nothing of the wait counts.
    core::PauseReasons pauses;
    std::int64_t saved_utc_ms{}; // Of the heartbeat if there is one, otherwise of the head.
    std::optional<std::int64_t> hard_end_utc_ms;
    bool hard_end_reached{};
};
struct Review {
    bool continued{};
    std::int64_t restored_utc_ms{};
    std::optional<Timer> timer; // Absent before the first Start.
    QByteArray revision;        // 32 bytes over all of this, R and the head.
};
struct Ports {
    const Program::Waiting &copy;
    CurrentSessionClock &clock;
    std::function<bool()> current; // the policy pin
};
// It writes nothing.
[[nodiscard]] std::variant<Failure, Review> read(const Ports &, const SessionLookupRequest &);
// Records the decision for the revision that the owner has seen. Absent: the copy is continued, by
// this call or an earlier one. An earlier one leaves nothing to write or to compare.
[[nodiscard]] std::optional<Failure> proceed(const Ports &, const SessionLookupRequest &,
                                             const QByteArray &expected);
} // namespace subathon::server::program::restore_review
