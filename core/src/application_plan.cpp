// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/core/application_plan.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <limits>
#include <subathon/core/rate_snapshot.hpp>
#include <type_traits>
#include <utility>
#include <variant>

namespace subathon::core {
namespace {
void validate_decision(const PlanOverrideDecision &decision) {
    // This records an upstream permission result; it does not authenticate the actor.
    if (decision.authority != OverrideAuthority::authorized || decision.actor_ref.empty() ||
        decision.reason.empty() || decision.decision_ref.empty()) {
        throw std::invalid_argument("Plan override requires authorized, complete audit evidence");
    }
}

// Exact capture consistency (exact-valuation-storage-v1 §2 l.151-155): the event's
// money and the captured monetary ContributionValuation both match the exact value
// byte for byte. Only the captured projection is checked, not a current resolution.
void validate_exact_capture(const PlanCapture &capture) {
    const auto &exact = capture.valuation.exact->data();
    const auto &money = capture.event.facts.money;
    const auto &projection = capture.contribution_state.conditions.valuation;
    if (!money || *money != exact.original_money || !projection.monetary ||
        projection.missing_rate || projection.original_money != exact.original_money ||
        projection.resolution_ref != exact.resolution_ref) {
        throw std::invalid_argument(
            "Exact valuation must match the event money and the captured contribution valuation");
    }
}

void validate_capture(const PlanCapture &capture) {
    const auto &event = capture.event;
    if (event.event_ref.empty() || event.root_event_ref.empty() || event.receipt_id.value == 0) {
        throw std::invalid_argument("Plan requires event/root references and a receipt ID");
    }
    const auto &valuation = capture.valuation;
    switch (valuation.state) {
    case PlanValuationState::resolved:
        // Exactly one of legacy historical or exact (SC §2 l.147-148).
        if (valuation.historical.has_value() == valuation.exact.has_value()) {
            throw std::invalid_argument(
                "Resolved valuation requires exactly one of historical or exact");
        }
        if (valuation.exact) {
            validate_exact_capture(capture);
        } else if (!event.facts.money ||
                   valuation.historical->original_money != *event.facts.money) {
            // Legacy captures keep their existing structural check (SC §2 l.155-157).
            throw std::invalid_argument(
                "Resolved valuation must retain the event's original money");
        }
        break;
    case PlanValuationState::not_applicable:
    case PlanValuationState::missing_historical:
        if (valuation.historical || valuation.exact) {
            throw std::invalid_argument(
                "Unresolved or inapplicable valuation cannot carry a quote");
        }
        break;
    default:
        throw std::invalid_argument("Unknown plan valuation state");
    }
    if (valuation.state == PlanValuationState::missing_historical) {
        for (const auto &request : capture.requested_effects) {
            if (request.requires_historical_valuation) {
                throw std::invalid_argument("Requested effect requires a historical valuation");
            }
        }
    }
}

// Validate caller-owned histories before relying on their head or original event.
void validate_history(const ApplicationPlan &plan) {
    if (plan.plan_ref.empty() || plan.revisions.empty()) {
        throw std::invalid_argument("Plan requires a reference and a nonempty history");
    }
    const auto &first = plan.revisions.front();
    if (first.revision != 1 || first.parent_revision || first.override_decision) {
        throw std::invalid_argument(
            "Initial plan revision must be unaudited revision 1 without parent");
    }
    const CapturedPlanRevision *previous = nullptr;
    for (const auto &revision : plan.revisions) {
        validate_capture(revision.captured);
        if (revision.captured.event != first.captured.event) {
            throw std::invalid_argument("Plan history cannot rewrite the original event");
        }
        if (previous) {
            if (previous->revision == std::numeric_limits<std::uint64_t>::max() ||
                revision.revision != previous->revision + 1 ||
                revision.parent_revision != previous->revision || !revision.override_decision) {
                throw std::invalid_argument("Plan history requires contiguous parented revisions");
            }
            validate_decision(*revision.override_decision);
        }
        previous = &revision;
    }
}

// Materialization bounds of an exact-containing result (SC §2 l.162-167). Legacy-only
// calls are not newly limited.
constexpr std::size_t revision_limit = 1024;
constexpr std::size_t element_limit = 4096;
constexpr std::size_t byte_limit = 1048576;

[[noreturn]] void too_large() { throw ExactValuationFailure(ExactValuationError::resource_limit); }

// Logical bytes in the rate API metric (SC §4 l.220-226; rate-snapshots-api-v1
// l.304-313): string bytes; 8 per 64-bit integer; 1 per enum/variant tag; bool 1 and
// uint32 4 (553.8); optionals only when present; Exact as its canonical signed
// numerator and denominator digits; ExactDecimal as spelling plus Exact; vectors and
// structs as the sum of their children, in declaration order. Counting stops once
// the total exceeds 1 MiB, so an oversized value is never walked further.
class PlanBytes {
  public:
    [[nodiscard]] bool over() const noexcept { return over_; }

    void add(const std::string &value) noexcept { grow(value.size()); }
    void add(std::int64_t) noexcept { grow(8); }
    void add(std::uint64_t) noexcept { grow(8); }
    void add(std::uint32_t) noexcept { grow(4); }
    template <std::same_as<bool> Flag> void add(Flag) noexcept { grow(1); }
    template <class Tag>
        requires std::is_enum_v<Tag>
    void add(Tag) noexcept {
        grow(1);
    }
    void add(const Exact &value) {
        component(boost::multiprecision::numerator(value));
        component(boost::multiprecision::denominator(value));
    }
    void add(const ExactDecimal &value) {
        add(value.original());
        add(value.value());
    }
    template <class T> void add(const std::optional<T> &value) {
        if (value)
            add(*value);
    }
    template <class T> void add(const std::vector<T> &values) {
        for (const auto &value : values) {
            if (over_)
                return;
            add(value);
        }
    }
    template <class... T> void add(const std::variant<T...> &value) {
        grow(1);
        std::visit([this](const auto &alternative) { add(alternative); }, value);
    }

    // Receipt and contribution projections (receipt.hpp, contribution.hpp).
    void add(const ReceiptId &v) noexcept { add(v.value); }
    void add(const ContributionId &v) noexcept { add(v.value); }
    void add(const ReceiptMoney &v) noexcept {
        add(v.original_decimal);
        add(v.currency);
    }
    void add(const ReceiptLinkReference &v) noexcept {
        add(v.identifier_namespace);
        add(v.opaque_id);
    }
    void add(const ReceiptIdentity &v) noexcept {
        add(v.origin.provider);
        add(v.origin.source_account);
        add(v.identifier_namespace);
        add(v.opaque_id);
    }
    void add(const ReceiptFacts &v) {
        add(v.event_type);
        add(v.schema_version);
        add(v.source_timestamp_utc_ms);
        add(v.actor_id);
        add(v.actor_display_name);
        add(v.money);
        add(v.payment_reference);
        add(v.activity_reference);
    }
    void add(const ReceiptArrival &v) noexcept {
        add(v.server_timestamp_utc_ms);
        add(v.connection_ref);
        add(v.configuration_ref);
        add(v.modifier_context_ref);
    }
    void add(const PlanEvent &v) {
        add(v.event_ref);
        add(v.parent_event_ref);
        add(v.root_event_ref);
        add(v.receipt_id);
        add(v.identity);
        add(v.facts);
        add(v.arrival);
        add(v.contribution_id);
    }
    void add(const EvidenceReviewDecision &v) noexcept {
        add(v.choice);
        add(v.decision_ref);
        add(v.actor_ref);
    }
    void add(const SettlementReviewDecision &v) noexcept {
        add(v.choice);
        add(v.decision_ref);
        add(v.actor_ref);
    }
    void add(const ContributionState &v) {
        add(v.payment_evidence);
        const auto &c = v.conditions;
        add(c.valuation.monetary);
        add(c.valuation.original_money);
        add(c.valuation.resolution_ref);
        add(c.valuation.missing_rate);
        add(c.review);
        add(c.evidence_admission.policy);
        add(c.evidence_admission.policy_ref);
        add(c.evidence_admission.review_decision);
        add(c.application);
        add(c.reversal);
        add(c.settlement);
        add(c.settlement_admission.policy);
        add(c.settlement_admission.policy_ref);
        add(c.settlement_admission.reason);
        add(c.settlement_admission.review_decision);
    }

    // Valuations: legacy decimals and the owned exact value with its basis.
    void add(const HistoricalValuation &v) {
        add(v.resolution_ref);
        add(v.original_money);
        add(v.comparison_currency);
        add(v.effective_rate_decimal);
        add(v.fetched_rate_decimal);
        add(v.snapshot_ref);
        add(v.source_ref);
        add(v.rate_timestamp_utc_ms);
        add(v.fetch_timestamp_utc_ms);
        add(v.manual_decision_ref);
    }
    void add(const ExactRetainedValuation &value) {
        const auto &v = value.data();
        add(v.resolution_ref);
        add(v.original_money);
        add(v.comparison_currency);
        add(v.effective_numerator);
        add(v.effective_denominator);
        add(v.basis);
    }
    void add(const IdentityValuationBasis &) noexcept {}
    void add(const SnapshotValuationBasis &v) { add(v.snapshot.data()); }
    void add(const ManualValuationBasis &v) {
        add(v.entered_from_currency);
        add(v.entered_to_currency);
        add(v.original_decimal);
        add(v.decision_ref);
        add(v.actor_ref);
        add(v.reason);
        add(v.recorded_at_utc_ms);
    }
    void add(const PlanValuation &v) {
        add(v.state);
        add(v.historical);
        add(v.exact);
    }

    // The owned snapshot model (rate_snapshot.hpp) of a snapshot basis.
    void add(const RateTimeEvidence &v) {
        add(v.original_text);
        add(v.utc_ms);
    }
    void add(const RateObservationContext &v) {
        add(v.observation_ref);
        add(v.provider_ref);
        add(v.configuration_ref);
        add(v.request_ref);
        add(v.source_evidence_ref);
        add(v.provider_snapshot_ref);
        add(v.fetched_at_utc_ms);
        add(v.source_rate_time);
        add(v.publication_time);
    }
    void add(const RateQuote &v) {
        add(v.from_currency);
        add(v.to_currency);
        add(v.rate);
    }
    void add(const FetchedRateObservation &value) {
        add(value.data().context);
        add(value.data().quotes);
    }
    void add(const ManualRateOverrideData &v) {
        add(v.override_ref);
        add(v.kind);
        add(v.from_currency);
        add(v.to_currency);
        add(v.rate);
        add(v.decision_ref);
        add(v.actor_ref);
        add(v.reason);
        add(v.recorded_at_utc_ms);
    }
    void add(const FetchedRateConstraint &v) {
        add(v.observation_ref);
        add(v.quote_ordinal);
    }
    void add(const ManualRateConstraint &v) { add(v.override_ref); }
    void add(const RatePotential &v) {
        add(v.currency);
        add(v.weight);
    }
    void add(const RateComponent &v) { add(v.members); }
    void add(const EffectiveRateSnapshotData &v) {
        add(v.snapshot_ref);
        add(v.parent_snapshot_ref);
        add(v.constructed_at_utc_ms);
        add(v.sources);
        add(v.overrides);
        add(v.constraints);
        add(v.components);
    }

    // Plan parts (application_plan.hpp).
    void add(const RequestedEffect &v) {
        add(v.action_ref);
        add(v.action_version_ref);
        add(v.rule_ref);
        add(v.target_ref);
        add(v.unit);
        add(v.requires_historical_valuation);
        add(v.exact_requested_units);
        add(v.requested_units);
        add(v.calculation_explanation);
        add(v.reversal_behavior_ref);
    }
    void add(const PlanCapture &v) {
        add(v.event);
        add(v.contribution_state);
        add(v.valuation);
        add(v.requested_effects);
    }
    void add(const RuleSelection &v) noexcept {
        add(v.rule_ref);
        add(v.version_ref);
        add(v.selected);
        add(v.explanation);
    }
    void add(const ModifierSelection &v) noexcept {
        add(v.definition_version_ref);
        add(v.instance_revision_ref);
        add(v.target_ref);
        add(v.group_ref);
        add(v.group_operator);
        add(v.target_operator);
        add(v.original_factor_decimal);
    }
    void add(const PlanOverrideDecision &v) noexcept {
        add(v.authority);
        add(v.actor_ref);
        add(v.reason);
        add(v.decision_ref);
    }

  private:
    void grow(std::size_t count) noexcept {
        if (over_ || count > byte_limit - bytes_)
            over_ = true;
        else
            bytes_ += count;
    }
    // One canonical component, sign included. Its bit length gives a lower bound on
    // its digits (bits * 3 / 10), so a value that cannot fit is never printed.
    void component(const boost::multiprecision::cpp_int &value) {
        if (over_)
            return;
        if (value != 0) {
            const std::size_t bits = boost::multiprecision::msb(abs(value)) + 1;
            if (bits / 10 * 3 > byte_limit - bytes_) {
                over_ = true;
                return;
            }
        }
        grow(value.str().size());
    }

    std::size_t bytes_{0};
    bool over_{false};
};

// Revision, element and byte totals of one exact-containing result. Every part is
// counted from the borrowed inputs before any capture or history copy and before
// the sources run (SC §2 l.162-165, §8 l.672-673); each source's output is added as
// it returns, so excess it establishes is refused at once (553.45 point 4).
class PlanBounds {
  public:
    PlanBounds(const std::string &plan_ref, std::size_t revisions) {
        if (revisions > revision_limit)
            too_large();
        bytes_.add(plan_ref);
    }
    void history(const CapturedPlanRevision &revision) {
        bytes_.add(revision.revision);
        bytes_.add(revision.parent_revision);
        capture(revision.captured);
        selections(revision.rules);
        selections(revision.modifiers);
        bytes_.add(revision.override_decision);
        check();
    }
    // The new revision without its source output.
    void fresh(std::optional<std::uint64_t> parent, const PlanCapture &captured,
               const PlanOverrideDecision *decision) {
        bytes_.add(std::uint64_t{0});
        bytes_.add(parent);
        capture(captured);
        if (decision)
            bytes_.add(*decision);
        check();
    }
    template <class Selection> void selections(const std::vector<Selection> &values) {
        elements(values.size());
        bytes_.add(values);
    }
    void check() const {
        if (elements_ > element_limit || bytes_.over())
            too_large();
    }

  private:
    void capture(const PlanCapture &captured) {
        elements(captured.requested_effects.size());
        bytes_.add(captured);
    }
    // Saturates just above the limit, so the sum cannot wrap.
    void elements(std::size_t count) noexcept {
        elements_ = std::min(elements_ + std::min(count, element_limit + 1), element_limit + 1);
    }

    PlanBytes bytes_;
    std::size_t elements_{0};
};

bool has_exact(const CapturedPlanRevision &revision) {
    return revision.captured.valuation.exact.has_value();
}

// Runs both sources for the new revision. With bounds (an exact-containing result),
// each source's output is counted as soon as it returns.
CapturedPlanRevision resolve_revision(std::uint64_t number, std::optional<std::uint64_t> parent,
                                      const PlanCapture &captured,
                                      std::optional<PlanOverrideDecision> decision,
                                      RulePlanSource &rules, ModifierPlanSource &modifiers,
                                      PlanBounds *bounds) {
    auto rule_output = rules.capture(captured.event);
    if (bounds) {
        bounds->selections(rule_output);
        bounds->check();
    }
    auto modifier_output = modifiers.capture(captured.event);
    if (bounds) {
        bounds->selections(modifier_output);
        bounds->check();
    }
    return {number,
            parent,
            captured,
            std::move(rule_output),
            std::move(modifier_output),
            std::move(decision)};
}
} // namespace

ApplicationPlan capture_application_plan(std::string plan_ref, const PlanCapture &capture,
                                         RulePlanSource &rules, ModifierPlanSource &modifiers) {
    if (plan_ref.empty()) {
        throw std::invalid_argument("Plan reference must not be empty");
    }
    validate_capture(capture);
    std::optional<PlanBounds> bounds;
    if (capture.valuation.exact) {
        bounds.emplace(plan_ref, 1);
        bounds->fresh(std::nullopt, capture, nullptr);
    }
    auto initial = resolve_revision(1, std::nullopt, capture, std::nullopt, rules, modifiers,
                                    bounds ? &*bounds : nullptr);
    ApplicationPlan plan{std::move(plan_ref), {}};
    plan.revisions.push_back(std::move(initial));
    return plan;
}

ApplicationPlan revise_application_plan(const ApplicationPlan &original,
                                        std::uint64_t expected_revision,
                                        const PlanCapture &replacement,
                                        const PlanOverrideDecision &decision, RulePlanSource &rules,
                                        ModifierPlanSource &modifiers) {
    validate_history(original);
    const auto head = original.revisions.back().revision;
    if (expected_revision != head) {
        throw std::runtime_error("Plan override expected revision is stale");
    }
    validate_decision(decision);
    validate_capture(replacement);
    if (replacement.event != original.revisions.front().captured.event) {
        throw std::invalid_argument("Plan override cannot rewrite the original event");
    }
    if (head == std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Plan revision number exhausted");
    }
    // An exact value anywhere in the result bounds the whole result, history included.
    std::optional<PlanBounds> bounds;
    if (replacement.valuation.exact || std::ranges::any_of(original.revisions, has_exact)) {
        bounds.emplace(original.plan_ref, original.revisions.size() + 1);
        for (const auto &revision : original.revisions)
            bounds->history(revision);
        bounds->fresh(head, replacement, &decision);
    }
    auto next = resolve_revision(head + 1, head, replacement, decision, rules, modifiers,
                                 bounds ? &*bounds : nullptr);
    // The history copy comes only after every bound has passed.
    auto revised = original;
    revised.revisions.push_back(std::move(next));
    return revised;
}

PlanPreviewValidity check_plan_preview(const ApplicationPlan &plan, const PlanPreview &preview,
                                       const std::string &current_state_revision) {
    validate_history(plan);
    if (preview.authoritative_state_revision.empty() || current_state_revision.empty()) {
        throw std::invalid_argument("Plan preview requires nonempty state revision tokens");
    }
    if (plan.revisions.back().revision != preview.plan_revision) {
        return PlanPreviewValidity::stale_plan;
    }
    if (preview.authoritative_state_revision != current_state_revision) {
        return PlanPreviewValidity::stale_state;
    }
    return PlanPreviewValidity::current;
}
} // namespace subathon::core
