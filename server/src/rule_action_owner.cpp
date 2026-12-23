// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-008c (#1121): the server file's rule-delta owner. The contract is the header.
// #1336: unit_effects() rebuilds the after-state's SAS1 with #836's codec (clock_head_move_p).
#include "clock_head_move_p.hpp"

#include <limits>
#include <stdexcept>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/core/time_debt.hpp>
#include <subathon/core/timer_lifecycle.hpp>
#include <subathon/server/rule_action_owner.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

namespace subathon::server {
namespace {
namespace clock_head = detail::clock_head;
using rule_chain_state::ActionRequest;
using rule_chain_state::UnitEffects;

constexpr auto finished_reason = "timer_finished";
constexpr auto unavailable_reason = "rule_action_unavailable";
constexpr auto signed_reason = "signed_timer_delta_unavailable";
constexpr auto explanation = "fixed";
constexpr auto no_reversal = "rule-chain.no-reversal.v1";

// The fixed delta of a bound payload, or nullptr.
const core::RuleFixedDelta *fixed_delta(const core::RuleActionPayload &payload,
                                        const core::RuleDeltaAction **delta = nullptr) {
    const auto *d = std::get_if<core::RuleDeltaAction>(&payload);
    if (delta)
        *delta = d;
    return d ? std::get_if<core::RuleFixedDelta>(&d->delta) : nullptr;
}

// The decimal as an exact rational, spelled as the host's bind() spells the amount.
core::PermissionRational rational(const std::string &decimal) {
    std::string digits, sign;
    std::size_t scale = 0;
    bool fraction = false;
    for (const char c : decimal) {
        if (c == '-' && digits.empty() && sign.empty())
            sign = "-";
        else if (c == '.' && !fraction)
            fraction = true;
        else {
            digits += c;
            if (fraction)
                ++scale;
        }
    }
    const auto first = digits.find_first_not_of('0');
    digits = first == std::string::npos ? "0" : digits.substr(first);
    return {digits == "0" ? digits : sign + digits, "1" + std::string(scale, '0')};
}

// A credit that is not representable in int64: the hold of the header.
struct Overflow {};
std::int64_t checked_add(std::int64_t a, std::int64_t b) {
    std::int64_t sum = 0;
    if (__builtin_add_overflow(a, b, &sum))
        throw Overflow{};
    return sum;
}
} // namespace

// One unit's state, from begin_unit() to unit_effects().
struct ServerFileRuleActions::Ledger {
    bool started = false; // The head was read and the clock asked.
    bool reviewed = false;
    std::string base_token;
    RuleCreditCut cut;
    ApplicationStateSnapshot running; // The cut plus every accepted delta so far.
    std::vector<core::RequestedEffect> requests;
    std::vector<ApplicationEffect> effects;

    // The unit's first step, shared by apply() and unit_effects(): read the head and ask the
    // clock once. no_head: no head, or one under another configuration (the clock is not
    // asked); no_cut: the clock answered nullopt. Once started, it does nothing.
    enum class Start { started, no_head, no_cut };
    Start start(const SqliteWorkSession &session, const ServerFileConfiguration &file,
                RuleCreditClock &clock) {
        if (started)
            return Start::started;
        const auto head = SqliteApplicationBundleStore(session).read_state();
        if (!head || head->configuration_ref != file.configuration_ref)
            return Start::no_head;
        auto answered = clock.advance(session, *head);
        if (!answered)
            return Start::no_cut;
        started = true;
        base_token = head->token;
        running = answered->advanced;
        cut = std::move(*answered);
        return Start::started;
    }
};

ServerFileRuleActions::ServerFileRuleActions(const ServerFileResolution &resolution,
                                             RuleCreditClock &clock)
    : resolution_(resolution), clock_(clock), ledger_(std::make_unique<Ledger>()) {}
ServerFileRuleActions::~ServerFileRuleActions() = default;

void ServerFileRuleActions::begin_unit(const SqliteWorkSession &) {
    ledger_ = std::make_unique<Ledger>();
}

// The preview owns this ledger. No clock resampling and no change to pause state.
void ServerFileRuleActions::begin_review(const ApplicationStateSnapshot &head,
                                         const RuleCreditCut &cut) {
    ledger_->base_token = head.token;
    ledger_->running = cut.advanced;
    ledger_->cut = cut;
    ledger_->started = ledger_->reviewed = true;
}

core::RuleOwnerResult ServerFileRuleActions::apply(const SqliteWorkSession &session,
                                                   const ActionRequest &request) {
    const auto hold = core::RuleOwnerResult{core::RulePassFailure::numeric_hold};
    const auto *file = std::get_if<ServerFileConfiguration>(&resolution_);
    if (!file)
        return hold;
    auto &l = *ledger_;
    if (l.start(session, *file, clock_) != Ledger::Start::started)
        return hold;
    if (l.running.timer.lifecycle == core::TimerLifecycle::Finished)
        return core::RuleOwnerRefusal{finished_reason};
    if (l.cut.paused && !l.reviewed)
        return hold;
    const core::RuleDeltaAction *delta = nullptr;
    const auto *fixed = fixed_delta(request.payload, &delta);
    if (!fixed || delta->unit == core::RuleDeltaUnit::whole_count)
        return core::RuleOwnerRefusal{unavailable_reason};

    try {
        const auto exact = core::parse_decimal(fixed->original_decimal).value();
        const auto requested = core::round_effect_units(exact);
        const auto ordinal = std::int64_t(l.effects.size()) + 1;
        const auto effect_ref = request.key.action_ref + "#" + std::to_string(ordinal);
        ApplicationEffect effect{.request_ordinal = ordinal,
                                 .arithmetic_role = ApplicationArithmeticRole::direct,
                                 .unit = core::RequestedUnit::milliseconds,
                                 .exact_requested_units = exact,
                                 .requested_units = requested,
                                 .rounding_residual = exact - core::Exact(requested),
                                 .maximum_main_ms = std::nullopt,
                                 .deficit_policy = std::nullopt,
                                 .deficit_disposition = std::nullopt,
                                 .application_explanation = explanation,
                                 .components = {}};
        auto next = l.running;
        core::RuleEffectObservation observed{effect_ref, {}};
        if (delta->unit == core::RuleDeltaUnit::milliseconds) {
            if (requested < 0)
                return core::RuleOwnerRefusal{signed_reason};
            const auto plan =
                core::plan_time_addition({next.timer.main_remaining_ms, next.time_debt_ms},
                                         {effect_ref, requested}, file->timer.maximum_main_ms);
            next.timer = core::apply_applicable_time_credit(next.timer, plan.main_added_ms);
            next.time_debt_ms = plan.balance_after.time_debt_ms;
            effect.arithmetic_role = ApplicationArithmeticRole::time_addition;
            effect.maximum_main_ms = file->timer.maximum_main_ms;
            effect.components = {
                {ApplicationComponentKind::main_delta, plan.main_added_ms, std::nullopt},
                {ApplicationComponentKind::debt_delta, -plan.debt_repaid_ms, std::nullopt},
                {ApplicationComponentKind::cap_limited_time, plan.cap_limited_ms, std::nullopt}};
            observed.change =
                core::RuleTimeObservation{requested, plan.main_added_ms, -plan.debt_repaid_ms,
                                          plan.cap_limited_ms, next.timer.main_remaining_ms};
        } else {
            auto balance = std::ranges::find_if(next.balances, [&](const ApplicationBalance &b) {
                return b.kind == ApplicationBalanceKind::score && b.target_ref == delta->target_ref;
            });
            if (balance == next.balances.end())
                return hold;
            balance->units = checked_add(balance->units, requested);
            effect.unit = core::RequestedUnit::micro_points;
            effect.components = {{ApplicationComponentKind::score, requested, delta->target_ref}};
            observed.change = core::RuleQuantityObservation{"micro_points",
                                                            rational(fixed->original_decimal),
                                                            {std::to_string(requested), "1"}};
        }
        l.requests.push_back({request.key.action_ref, request.key.action_version,
                              request.key.rule_ref, delta->target_ref, effect.unit, false, exact,
                              requested, explanation, no_reversal});
        l.effects.push_back(std::move(effect));
        l.running = std::move(next);
        return core::RuleOwnerAcceptance{std::move(observed)};
    } catch (const Overflow &) {
        return hold;
    } catch (const std::overflow_error &) {
        return hold;
    } catch (const std::length_error &) {
        return hold;
    }
}

UnitEffects ServerFileRuleActions::unit_effects(const SqliteWorkSession &session) {
    UnitEffects held;
    held.hold = true;
    const auto *file = std::get_if<ServerFileConfiguration>(&resolution_);
    if (!file)
        return {};
    auto &l = *ledger_;
    switch (l.start(session, *file, clock_)) {
    case Ledger::Start::no_head:
        return {};
    case Ledger::Start::no_cut:
        return held;
    case Ledger::Start::started:
        break;
    }
    // AFTER-STATE: a non-SAS1 envelope is carried; an SAS1 one is the cut's with basis, timer,
    // debt and balances rebuilt from the typed after-state (#836's codec, unchanged).
    auto after = l.running;
    const auto &cut_envelope = l.cut.advanced.envelope;
    if (cut_envelope.format_ref == clock_head::state_format) {
        auto document = clock_head::decode_sas1(cut_envelope.document);
        if (!document)
            return held;
        document->basis = l.base_token;
        document->timer = after.timer;
        document->debt = after.time_debt_ms;
        document->balances = after.balances;
        auto encoded = clock_head::encode_sas1(*document);
        if (encoded.size() > clock_head::state_document_max)
            return held;
        after.envelope.document = std::move(encoded);
    }
    return {l.base_token, l.cut.advanced,    l.cut.advance_explanation, l.requests,
            l.effects,    l.cut.transitions, std::move(after),          false};
}

std::vector<std::string> ServerFileRuleActions::modifiers(const SqliteWorkSession &) { return {}; }

void ServerFileRuleActions::dispatch(const std::string &) {
    throw std::logic_error("ServerFileRuleActions queues no delivery job (#1121)");
}

std::optional<std::vector<rule_chain_state::UndispatchedJob>>
ServerFileRuleActions::undispatched(const SqliteWorkSession &) {
    return std::vector<rule_chain_state::UndispatchedJob>{};
}

core::RuleGate ServerFileRuleActions::execution(const core::RuleBoundAction &bound,
                                                std::string_view) {
    return valid_target(bound) ? core::RuleGate::permit : core::RuleGate::unavailable;
}

bool ServerFileRuleActions::checks_target() const { return true; }

bool ServerFileRuleActions::valid_target(const core::RuleBoundAction &bound) {
    const auto *file = std::get_if<ServerFileConfiguration>(&resolution_);
    const auto *delta = std::get_if<core::RuleDeltaAction>(&bound.payload);
    if (!file || !delta)
        return false;
    switch (delta->unit) {
    case core::RuleDeltaUnit::milliseconds:
        return delta->target_ref == file->timer.timer_ref;
    case core::RuleDeltaUnit::micro_points:
        return delta->target_ref == file->milestones.track_ref;
    case core::RuleDeltaUnit::whole_count:
        return false;
    }
    return false;
}

core::RuleCapability ServerFileRuleActions::capability(const core::RuleBoundAction &bound) {
    const core::RuleDeltaAction *delta = nullptr;
    const auto *fixed = fixed_delta(bound.payload, &delta);
    if (!delta)
        return core::RuleCapability::unavailable;
    if (!fixed || delta->unit == core::RuleDeltaUnit::whole_count)
        return core::RuleCapability::unsupported;
    return core::RuleCapability::supported;
}

} // namespace subathon::server
