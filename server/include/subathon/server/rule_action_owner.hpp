// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-008c (#1121), narrowed under #1303 (S7, S8, S9): the production ActionOwner for the
// MVP. Contract: this header plus the examples table of the #1121 PR. Binding inputs: 1026.5,
// 1026.6, 1026.14, advisor note 7682175569 (1305.3), advisor decisions 1121.1 and 1121.2, the
// server file (#1305).
//
// SCOPE. Fixed RuleDeltaAction in milliseconds (the timer) or micro_points (the milestone
// track's score). Every other payload, a calculation delta and whole_count are refused.
// The owner queues no delivery job, so it dispatches none: dispatch, senders and other
// owners' queued jobs are cut to the follow-up issue (#1326).
//
// CHECKS (1026.5, 1026.6). checks_target() is true.
//   valid_target(b): b.payload is a fixed or calculation RuleDeltaAction and
//     unit milliseconds  and target_ref == timer.timer_ref, or
//     unit micro_points  and target_ref == milestones.track_ref;
//     false for whole_count, for any other target and for every other payload (note 7682175569).
//   execution(b, _): permit for a delta whose valid_target is true, while the resolution is a
//     ServerFileConfiguration; unavailable otherwise (unresolved file, other payloads). Never
//     deny. The snapshot is not read.
//   capability(b): supported for a fixed delta in milliseconds or micro_points; unsupported for
//     whole_count and for a calculation delta; unavailable for every other payload.
//   modifiers(): empty (S9: no modifier exists in the MVP).
//   undispatched(): an engaged empty list: the owner's jobs are known to be none.
//   dispatch(job): throws std::logic_error; the host stops (I1026-EXC). It is unreachable.
//
// APPLY, inside the unit's work, on the writer's owner thread; it writes nothing itself.
// The first apply() after begin_unit() reads the application head and asks the clock once:
//   no head (before the first Start)                         -> hold
//   head.configuration_ref != the file's R (1305.2 D11)      -> hold
//   clock answers nullopt                                    -> hold
// Then, on the advanced state carried from earlier accepted deltas of the same unit:
//   timer Finished at the cut                                -> refusal "timer_finished"
//   a pause reason active at the cut (spec l.167)            -> hold
//   payload not a fixed ms/micro_points delta                -> refusal "rule_action_unavailable"
//   requested = core::round_effect_units(the fixed decimal)  (half to even, int64 checked)
//   milliseconds, requested < 0                              -> refusal
//   "signed_timer_delta_unavailable" milliseconds, requested >= 0: core::plan_time_addition({main,
//   debt}, {effect_ref, requested},
//     timer.maximum_main_ms), then core::apply_applicable_time_credit. Effect role
//     time_addition, components main_delta = main_added, debt_delta = -debt_repaid,
//     cap_limited_time = cap_limited. Observation RuleEffectObservation{effect_ref,
//     RuleTimeObservation{requested, main_added, -debt_repaid, cap_limited, main_after}}.
//   micro_points: the balance {score, track_ref} must exist (else hold); units += requested.
//     Effect role direct, component score = requested, target track_ref. Observation
//     RuleEffectObservation{effect_ref, RuleQuantityObservation{"micro_points",
//     the fixed decimal as a rational, requested/1}}.
//   any int64 overflow                                       -> hold
// A hold is RulePassFailure::numeric_hold: the unit rolls back, and the host gives it the
// writer-rollback path (advisor 1121.2): one automatic retry, then automatic_attempts_stopped,
// released by Resume; no credit is lost and none is applied twice.
// A refusal stops that rule at its position (handler_refusal); the pass still commits.
// effect_ref = key.action_ref + "#" + the request ordinal. Each accepted delta appends one
// RequestedEffect {action_ref, action_version_ref, rule_ref, target_ref, unit,
// requires_historical_valuation false, exact, requested, "fixed", reversal_behavior_ref
// "rule-chain.no-reversal.v1"} and one ApplicationEffect with the same ordinal.
// SqliteWorkFailure and std::bad_alloc propagate unchanged.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/server_file_configuration.hpp>
#include <vector>

namespace subathon::server {

// The unit's cut: the head advanced by the live clock (the production answer is #836's,
// composed by #1306). nullopt: the clock cannot answer. Reads only; writes nothing.
struct RuleCreditCut {
    ApplicationStateSnapshot advanced; // The head, its timer advanced to the cut.
    std::string advance_explanation;
    std::vector<core::TimerTransition> transitions;
    bool paused = false; // A pause reason is active at the cut.
};
class RuleCreditClock {
  public:
    virtual ~RuleCreditClock() = default;
    [[nodiscard]] virtual std::optional<RuleCreditCut>
    advance(const SqliteWorkSession &, const ApplicationStateSnapshot &head) = 0;
};

// The resolution and the clock must outlive the owner. One owner per host.
class ServerFileRuleActions final : public rule_chain_state::ActionOwner {
  public:
    ServerFileRuleActions(const ServerFileResolution &, RuleCreditClock &);
    ~ServerFileRuleActions() override;
    core::RuleOwnerResult apply(const SqliteWorkSession &,
                                const rule_chain_state::ActionRequest &) override;
    std::vector<std::string> modifiers(const SqliteWorkSession &) override;
    void dispatch(const std::string &job_ref) override;
    std::optional<std::vector<rule_chain_state::UndispatchedJob>>
    undispatched(const SqliteWorkSession &) override;
    core::RuleGate execution(const core::RuleBoundAction &, std::string_view) override;
    bool checks_target() const override;
    bool valid_target(const core::RuleBoundAction &) override;
    core::RuleCapability capability(const core::RuleBoundAction &) override;
    void begin_unit(const SqliteWorkSession &) override;
    rule_chain_state::UnitEffects unit_effects(const SqliteWorkSession &) override;

  private:
    struct Ledger;
    const ServerFileResolution &resolution_;
    RuleCreditClock &clock_;
    std::unique_ptr<Ledger> ledger_;
};

} // namespace subathon::server
