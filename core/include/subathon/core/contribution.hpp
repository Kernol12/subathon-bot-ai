// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <subathon/core/receipt.hpp>

namespace subathon::core {
struct ContributionId {
    std::uint64_t value;
    bool operator==(const ContributionId &) const = default;
};

enum class PaymentEvidence { unknown, unconfirmed, confirmed, not_applicable };
enum class ContributionReview { pending, not_required, accepted, rejected };
enum class ContributionApplication { not_applied, applied };
enum class ContributionReversal { none, partial, full };
enum class SettlementGate { unresolved, clear };

enum class EvidencePolicy { require_evidence_review, accept_provider_report, record_only };
enum class EvidenceReviewChoice { await_confirmation, accept_labelled_report };

struct EvidenceReviewDecision {
    EvidenceReviewChoice choice{EvidenceReviewChoice::await_confirmation};
    std::string decision_ref;
    std::string actor_ref;
    bool operator==(const EvidenceReviewDecision &) const = default;
};

struct EvidenceAdmission {
    EvidencePolicy policy{EvidencePolicy::require_evidence_review};
    std::string policy_ref;
    std::optional<EvidenceReviewDecision> review_decision;
    bool operator==(const EvidenceAdmission &) const = default;
};

// Settlement admission, eligibility Correction 1 (ACCT-012). Zero values are the
// conservative pre-correction state: default policy, no decision, unclassified reason.
enum class SettlementPolicy { require_settlement_review, accept_provider_settlement, record_only };
enum class SettlementReviewChoice { await_settlement, accept_labelled_completion };
enum class UnresolvedSettlementReason { unclassified, refund_coverage_unverified };

struct SettlementReviewDecision {
    SettlementReviewChoice choice{SettlementReviewChoice::await_settlement};
    std::string decision_ref;
    std::string actor_ref;
    bool operator==(const SettlementReviewDecision &) const = default;
};

struct SettlementAdmission {
    SettlementPolicy policy{SettlementPolicy::require_settlement_review};
    std::string policy_ref;
    UnresolvedSettlementReason reason{UnresolvedSettlementReason::unclassified};
    std::optional<SettlementReviewDecision> review_decision;
    bool operator==(const SettlementAdmission &) const = default;
};

// Monetary status is explicit: absence of source money never means a non-money input.
struct ContributionValuation {
    bool monetary{true};
    std::optional<ReceiptMoney> original_money;
    std::optional<std::string> resolution_ref;
    bool missing_rate{false};
    bool operator==(const ContributionValuation &) const = default;
};

// These are independent dimensions, not a single accepted/eligible status.
struct ContributionConditions {
    ContributionValuation valuation;
    ContributionReview review{ContributionReview::pending};
    EvidenceAdmission evidence_admission;
    ContributionApplication application{ContributionApplication::not_applied};
    ContributionReversal reversal{ContributionReversal::none};
    SettlementGate settlement{SettlementGate::unresolved};
    SettlementAdmission settlement_admission;
    bool operator==(const ContributionConditions &) const = default;
};

struct ContributionState {
    PaymentEvidence payment_evidence{PaymentEvidence::unknown};
    ContributionConditions conditions;
    bool operator==(const ContributionState &) const = default;
};

enum class ContributionBlocker {
    payment_evidence_required,
    evidence_review_required,
    record_only_policy,
    missing_source_amount,
    missing_rate,
    valuation_unresolved,
    review_pending,
    review_rejected,
    already_applied,
    settlement_review_required,
    settlement_record_only
};

struct ContributionEligibility {
    // Empty permits only further planning within this projection; it cannot authorize effects.
    std::set<ContributionBlocker> blockers;
};

class ContributionEligibilityNotImplemented final : public std::logic_error {
  public:
    ContributionEligibilityNotImplemented()
        : std::logic_error(
              "Contribution eligibility is intentionally unimplemented; review tests first") {}
};

// Revision 1 + Correction 1: docs/contracts/contribution-eligibility-v1.md. No state mutation
// or effects. Throws std::invalid_argument for a clear gate with refund_coverage_unverified.
[[nodiscard]] ContributionEligibility
assess_contribution_eligibility(const ContributionState &state);
} // namespace subathon::core
