// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) tests stage, PR1: rows E1–E12, E12s and N1 of PR #1047 for
// contribution-eligibility-v1.md Correction 1 (settlement policy for unverified refund
// coverage). Every expected set is derived from the Correction 1 table, rules 1–3 and the
// unchanged Assessment result bullets, never from the assessor.
#include "../fakes/contribution_repository.hpp"
#include <gtest/gtest.h>
#include <set>
#include <stdexcept>
#include <subathon/core/contribution.hpp>
#include <subathon/server/contribution_evidence.hpp>

namespace {
using namespace subathon::core;
using namespace subathon::server;
using subathon::tests::FakeContributionRepository;
using B = ContributionBlocker;
using Blockers = std::set<ContributionBlocker>;

// PR #1047 base input: a StreamElements completed tip with unverified refund coverage.
ContributionState base() {
    ContributionState state;
    state.payment_evidence = PaymentEvidence::confirmed;
    auto &c = state.conditions;
    c.valuation = {true, ReceiptMoney{"4.20", "USD"}, "valuation-se-1", false};
    c.review = ContributionReview::not_required;
    c.evidence_admission = {EvidencePolicy::accept_provider_report, "evidence-policy-se", {}};
    c.application = ContributionApplication::not_applied;
    c.reversal = ContributionReversal::none;
    c.settlement = SettlementGate::unresolved;
    c.settlement_admission.reason = UnresolvedSettlementReason::refund_coverage_unverified;
    return state;
}

ContributionState with_policy(SettlementPolicy policy) {
    auto state = base();
    state.conditions.settlement_admission.policy = policy;
    state.conditions.settlement_admission.policy_ref = "settlement-policy-se-r1";
    return state;
}

ContributionState with_decision(SettlementReviewChoice choice) {
    auto state = with_policy(SettlementPolicy::require_settlement_review);
    state.conditions.settlement_admission.review_decision =
        SettlementReviewDecision{choice, "settlement-decision-r1", "actor-owner"};
    return state;
}

Blockers assess(const ContributionState &state) {
    return assess_contribution_eligibility(state).blockers;
}
} // namespace

// E1, the over-admission pin: rule 1 admits only refund_coverage_unverified.
TEST(SettlementPolicyAcceptance, E1AcceptPolicyNeverAdmitsUnclassified) {
    auto state = with_policy(SettlementPolicy::accept_provider_settlement);
    state.conditions.settlement_admission.reason = UnresolvedSettlementReason::unclassified;
    EXPECT_EQ(assess(state), (Blockers{B::settlement_review_required}));
}

// E2: table row 1. The label (unresolved gate + reason + policy) is asserted on stored
// state in the refund rows E13a/E13b; the assessor returns blockers only.
TEST(SettlementPolicyAcceptance, E2AcceptPolicyAdmitsUnverifiedCoverage) {
    EXPECT_EQ(assess(with_policy(SettlementPolicy::accept_provider_settlement)), Blockers{});
}

// E3: table row 2, the default reproduces the earlier unconditional blocker.
TEST(SettlementPolicyAcceptance, E3DefaultPolicyWithoutDecisionHolds) {
    EXPECT_EQ(assess(with_policy(SettlementPolicy::require_settlement_review)),
              (Blockers{B::settlement_review_required}));
}

// E4: table row 4.
TEST(SettlementPolicyAcceptance, E4LabelledCompletionDecisionAdmits) {
    EXPECT_EQ(assess(with_decision(SettlementReviewChoice::accept_labelled_completion)),
              Blockers{});
}

// E5: table row 3; indistinguishable by blocker from E3 (Correction 1).
TEST(SettlementPolicyAcceptance, E5AwaitSettlementDecisionHolds) {
    EXPECT_EQ(assess(with_decision(SettlementReviewChoice::await_settlement)),
              (Blockers{B::settlement_review_required}));
}

// E6: rule 1, no decision ever admits unclassified.
TEST(SettlementPolicyAcceptance, E6DecisionNeverAdmitsUnclassified) {
    auto state = with_decision(SettlementReviewChoice::accept_labelled_completion);
    state.conditions.settlement_admission.reason = UnresolvedSettlementReason::unclassified;
    EXPECT_EQ(assess(state), (Blockers{B::settlement_review_required}));
}

// E7: an ordinary ContributionReview::accepted is not the settlement decision.
TEST(SettlementPolicyAcceptance, E7OrdinaryReviewAcceptanceIsNotTheSettlementDecision) {
    auto state = with_policy(SettlementPolicy::require_settlement_review);
    state.conditions.review = ContributionReview::accepted;
    EXPECT_EQ(assess(state), (Blockers{B::settlement_review_required}));
}

// E8: the §14 evidence decision admits the evidence but is not the settlement decision.
TEST(SettlementPolicyAcceptance, E8EvidenceDecisionIsNotTheSettlementDecision) {
    auto state = with_policy(SettlementPolicy::require_settlement_review);
    state.payment_evidence = PaymentEvidence::unknown;
    state.conditions.evidence_admission = {
        EvidencePolicy::require_evidence_review, "evidence-policy-se",
        EvidenceReviewDecision{EvidenceReviewChoice::accept_labelled_report, "evidence-decision",
                               "actor-owner"}};
    EXPECT_EQ(assess(state), (Blockers{B::settlement_review_required}));
}

// E9: table row 5; record_only never replaces the settlement-review hold.
TEST(SettlementPolicyAcceptance, E9RecordOnlyKeepsBothHolds) {
    EXPECT_EQ(assess(with_policy(SettlementPolicy::record_only)),
              (Blockers{B::settlement_record_only, B::settlement_review_required}));
}

// E10: table row 5, clear column; the off-policy decision changes nothing.
TEST(SettlementPolicyAcceptance, E10RecordOnlyHoldsClearInputDespiteDecision) {
    auto state = with_policy(SettlementPolicy::record_only);
    state.conditions.settlement = SettlementGate::clear;
    state.conditions.settlement_admission.reason = UnresolvedSettlementReason::unclassified;
    state.conditions.settlement_admission.review_decision = SettlementReviewDecision{
        SettlementReviewChoice::accept_labelled_completion, "settlement-decision-r1",
        "actor-owner"};
    EXPECT_EQ(assess(state), (Blockers{B::settlement_record_only}));
}

// T012P1-1: table row 5, coverage column (l.114), and "a decision under another policy
// changes nothing" (l.121–122); record_only never replaces the review hold (l.129–131).
TEST(SettlementPolicyAcceptance, T012P1_1RecordOnlyIgnoresDecisionOnUnresolvedCoverage) {
    auto state = with_policy(SettlementPolicy::record_only);
    state.conditions.settlement_admission.review_decision = SettlementReviewDecision{
        SettlementReviewChoice::accept_labelled_completion, "settlement-decision-r1",
        "actor-owner"};
    EXPECT_EQ(assess(state), (Blockers{B::settlement_record_only, B::settlement_review_required}));
}

// T012P1-2: table row 1, coverage column (l.110); an await_settlement decision under
// another policy changes nothing (l.121–122).
TEST(SettlementPolicyAcceptance, T012P1_2AcceptPolicyIgnoresAwaitDecision) {
    auto state = with_policy(SettlementPolicy::accept_provider_settlement);
    state.conditions.settlement_admission.review_decision = SettlementReviewDecision{
        SettlementReviewChoice::await_settlement, "settlement-decision-r1", "actor-owner"};
    EXPECT_EQ(assess(state), Blockers{});
}

// V012P1-2: table row 5, unclassified column (l.114); record_only adds its blocker regardless
// of the gate and the unresolved gate keeps the review hold (l.129–131).
TEST(SettlementPolicyAcceptance, V012P1_2RecordOnlyHoldsUnresolvedUnclassified) {
    auto state = with_policy(SettlementPolicy::record_only);
    state.conditions.settlement_admission.reason = UnresolvedSettlementReason::unclassified;
    EXPECT_EQ(assess(state), (Blockers{B::settlement_record_only, B::settlement_review_required}));
}

// E11: the unchanged reversal bullet holds a never-applied reversed input under every policy.
TEST(SettlementPolicyAcceptance, E11ReversalBeforeApplicationHoldsUnderAcceptPolicy) {
    auto state = with_policy(SettlementPolicy::accept_provider_settlement);
    state.conditions.reversal = ContributionReversal::partial;
    EXPECT_EQ(assess(state), (Blockers{B::settlement_review_required}));
}

// C012P1-1 (control, PR2): the never-applied reversal hold applies "under every policy,
// reason and decision" (eligibility l.140–141), here under an admitting scoped decision.
TEST(SettlementPolicyAcceptance, C012P1_1ReversalBeforeApplicationHoldsUnderDecision) {
    auto state = with_decision(SettlementReviewChoice::accept_labelled_completion);
    state.conditions.reversal = ContributionReversal::partial;
    EXPECT_EQ(assess(state), (Blockers{B::settlement_review_required}));
}

// E12: rule 2, clear with refund_coverage_unverified is an invalid local shape.
TEST(SettlementPolicyAcceptance, E12ClearWithCoverageReasonIsRefused) {
    auto state = with_policy(SettlementPolicy::accept_provider_settlement);
    state.conditions.settlement = SettlementGate::clear;
    EXPECT_THROW((void)assess_contribution_eligibility(state), std::invalid_argument);
}

// T012P1-3 (control): table row 1, clear column, is admitted (l.110); rule 2 refuses only
// clear with refund_coverage_unverified (l.101–103), so clear + unclassified never throws.
TEST(SettlementPolicyAcceptance, T012P1_3AcceptPolicyClearUnclassifiedIsAdmitted) {
    auto state = with_policy(SettlementPolicy::accept_provider_settlement);
    state.conditions.settlement = SettlementGate::clear;
    state.conditions.settlement_admission.reason = UnresolvedSettlementReason::unclassified;
    Blockers blockers{B::review_pending};
    EXPECT_NO_THROW(blockers = assess(state));
    EXPECT_EQ(blockers, Blockers{});
}

// N1: the default for a non-StreamElements source (Ko-fi). The provider is not an assessor
// input, so this row pins that an unclassified Ko-fi payment keeps today's hold (#1046 brief).
TEST(SettlementPolicyAcceptance, N1KofiDefaultPolicyHoldsUnclassified) {
    auto state = base();
    state.conditions.valuation.original_money = ReceiptMoney{"5.00", "EUR"};
    state.conditions.settlement_admission.reason = UnresolvedSettlementReason::unclassified;
    EXPECT_EQ(assess(state), (Blockers{B::settlement_review_required}));
}

// E12s: rule 2 names the evidence service too; the refusal commits nothing.
TEST(SettlementPolicyAcceptance, E12sEvidenceServiceRefusesClearWithCoverageReason) {
    auto conditions = with_policy(SettlementPolicy::accept_provider_settlement).conditions;
    conditions.settlement = SettlementGate::clear;
    const ContributionObservation support{
        {{301},
         {{"synthetic.streamelements", "channel-1"}, "synthetic.tip.v1", "tip-301"},
         {"synthetic.tip.completed", 1, 1'700'000'000'000, {}, "Synthetic Supporter",
          ReceiptMoney{"4.20", "USD"}, {}, {}},
         {1'700'000'000'100, "connection-1", "configuration-r1", "modifiers-r1"}},
        ContributionObservationKind::support,
        PaymentEvidence::confirmed,
        {},
        conditions};
    FakeContributionRepository repository;
    ContributionEvidenceService service{repository};
    EXPECT_THROW((void)service.observe(support), std::invalid_argument);
    EXPECT_TRUE(repository.contributions().empty());
    EXPECT_TRUE(repository.observations().empty());
}

// V012P1-3: rule 2 (l.101–103) refuses clear with refund_coverage_unverified whatever the
// captured policy; E12 and E12s pin accept_provider_settlement, these the other two.
TEST(SettlementPolicyAcceptance, V012P1_3ClearWithCoverageIsRefusedUnderEveryPolicy) {
    for (const auto policy : {SettlementPolicy::require_settlement_review,
                              SettlementPolicy::record_only}) {
        SCOPED_TRACE(static_cast<int>(policy));
        auto state = with_policy(policy);
        state.conditions.settlement = SettlementGate::clear;
        EXPECT_THROW((void)assess_contribution_eligibility(state), std::invalid_argument);
        const ContributionObservation support{
            {{302},
             {{"synthetic.streamelements", "channel-1"}, "synthetic.tip.v1", "tip-302"},
             {"synthetic.tip.completed", 1, 1'700'000'000'000, {}, "Synthetic Supporter",
              ReceiptMoney{"4.20", "USD"}, {}, {}},
             {1'700'000'000'100, "connection-1", "configuration-r1", "modifiers-r1"}},
            ContributionObservationKind::support,
            PaymentEvidence::confirmed,
            {},
            state.conditions};
        FakeContributionRepository repository;
        ContributionEvidenceService service{repository};
        EXPECT_THROW((void)service.observe(support), std::invalid_argument);
        EXPECT_TRUE(repository.contributions().empty());
        EXPECT_TRUE(repository.observations().empty());
    }
}
