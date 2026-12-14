// SPDX-License-Identifier: GPL-3.0-or-later
#include "clock_start_checkpoint.hpp"

#include "clock_head_move_p.hpp"
#include "keyed_recovery_store.hpp"
#include "sqlite_clock_follow_p.hpp"

#include <string_view>

namespace subathon::server {
namespace {
using Result = detail::TimerStartStageResult;
namespace head = detail::clock_head;

bool valid_ref(std::string_view ref) { return !ref.empty() && ref.size() <= 4096; }

// A first Start's timer: Active, Main, not awaiting, Main > 0 (never a Ready head, R836-N3).
bool startable(const core::TimerState &t) {
    return t.lifecycle == core::TimerLifecycle::Active && t.phase == core::CountdownPhase::Main &&
           !t.awaiting_confirmation && t.main_remaining_ms > 0;
}

} // namespace

std::variant<detail::TimerStartStageResult, WorkError>
detail::stage_timer_start(const SqliteWorkSession &session, const TimerStartStage &stage) {
    const auto &admitted = stage.admitted;
    const auto &observation = stage.observation;
    // Before any SQL: every ref, the configuration key and the timer, then the one Start
    // instant (D3).
    for (const auto *ref : {&admitted.installation, &admitted.timer, &admitted.lineage,
                            &admitted.operation.operation_scope, &admitted.operation.operation_ref,
                            &admitted.configuration_ref, &observation.observation_ref,
                            &observation.clock_lineage, &stage.policy_revision_ref})
        if (!valid_ref(*ref))
            return Result::invalid_input;
    if (stage.configuration.key !=
            RetainedKey{RetainedKind::configuration, admitted.configuration_ref} ||
        !startable(admitted.timer_state))
        return Result::invalid_input;
    if (admitted.observed_utc_ms != observation.utc_ms)
        return Result::observation_mismatch;

    // The head: its token (D6) and SAS1 with the clock's lineage and observation (D4, D5).
    const auto token = head::generated_ref(admitted.operation, "timer-start");
    ApplicationClockObservation clock;
    clock.clock_lineage_ref = observation.clock_lineage;
    clock.observation_ref = observation.observation_ref;
    clock.configuration_ref = admitted.configuration_ref;
    clock.policy_revision_ref = stage.policy_revision_ref;
    clock.observed_utc_ms = observation.utc_ms;
    const head::Sas1 sas1{admitted.configuration_ref,
                          std::nullopt,
                          clock,
                          stage.policy_revision_ref,
                          admitted.timer_state,
                          0,
                          stage.balances};
    const ApplicationStateSnapshot snapshot{
        token,
        {std::string(head::state_format), head::encode_sas1(sas1)},
        admitted.configuration_ref,
        admitted.timer_state,
        0,
        stage.balances};

    // The slot binds the timer lineage (D4) and records provenance and policy ref (D7) in W1's
    // frozen form 0; the root echoes the token.
    KeyedSlotDocument slot;
    slot.installation = admitted.installation;
    slot.timer = admitted.timer;
    slot.lineage = admitted.lineage;
    slot.policy_revision = stage.policy_revision_ref;
    slot.observation = observation.observation_ref;
    slot.clock_lineage = observation.clock_lineage;
    slot.provenance = "timer-start";
    slot.utc_ms = 0;
    slot.elapsed_ms = 0;
    slot.qualified = true;
    const auto token_bytes = QByteArray::fromStdString(token);
    const ClockInitialCheckpoint checkpoint{
        QByteArray::fromStdString(admitted.installation),
        QByteArray::fromStdString(admitted.timer),
        QByteArray::fromStdString(admitted.lineage),
        admitted.operation,
        default_checkpoint_cadence_ms,
        0,
        encode_keyed_slot(slot),
        bundle_access::clock_root_document(admitted.operation, token_bytes, token_bytes, 0, 0, 1,
                                           1)};

    const auto staged =
        stage_clock_checkpoint_initial(session, stage.configuration, snapshot, checkpoint);
    if (const auto *error = std::get_if<WorkError>(&staged)) {
        if (*error == WorkError::invalid_statement)
            return Result::store_refused;
        return *error;
    }
    return std::get<SqliteBundleInitialDisposition>(staged) ==
                   SqliteBundleInitialDisposition::inserted
               ? Result::staged
               : Result::already_started;
}

} // namespace subathon::server
