// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #318 STORAGE-003, gate G834-1: the Start checkpoint stage, the production caller of
// stage_clock_checkpoint_initial (sqlite_clock_checkpoint.hpp:48-55). It turns an admitted
// Start (#1297, subathon/server/timer_command_authority.hpp:73-82) and the live clock's Start
// observation (#1328, live_clock.hpp:79-83) into W1's head, slot and root, and stages them in
// the caller's writer work. Contract = this header + rows ST1-ST11 of
// tests/qt/storage_836/EXAMPLES.md. Core is unchanged; no new SQL beyond W1's own.
//
// Order inside #1306's one Start work (live_clock.hpp:98-99): LiveClock::issue_start() ->
// admit_timer_start -> stage_timer_start -> COMMIT acknowledged -> LiveClock::started().
// It commits nothing. The live clock adopts the head only because the SAS1 observation ref
// and the slot clock lineage are the ones issue_start() journaled (live_clock.cpp:287).
#include "live_clock.hpp"
#include "sqlite_clock_checkpoint.hpp"

#include <subathon/server/timer_command_authority.hpp>

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace subathon::server::detail {

// Spec l.198: one-second default checkpoints. A configurable interval is cut to #1329.
inline constexpr std::int64_t default_checkpoint_cadence_ms = 1000;

struct TimerStartStage {
    AdmittedTimerStart admitted;      // #1297; its observed_utc_ms is the Start instant
    LiveStartObservation observation; // #1328 issue_start(); utc_ms must equal the above (D3)
    RetainedDocument configuration;   // TimerStartFacts::configuration, key = admitted's ref
    std::string policy_revision_ref;  // the ref the composed policy resolver binds (D5)
    std::vector<ApplicationBalance> balances; // initial balances (#1121 F3); may be empty
};

// What W1 receives, all derived here (no caller bytes):
//   head token  = generated_ref(admitted.operation, "timer-start")   (clock_head_move_p.hpp:125)
//   SAS1        = configuration admitted.configuration_ref, no basis, clock lineage
//                 observation.clock_lineage, observation observation.observation_ref, UTC
//                 observation.utc_ms, no segments, policy policy_revision_ref,
//                 admitted.timer_state, debt 0, balances
//   snapshot    = {token, {state v1, SAS1}, configuration_ref, timer_state, 0, balances}
//   slot        = form 0: installation, timer, lineage (the TIMER lineage, admitted.lineage),
//                 policy_revision_ref, observation_ref, clock_lineage, provenance
//                 "timer-start"; UTC 0, elapsed 0, qualified, no pause (W1's frozen form,
//                 sqlite_application_bundle.cpp:28-50)
//   root        = clock_root_document(operation, token, token, 0, 0, 1, 1) (same file :53-55)
//   checkpoint  = {installation, timer, lineage, operation, default_checkpoint_cadence_ms,
//                  ledger revision 0, slot, root}
// D7: the slot's provenance "timer-start" and its policy_revision have no shipped reader
// (keyed_recovery_store.cpp:686-687 and :726-727 only encode and decode them). They are
// recorded bytes, not a capability.
enum class TimerStartStageResult : std::uint8_t {
    staged = 0,               // W1 inserted: head, slot S(1,1), root (1,0), configuration
    invalid_input = 1,        // before any SQL: a ref empty or over 4,096 bytes; the
                              // configuration key is not {configuration, admitted ref}; the
                              // timer state is not Active/Main/not awaiting with Main > 0
                              // (never a Ready head, R836-N3)
    observation_mismatch = 2, // before any SQL: admitted.observed_utc_ms != observation.utc_ms
    already_started = 3,      // W1 answered already_present or conflict; nothing written
    store_refused = 4,        // W1 answered invalid_statement: a routed head 23-25 whose W1
                              // relations are not empty (ruling 1296.2; STOP S1), or any
                              // other head than 22-25; nothing written
};
// Every other WorkError of W1, and SqliteWorkFailure, propagate unchanged; the caller's work
// then rolls back. A result other than `staged` leaves the caller's work without a write.
[[nodiscard]] std::variant<TimerStartStageResult, WorkError>
stage_timer_start(const SqliteWorkSession &session, const TimerStartStage &stage);

} // namespace subathon::server::detail
