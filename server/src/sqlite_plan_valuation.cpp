// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_plan_valuation_p.hpp"
#include <algorithm>
#include <new>
#include <subathon/server/retained_exact_valuation.hpp>
#include <type_traits>
#include <utility>
#include <variant>

namespace subathon::server::plan_valuation {
namespace {
using namespace core;
using Input = SqlitePlanInputError;
using Reason = SqlitePlanStorageReason;

constexpr std::size_t byte_limit = 1048576;
constexpr std::size_t item_limit = 8192;

// Walks the owned fields in declaration order and stops once a limit is passed, so the
// sums cannot wrap and an oversized value is not walked further.
class Walk {
  public:
    Walk(std::size_t &bytes, std::size_t &items) : bytes_(bytes), items_(items) {}
    [[nodiscard]] bool fits() const { return bytes_ <= byte_limit && items_ <= item_limit; }

    void add(const std::string &v) { grow(bytes_, v.size(), byte_limit); }
    // bool, enum and variant tags count 1, integers their fixed width.
    template <class T>
        requires(std::is_arithmetic_v<T> || std::is_enum_v<T>)
    void add(const T &) {
        grow(bytes_, std::is_enum_v<T> ? 1 : sizeof(T), byte_limit);
    }
    void add(const Exact &v) {
        digits(boost::multiprecision::numerator(v));
        digits(boost::multiprecision::denominator(v));
    }
    template <class T> void add(const std::optional<T> &v) {
        if (v)
            add(*v);
    }
    template <class T> void add(const std::vector<T> &v) {
        items(v.size());
        for (const auto &child : v) {
            if (!fits())
                return;
            add(child);
        }
    }
    template <class... T> void add(const std::variant<T...> &v) {
        grow(bytes_, 1, byte_limit);
        std::visit([this](const auto &child) { add(child); }, v);
    }
    template <class A, class B, class... T> void add(const A &a, const B &b, const T &...rest) {
        add(a);
        add(b);
        (add(rest), ...);
    }
    void items(std::size_t count) { grow(items_, count, item_limit); }

    // The receipt and contribution state of a capture.
    void add(const ReceiptId &v) { add(v.value); }
    void add(const ContributionId &v) { add(v.value); }
    void add(const ReceiptMoney &v) { add(v.original_decimal, v.currency); }
    void add(const ReceiptLinkReference &v) { add(v.identifier_namespace, v.opaque_id); }
    void add(const ReceiptIdentity &v) {
        add(v.origin.provider, v.origin.source_account, v.identifier_namespace, v.opaque_id);
    }
    void add(const ReceiptFacts &v) {
        add(v.event_type, v.schema_version, v.source_timestamp_utc_ms, v.actor_id,
            v.actor_display_name, v.money, v.payment_reference, v.activity_reference);
    }
    void add(const ReceiptArrival &v) {
        add(v.server_timestamp_utc_ms, v.connection_ref, v.configuration_ref,
            v.modifier_context_ref);
    }
    void add(const PlanEvent &v) {
        add(v.event_ref, v.parent_event_ref, v.root_event_ref, v.receipt_id, v.identity, v.facts,
            v.arrival, v.contribution_id);
    }
    void add(const EvidenceReviewDecision &v) { add(v.choice, v.decision_ref, v.actor_ref); }
    void add(const SettlementReviewDecision &v) { add(v.choice, v.decision_ref, v.actor_ref); }
    void add(const ContributionState &v) {
        const auto &c = v.conditions;
        add(v.payment_evidence, c.valuation.monetary, c.valuation.original_money,
            c.valuation.resolution_ref, c.valuation.missing_rate, c.review,
            c.evidence_admission.policy, c.evidence_admission.policy_ref,
            c.evidence_admission.review_decision, c.application, c.reversal, c.settlement,
            c.settlement_admission.policy, c.settlement_admission.policy_ref,
            c.settlement_admission.reason, c.settlement_admission.review_decision);
    }

    // Both valuation alternatives and the snapshot model of a snapshot basis.
    void add(const HistoricalValuation &v) {
        add(v.resolution_ref, v.original_money, v.comparison_currency, v.effective_rate_decimal,
            v.fetched_rate_decimal, v.snapshot_ref, v.source_ref, v.rate_timestamp_utc_ms,
            v.fetch_timestamp_utc_ms, v.manual_decision_ref);
    }
    void add(const ExactRetainedValuation &value) {
        const auto &v = value.data();
        add(v.resolution_ref, v.original_money, v.comparison_currency, v.effective_numerator,
            v.effective_denominator, v.basis);
    }
    void add(const IdentityValuationBasis &) {}
    void add(const ManualValuationBasis &v) {
        add(v.entered_from_currency, v.entered_to_currency, v.original_decimal, v.decision_ref,
            v.actor_ref, v.reason, v.recorded_at_utc_ms);
    }
    void add(const SnapshotValuationBasis &basis) {
        const auto &v = basis.snapshot.data();
        add(v.snapshot_ref, v.parent_snapshot_ref, v.constructed_at_utc_ms, v.sources, v.overrides,
            v.constraints, v.components);
    }
    void add(const ExactDecimal &v) { add(v.original(), v.value()); }
    void add(const RateTimeEvidence &v) { add(v.original_text, v.utc_ms); }
    void add(const FetchedRateObservation &v) {
        const auto &c = v.data().context;
        add(c.observation_ref, c.provider_ref, c.configuration_ref, c.request_ref,
            c.source_evidence_ref, c.provider_snapshot_ref, c.fetched_at_utc_ms, c.source_rate_time,
            c.publication_time, v.data().quotes);
    }
    void add(const RateQuote &v) { add(v.from_currency, v.to_currency, v.rate); }
    void add(const ManualRateOverrideData &v) {
        add(v.override_ref, v.kind, v.from_currency, v.to_currency, v.rate, v.decision_ref,
            v.actor_ref, v.reason, v.recorded_at_utc_ms);
    }
    void add(const FetchedRateConstraint &v) { add(v.observation_ref, v.quote_ordinal); }
    void add(const ManualRateConstraint &v) { add(v.override_ref); }
    void add(const RateComponent &v) { add(v.members); }
    void add(const RatePotential &v) { add(v.currency, v.weight); }

    // The ordered children and the revision itself.
    void add(const RequestedEffect &v) {
        add(v.action_ref, v.action_version_ref, v.rule_ref, v.target_ref, v.unit,
            v.requires_historical_valuation, v.exact_requested_units, v.requested_units,
            v.calculation_explanation, v.reversal_behavior_ref);
    }
    void add(const RuleSelection &v) { add(v.rule_ref, v.version_ref, v.selected, v.explanation); }
    void add(const ModifierSelection &v) {
        add(v.definition_version_ref, v.instance_revision_ref, v.target_ref, v.group_ref,
            v.group_operator, v.target_operator, v.original_factor_decimal);
    }
    void add(const PlanOverrideDecision &v) {
        add(v.authority, v.actor_ref, v.reason, v.decision_ref);
    }
    void add(const CapturedPlanRevision &v) {
        const auto &c = v.captured;
        add(v.revision, v.parent_revision, c.event, c.contribution_state, c.valuation.state,
            c.valuation.historical, c.valuation.exact, c.requested_effects, v.rules, v.modifiers,
            v.override_decision);
    }

  private:
    // Stays just above the limit once it is passed.
    static void grow(std::size_t &total, std::size_t count, std::size_t limit) {
        total = count > limit || total > limit - count ? limit + 1 : total + count;
    }
    // Canonical signed digits. The bit length gives a lower bound first, so a component
    // that cannot fit is never printed.
    void digits(const boost::multiprecision::cpp_int &v) {
        if (v != 0 && (boost::multiprecision::msb(abs(v)) + 1) / 10 * 3 > byte_limit)
            grow(bytes_, byte_limit + 1, byte_limit);
        else if (fits())
            grow(bytes_, v.str().size(), byte_limit);
    }

    std::size_t &bytes_, &items_;
};

[[noreturn]] void refuse(Input error) { throw SqlitePlanInputFailure(error); }

Input input_reason(ExactValuationError error) {
    switch (error) {
    case ExactValuationError::resource_limit:
        return Input::valuation_resource_limit;
    case ExactValuationError::unsupported_format:
        return Input::unsupported_valuation_format;
    case ExactValuationError::allocation_failure:
        return Input::valuation_allocation_failure;
    default:
        return Input::invalid_exact_valuation;
    }
}

QByteArray owned(const std::string &v) { return {v.data(), qsizetype(v.size())}; }
} // namespace

bool projects(const PlanCapture &captured, const ReceiptMoney &money,
              const std::string &resolution_ref) {
    const auto &v = captured.contribution_state.conditions.valuation;
    return captured.event.facts.money == money && v.monetary && !v.missing_rate &&
           v.original_money == money && v.resolution_ref == resolution_ref;
}

std::optional<ExactRow> admit(const std::string &plan_ref, const CapturedPlanRevision &r,
                              const SqlitePlanLimits &limits) {
    const auto &exact = r.captured.valuation.exact;
    if (!exact)
        return std::nullopt;
    try {
        if (!Size(plan_ref, false).add(r))
            refuse(Input::valuation_resource_limit);
        const auto encoded = encode_retained_exact_valuation(*exact);
        const auto field = [](const std::string &v, qsizetype configured, qsizetype fixed) {
            if (v.size() > std::size_t(std::min(configured, fixed)))
                refuse(Input::valuation_resource_limit);
            return owned(v);
        };
        ExactRow row{field(encoded.value.format_ref, limits.value_bytes, reference_bytes),
                     field(encoded.value.document, limits.value_bytes, key_bytes),
                     {}};
        if (const auto &s = encoded.snapshot) {
            const auto &basis = std::get<SnapshotValuationBasis>(exact->data().basis);
            row.snapshot = {
                field(basis.snapshot.data().snapshot_ref, limits.reference_bytes, reference_bytes),
                field(s->format_ref, limits.value_bytes, reference_bytes),
                field(s->document, limits.value_bytes, snapshot_bytes)};
        }
        if (!projects(r.captured, exact->data().original_money, exact->data().resolution_ref))
            refuse(Input::invalid_exact_valuation);
        return row;
    } catch (const ExactValuationFailure &e) {
        refuse(input_reason(e.code()));
    } catch (const std::bad_alloc &) {
        refuse(Input::valuation_allocation_failure);
    }
}

Reason stored_reason(ExactValuationError error) {
    switch (error) {
    case ExactValuationError::resource_limit:
        return Reason::result_limit;
    case ExactValuationError::unsupported_format:
        return Reason::unsupported_valuation_format;
    case ExactValuationError::allocation_failure:
        return Reason::valuation_allocation_failure;
    default:
        return Reason::invalid_stored_data;
    }
}

Size::Size(const std::string &plan_ref, bool full_result) : full_result_(full_result) {
    Walk(bytes_, items_).add(plan_ref);
}

bool Size::add(const CapturedPlanRevision &r) {
    Walk walk(bytes_, items_);
    if (full_result_)
        walk.items(1);
    walk.add(r);
    return walk.fits();
}
} // namespace subathon::server::plan_valuation
