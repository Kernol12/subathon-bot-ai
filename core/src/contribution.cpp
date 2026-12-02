// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/core/contribution.hpp>

namespace subathon::core {
namespace {
// Eligibility Correction 1: the captured settlement policy, or a scoped settlement decision
// under the default policy, admits only an unresolved gate whose reason is
// refund_coverage_unverified. Any other policy, choice or reason code never admits.
bool settlement_admitted(const ContributionConditions &c) {
    const auto &a = c.settlement_admission;
    if (c.settlement != SettlementGate::unresolved ||
        a.reason != UnresolvedSettlementReason::refund_coverage_unverified)
        return false;
    if (a.policy == SettlementPolicy::accept_provider_settlement)
        return true;
    return a.policy == SettlementPolicy::require_settlement_review && a.review_decision &&
           a.review_decision->choice == SettlementReviewChoice::accept_labelled_completion;
}

bool known_settlement_policy(SettlementPolicy policy) {
    return policy == SettlementPolicy::require_settlement_review ||
           policy == SettlementPolicy::accept_provider_settlement ||
           policy == SettlementPolicy::record_only;
}
} // namespace

ContributionEligibility assess_contribution_eligibility(const ContributionState &state) {
    // Rule 2: the reason has meaning only for an unresolved gate.
    if (state.conditions.settlement == SettlementGate::clear &&
        state.conditions.settlement_admission.reason ==
            UnresolvedSettlementReason::refund_coverage_unverified)
        throw std::invalid_argument("A clear settlement gate cannot carry an unresolved reason");

    ContributionEligibility result;
    auto &blockers = result.blockers;
    const auto &conditions = state.conditions;
    const auto &admission = conditions.evidence_admission;

    if (admission.policy == EvidencePolicy::record_only) {
        blockers.insert(ContributionBlocker::record_only_policy);
    } else if (admission.policy == EvidencePolicy::require_evidence_review &&
               (state.payment_evidence == PaymentEvidence::unknown ||
                state.payment_evidence == PaymentEvidence::unconfirmed)) {
        if (!admission.review_decision) {
            blockers.insert(ContributionBlocker::evidence_review_required);
        } else if (admission.review_decision->choice == EvidenceReviewChoice::await_confirmation) {
            blockers.insert(ContributionBlocker::payment_evidence_required);
        }
    }

    const auto &valuation = conditions.valuation;
    if (valuation.monetary) {
        if (!valuation.original_money) {
            blockers.insert(ContributionBlocker::missing_source_amount);
        }
        if (valuation.missing_rate) {
            blockers.insert(ContributionBlocker::missing_rate);
        } else if (!valuation.resolution_ref) {
            blockers.insert(ContributionBlocker::valuation_unresolved);
        }
    }

    if (conditions.review == ContributionReview::pending) {
        blockers.insert(ContributionBlocker::review_pending);
    } else if (conditions.review == ContributionReview::rejected) {
        blockers.insert(ContributionBlocker::review_rejected);
    }
    if (conditions.application == ContributionApplication::applied) {
        blockers.insert(ContributionBlocker::already_applied);
    }
    // Record-only holds regardless of the gate and never replaces the settlement review hold.
    // An unknown policy code is held too: it fails closed rather than reading as any policy.
    const auto policy = conditions.settlement_admission.policy;
    if (policy == SettlementPolicy::record_only) {
        blockers.insert(ContributionBlocker::settlement_record_only);
    }
    if ((conditions.settlement == SettlementGate::unresolved && !settlement_admitted(conditions)) ||
        !known_settlement_policy(policy) ||
        (conditions.application == ContributionApplication::not_applied &&
         conditions.reversal != ContributionReversal::none)) {
        blockers.insert(ContributionBlocker::settlement_review_required);
    }
    return result;
}
} // namespace subathon::core
