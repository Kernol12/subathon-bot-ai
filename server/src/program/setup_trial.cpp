// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_trial.hpp"
#include "public_reply.hpp"
#include <algorithm>

namespace subathon::server::program::setup {
namespace {
using namespace core;
namespace sim = rule_simulator;
using Reply = api_negotiation::Reply;

Reply ok(std::string body) {
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}

Reply refusal(const char *reason) {
    return ok(std::string{R"({"simulated":true,"disposition":"not_simulated","reason":")"} +
              reason + R"("})");
}

bool map_targets(RuleConfigurationInput &copy, const ServerFileConfiguration &file) {
    for (auto &rule : copy.rules) {
        for (auto &action : rule.actions) {
            auto *delta = std::get_if<RuleDeltaAction>(&action.payload);
            if (!delta || !std::holds_alternative<RuleFixedDelta>(delta->delta))
                return false;
            if (delta->unit == RuleDeltaUnit::milliseconds &&
                delta->target_ref == file.timer.timer_ref)
                delta->target_ref = "Main";
            else if (delta->unit != RuleDeltaUnit::micro_points ||
                     delta->target_ref != file.milestones.track_ref)
                return false;
        }
    }
    return true;
}

sim::Scenario cheer(const ServerFileTimer &timer, const RuleConfiguration &rules,
                    std::uint32_t bits) {
    sim::ScenarioInputs input{};
    auto &state = input.initial;
    state.timer_config = timer.config;
    state.timer_config.hard_end_utc_ms.reset();
    state.timer = {TimerLifecycle::Active, CountdownPhase::Main, timer.initial_main_ms,
                   timer.config.grace_duration_ms, false};
    state.main_cap_ms = timer.maximum_main_ms;
    state.state_revision = "initial";

    // Synthetic receipt and author references identify simulator records only.
    // Conditions see exactly the two facts in the capture below.
    rule_chain::RootBinding root{{{"trial", "cheer"}, "cheer", {}, "capture", {}}, "event"};
    input.roots.push_back({root, rule_chain::VerifiedNew{"admission"}});
    PlanEvent event{"cheer",
                    {},
                    "cheer",
                    ReceiptId{1},
                    {{"twitch", "trial"}, "synthetic", "cheer"},
                    {"cheer", 1, {}, {}, {}, {}, {}, {}},
                    {0, "trial", rules.data().configuration_ref, "empty"},
                    ContributionId{1}};
    ContributionState confirmed{PaymentEvidence::confirmed,
                                {{false, {}, {}, false},
                                 ContributionReview::not_required,
                                 {EvidencePolicy::require_evidence_review, "trial", {}},
                                 ContributionApplication::not_applied,
                                 ContributionReversal::none,
                                 SettlementGate::clear,
                                 {}}};
    input.captures.push_back(
        {root.event,
         rules,
         RuleTriggerKind::cheer,
         std::move(event),
         std::move(confirmed),
         {PlanValuationState::not_applicable, {}, {}},
         {RuleCount{RuleCountField::bits, bits}, RuleText{RuleTextField::provider, "twitch"}},
         std::vector<std::string>(rules.data().rules.size(), "trial"),
         {},
         {},
         {},
         {},
         {}});
    input.turns.push_back(
        {"turn", {}, sim::EventTurn{root.event, RuleCompletion::committed, {}, {}, {}, {}}});
    return {"trial", 1, sim::Hypothetical{"capture", std::move(input)}};
}

Reply project(const sim::SimulationResult &run, std::uint32_t bits, std::int64_t initial) {
    if (run.completion == sim::Completion::resource_hold)
        return refusal("limit_reached");
    if (run.trace.size() != 1)
        return refusal("unsupported_rule");
    const auto &turn = run.trace.front();
    if (turn.pass_failure == RulePassFailure::numeric_hold || turn.retained_cutoff ||
        turn.open_refusal == rule_chain::OpenRefusal::capacity_hold ||
        turn.begin_disposition == rule_chain::BeginDisposition::capacity_hold)
        return refusal("limit_reached");
    if (turn.selection &&
        std::ranges::any_of(turn.selection->selection.decisions, [](const auto &d) {
            return d.disposition == RuleSelectionDisposition::condition_unknown;
        }))
        return refusal("missing_fact");
    if (run.completion != sim::Completion::complete || !turn.selection || turn.open_refusal ||
        turn.pass_failure || !turn.publication || !turn.publication->pass ||
        turn.completion != RuleCompletion::committed)
        return refusal("unsupported_rule");

    // Completion alone allows a refused action and a published prefix.
    bool limited = false;
    for (const auto &action : turn.actions) {
        if (action.stop || !action.accepted)
            return refusal("unsupported_rule");
        const auto *effect = std::get_if<RuleEffectObservation>(&*action.accepted);
        if (!effect)
            return refusal("unsupported_rule");
        if (const auto *time = std::get_if<RuleTimeObservation>(&effect->change))
            limited |= time->cap_loss_ms > 0;
    }
    const auto after = run.final_state.timer.main_remaining_ms;
    std::string body = R"({"simulated":true,"bits":")" + std::to_string(bits);
    body += R"(","matched_rules":")" + std::to_string(turn.selection->selected.size());
    body += R"(","main_delta_ms":")" + std::to_string(after - initial);
    body += R"(","main_after_ms":")" + std::to_string(after);
    body +=
        R"(","score_delta_micro_points":")" + std::to_string(run.final_state.score_micro_points);
    body += R"(","limited":)";
    body += limited ? "true" : "false";
    body +=
        R"(,"not_covered":["other_events","live_state","permissions","milestones","providers"]})";
    return ok(std::move(body));
}
} // namespace

api_negotiation::Reply trial(const ServerFileConfiguration &file, std::uint32_t bits,
                             const rule_simulator::Limits &limits) {
    auto failure = public_reply::failure(503, "unavailable");
    try {
        auto copy = file.rules.data();
        if (!map_targets(copy, file))
            return refusal("unsupported_rule");
        auto scenario = cheer(file.timer, validate_rule_configuration(copy), bits);
        return project(rule_simulator::inspect_simulation(scenario, limits), bits,
                       file.timer.initial_main_ms);
    } catch (const RuleDefinitionFailure &error) {
        return refusal(error.code() == RuleDefinitionError::resource_limit ? "limit_reached"
                                                                           : "unsupported_rule");
    } catch (const std::bad_alloc &) {
        return failure;
    }
}

api_negotiation::Reply try_rules(const ServerFileConfiguration &, std::uint32_t,
                                 const rule_simulator::Limits &) {
    return public_reply::failure(503, "unavailable"); // #1730: not built yet
}
} // namespace subathon::server::program::setup
