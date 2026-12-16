// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-002 (#371): pure capture of one forwarded completed-tip attempt.
#include <subathon/server/streamelements_payment.hpp>

namespace subathon::server::streamelements_astro {

SupportCapture capture_support(const Attempt &attempt, SourceAuthority authority,
                               std::string_view policy_ref) {
    const auto &facts = attempt.receipt.facts;
    SupportCapture capture;
    // C1: exact origin plus the transaction reference; absent without a reference.
    if (facts.payment_reference)
        capture.payment = PaymentKey{attempt.receipt.identity.origin, *facts.payment_reference};
    // C2: evidence comes from the documented status alone, never from moderation.
    capture.evidence = attempt.evidence;
    auto &conditions = capture.conditions;
    // C3: the exact source lexeme; a rate and its resolution come later.
    conditions.valuation = {true, facts.money, std::nullopt, false};
    // C4/C5: a mirror is recorded only; an unselected source goes to ordinary review.
    conditions.evidence_admission = {
        authority == SourceAuthority::mirror ? core::EvidencePolicy::record_only : attempt.policy,
        std::string{policy_ref}, std::nullopt};
    conditions.review = authority == SourceAuthority::unselected
                            ? core::ContributionReview::pending
                            : core::ContributionReview::not_required;
    // C6: refund and settlement coverage is unverified, so the gate stays unresolved.
    conditions.application = core::ContributionApplication::not_applied;
    conditions.reversal = core::ContributionReversal::none;
    conditions.settlement = core::SettlementGate::unresolved;
    return capture;
}

core::SettlementAdmission settlement_admission(const Attempt &attempt,
                                               const std::optional<SettlementSetting> &setting) {
    // Fail closed: a refused resolution or an empty reference claims no file policy.
    if (!setting || setting->policy_ref.empty())
        return {};
    const auto reason = attempt.evidence == core::PaymentEvidence::confirmed
                            ? core::UnresolvedSettlementReason::refund_coverage_unverified
                            : core::UnresolvedSettlementReason::unclassified;
    return {setting->policy, setting->policy_ref, reason, std::nullopt};
}

} // namespace subathon::server::streamelements_astro
