// SPDX-License-Identifier: GPL-3.0-or-later
// #1588 part C: the private record of one manual time correction. Contract:
// docs/contracts/sqlite-timer-adjustments-v1.md, revision 2. Everything runs on the caller's
// session. Each correction that these functions return is proved from its own root and both
// states. Stored data that contradicts itself ends the work, never as a new correction.
#pragma once
#include "live_clock_store.hpp"

#include <subathon/core/timer_editorial_commands.hpp>

namespace subathon::server::program::adjustment {
inline constexpr auto state_purpose = "timer-adjust-state";

// The clock and the settings in force, with which every record has to agree.
struct Bound {
    std::string installation, timer, lineage;
    detail::LiveConfig config;
    std::optional<std::int64_t> cap;
};
struct Command {
    std::string actor, operation, revision; // the revision that the client expects
    std::optional<std::string> reason;
    core::TimerSignedDelta delta;
};
// The accepted result with its command, both timers, the batches and the six numbers.
struct Correction {
    qint64 root{0}; // the revision of its clock root
    core::TimerEditorialProposalData data;
};

[[nodiscard]] std::uint8_t pause_mask(const core::PauseReasons &reasons);
// The correction revision of these facts. `root` is that of the latest correction, or 0. Part D
// issues it with this function too.
[[nodiscard]] std::string revision(const Bound &bound, const core::TimerState &timer,
                                   std::uint8_t mask, qint64 root);
[[nodiscard]] ApplicationOperationKey key(const Bound &bound, const std::string &actor,
                                          const std::string &operation);
// The core's result over the committed state and the clock's steps. An accepted one is exact.
[[nodiscard]] core::TimerEditorialProposalData
project(const Bound &bound, const Command &command, std::uint64_t permission,
        const core::TimerState &timer, std::int64_t debt,
        const std::vector<core::TimerClockStep> &steps);
[[nodiscard]] std::int64_t actual(const core::TimerEditorialAdjustment &adjustment);

[[nodiscard]] std::optional<Correction> find(const SqliteWorkSession &session, const Bound &bound,
                                             const std::string &actor,
                                             const std::string &operation);
// Also refuses when a correction root of this timer lies above the latest record, or above none.
[[nodiscard]] std::optional<Correction> latest(const SqliteWorkSession &session,
                                               const Bound &bound);
// After LiveClockStore::stage has written root `correction.root` in the same work. Reads it back.
void insert(const SqliteWorkSession &session, const Bound &bound, const Correction &correction);
} // namespace subathon::server::program::adjustment
