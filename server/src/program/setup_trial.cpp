// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_trial.hpp"
#include "public_reply.hpp"
#include <QByteArray>
#include <algorithm>
#include <functional>

namespace subathon::server::program::setup {
namespace {
using namespace core;
namespace sim = rule_simulator;
using Reply = api_negotiation::Reply;

Reply ok(std::string body) {
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}

constexpr auto not_covered =
    R"(,"not_covered":["other_events","live_state","permissions","milestones","providers"]})";

// The reply for a run (null: the rules were refused before it) with a reason and no number, or
// without a reason and with the five members of its totals.
using View = std::function<Reply(const sim::SimulationResult *run, const char *reason,
                                 const std::string &totals)>;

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

// What the rules see of a sample beside its provider: only what such an event has for certain.
struct Event {
    RuleTriggerKind trigger;
    std::vector<RuleCapturedFact> facts;
    std::optional<ReceiptMoney> money{};
};
Event event_of(const Sample &sample, const std::string &currency) {
    using enum Sample::Kind;
    const RuleText tier{RuleTextField::subscription_tier, sample.tier};
    if (sample.kind == cheer)
        return {RuleTriggerKind::cheer, {RuleCount{RuleCountField::bits, sample.count}}};
    if (sample.kind == gift_bundle)
        return {RuleTriggerKind::gift_bundle,
                {tier, RuleCount{RuleCountField::gift_count, sample.count}}};
    if (sample.kind != tip)
        return {RuleTriggerKind::subscription,
                {tier, RuleText{RuleTextField::subscription_classification,
                                sample.kind == new_subscription ? "new" : "resub"}}};
    const ReceiptMoney money{sample.amount, currency};
    return {RuleTriggerKind::payment_received,
            {RuleText{RuleTextField::payment_kind, "tip"}, PaymentEvidence::confirmed,
             RuleMoney{RuleMoneyField::source_amount, money}},
            money};
}

sim::Scenario scenario(const ServerFileTimer &timer, const RuleConfiguration &rules, Event source) {
    sim::ScenarioInputs input{};
    auto &state = input.initial;
    state.timer_config = timer.config;
    state.timer_config.hard_end_utc_ms.reset();
    state.timer = {TimerLifecycle::Active, CountdownPhase::Main, timer.initial_main_ms,
                   timer.config.grace_duration_ms, false};
    state.main_cap_ms = timer.maximum_main_ms;
    state.state_revision = "initial";

    // Synthetic receipt and author references identify simulator records only.
    // Conditions see exactly the facts in the capture below.
    const std::string provider = source.money ? "streamelements" : "twitch";
    source.facts.push_back(RuleText{RuleTextField::provider, provider});
    // Every kind has the name of the Bits: its length counts in `trial_limits`.
    rule_chain::RootBinding root{{{"trial", "cheer"}, "cheer", {}, "capture", {}}, "event"};
    input.roots.push_back({root, rule_chain::VerifiedNew{"admission"}});
    PlanEvent event{"cheer",
                    {},
                    "cheer",
                    ReceiptId{1},
                    {{provider, "trial"}, "synthetic", "cheer"},
                    {"cheer", 1, {}, {}, {}, source.money, {}, {}},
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
        // No rates, modifiers or quote times.
        {root.event,
         rules,
         source.trigger,
         std::move(event),
         std::move(confirmed),
         {PlanValuationState::not_applicable, {}, {}},
         std::move(source.facts),
         std::vector<std::string>(rules.data().rules.size(), "trial"),
         {},
         {},
         {},
         {},
         {}});
    if (const auto &money = source.money) {
        // It is in the currency of the file already, so it converts to itself.
        auto &capture = input.captures.back();
        capture.eligibility.conditions.valuation = {true, money, "trial", false};
        capture.valuation = {
            PlanValuationState::resolved,
            HistoricalValuation{"trial", *money, money->currency, "1", {}, "trial", {}, {}, {}, {}},
            {}};
    }
    input.turns.push_back(
        {"turn", {}, sim::EventTurn{root.event, RuleCompletion::committed, {}, {}, {}, {}}});
    return {"trial", 1, sim::Hypothetical{"capture", std::move(input)}};
}

Reply project(const sim::SimulationResult &run, std::int64_t initial, const View &view) {
    const auto refusal = [&](const char *reason) { return view(&run, reason, {}); };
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
    std::string body = R"("matched_rules":")" + std::to_string(turn.selection->selected.size());
    body += R"(","main_delta_ms":")" + std::to_string(after - initial);
    body += R"(","main_after_ms":")" + std::to_string(after);
    body +=
        R"(","score_delta_micro_points":")" + std::to_string(run.final_state.score_micro_points);
    body += R"(","limited":)";
    body += limited ? "true" : "false";
    return view(&run, nullptr, body);
}

Reply simulate(const ServerFileConfiguration &file, const Sample &sample, const sim::Limits &limits,
               const View &view) {
    const auto refusal = [&](const char *reason) { return view(nullptr, reason, {}); };
    auto failure = public_reply::failure(503, "unavailable");
    try {
        auto copy = file.rules.data();
        if (!map_targets(copy, file))
            return refusal("unsupported_rule");
        auto input = scenario(file.timer, validate_rule_configuration(copy),
                              event_of(sample, file.currency));
        return project(rule_simulator::inspect_simulation(input, limits),
                       file.timer.initial_main_ms, view);
    } catch (const RuleDefinitionFailure &error) {
        return refusal(error.code() == RuleDefinitionError::resource_limit ? "limit_reached"
                                                                           : "unsupported_rule");
    } catch (...) {
        return failure;
    }
}

// The members of the request, before the totals. None needs an escape.
std::string echo(const Sample &sample, const std::string &currency) {
    using enum Sample::Kind;
    const auto count = std::to_string(sample.count);
    if (sample.kind == cheer)
        return R"("bits":")" + count + R"(",)";
    if (sample.kind == tip)
        return R"("kind":"tip","amount":")" + sample.amount + R"(","reporting_currency":")" +
               currency + R"(",)";
    const auto tier = R"("tier":")" + sample.tier + R"(",)";
    if (sample.kind == gift_bundle)
        return R"("kind":"gift_bundle",)" + tier + R"("gift_count":")" + count + R"(",)";
    return (sample.kind == new_subscription ? R"("kind":"new_subscription",)"
                                            : R"("kind":"reported_resub",)") +
           tier;
}

std::string opaque(const std::string &ref) {
    return '"' + QByteArray::fromStdString(ref).toHex().toStdString() + '"';
}

// The core function that books the score rounds it here too.
std::int64_t units(const PermissionRational &exact) {
    using boost::multiprecision::cpp_int;
    return round_effect_units(Exact{cpp_int{exact.numerator}, cpp_int{exact.denominator}});
}

// An accepted action of a run without a reason.
std::string encode(const sim::ActionTrace &action) {
    const auto &change = std::get<RuleEffectObservation>(*action.accepted).change;
    const auto *time = std::get_if<RuleTimeObservation>(&change);
    const auto *points = time ? nullptr : &std::get<RuleQuantityObservation>(change);
    return R"({"action_ref":)" + opaque(action.intent.key.action_ref) + R"(,"unit":")" +
           (time ? "milliseconds" : "micro_points") + R"(","requested":")" +
           std::to_string(time ? time->requested_ms : units(points->requested)) +
           R"(","applied":")" +
           std::to_string(time ? time->main_change_ms : units(points->actual)) + R"(","limited":)" +
           (time && time->cap_loss_ms > 0 ? "true}" : "false}");
}

// `rules` and `priority_ties` (http-api-setup-rules-v1.md §5), both in the order of the file.
std::string encode(const std::vector<RuleDefinition> &rules, const sim::TurnTrace &turn,
                   bool effects) {
    // In the order of RuleSelectionDisposition.
    constexpr const char *names[]{"selected",          "disabled", "condition_no_match",
                                  "condition_unknown", "excluded", "exclusive_group"};
    const auto &selection = turn.selection->selection;
    std::string out = "[";
    // A text over the limit stays unfinished: it never leaves the server, because `try_rules`
    // compares the size of the body and answers 503.
    const auto over = [&] { return out.size() > maximum_body_bytes; };
    for (std::size_t i = 0; i < rules.size(); ++i) {
        const auto &rule = rules[i];
        const auto &[decision, blocker] = selection.decisions[i];
        out += (i ? R"(,{"rule_ref":)" : R"({"rule_ref":)") + opaque(rule.rule_ref) +
               R"(,"decision":")" + names[std::size_t(decision)] + R"(","blocked_by":)" +
               (blocker ? opaque(rules[*blocker].rule_ref) : "null") + R"(,"actions":[)";
        const bool shown = effects && decision == RuleSelectionDisposition::selected;
        for (std::size_t j = 0; shown && j < rule.actions.size() && !over(); ++j) {
            // The trace has the actions by rank, so each is found by its key.
            const auto &action = rule.actions[j];
            const RuleActionKey key{rule.rule_ref, rule.version_ref, action.action_ref,
                                    action.version_ref, j};
            const auto trace = std::ranges::find_if(
                turn.actions, [&](const auto &row) { return row.intent.key == key; });
            out += (j ? "," : "") + encode(*trace);
        }
        if (over())
            return out;
        out += "]}";
    }
    out += R"(],"priority_ties":[)";
    for (const auto &tie : selection.priority_ties) {
        out += out.back() == '[' ? "[" : ",[";
        for (const auto rule : tie.rule_indices) {
            out += (out.back() == '[' ? "" : ",") + opaque(rules[rule].rule_ref);
            if (over())
                return out;
        }
        out += ']';
    }
    return out + ']';
}
} // namespace

api_negotiation::Reply trial(const ServerFileConfiguration &file, std::uint32_t bits,
                             const rule_simulator::Limits &limits) {
    return trial(file, Sample{.count = bits}, limits);
}

api_negotiation::Reply trial(const ServerFileConfiguration &file, const Sample &sample,
                             const rule_simulator::Limits &limits) {
    return simulate(file, sample, limits, [&](auto, const char *reason, const auto &totals) {
        if (reason)
            return ok(R"({"simulated":true,"disposition":"not_simulated","reason":")" +
                      std::string(reason) + R"("})");
        return ok(R"({"simulated":true,)" + echo(sample, file.currency) + totals + not_covered);
    });
}

api_negotiation::Reply try_rules(const ServerFileConfiguration &file, std::uint32_t bits,
                                 const rule_simulator::Limits &limits) {
    const Sample sample{.count = bits};
    return simulate(file, sample, limits, [&](auto run, const char *reason, const auto &totals) {
        const bool selected = run && !run->trace.empty() && run->trace.front().selection;
        auto body = R"({"simulated":true,"bits":")" + std::to_string(bits) +
                    R"(","configuration_ref":)" + opaque(file.configuration_ref) + R"(,"reason":)" +
                    (reason ? '"' + std::string(reason) + '"' : "null") + R"(,"totals":)" +
                    (reason ? "null" : '{' + totals + '}') + R"(,"rules":)" +
                    (selected ? encode(file.rules.data().rules, run->trace.front(), !reason)
                              : R"(null,"priority_ties":[])") +
                    not_covered;
        return body.size() > maximum_body_bytes ? public_reply::failure(503, "unavailable")
                                                : ok(std::move(body));
    });
}
} // namespace subathon::server::program::setup
