// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2b: the reference values carrier (reference_runtime_internal.hpp field
// lists: Tags and Measure) and the reference enum codec's blocker bound
// (reference_enum_internal.hpp), sqlite-contributions-v1.md Correction 1 and C1046-K-W. The
// vehicle is ReferenceApplicationAdapters::settle with an outcome_unknown completion: it
// measures and tag-checks the whole completion before any binding check.
#include "../support/reference_application_adapter_fixture.hpp"
#include "settlement_vectors.hpp"

using namespace reference_adapter_fixture;

namespace {
namespace core = subathon::core;
using Error = ReferenceInputError;

template <class Body> void check(Body body) {
    try {
        body();
    } catch (const std::exception &error) {
        QFAIL(error.what());
    }
}

ApplicationServiceCompletion completion(ApplicationServicePayload payload) {
    ApplicationServiceCompletion c;
    c.transaction = TransactionOutcome::outcome_unknown;
    c.work_error = WorkError::uncertain_outcome;
    c.response = ApplicationServiceResponse{ApplicationServiceDisposition::applied,
                                            std::move(payload)};
    return c;
}

// True when settle accepts the completion; a typed input refusal is false.
bool accepts(Rig &r, const ApplicationServiceCompletion &c) {
    try {
        r.adapters.settle(c, {});
    } catch (const ReferenceInputFailure &) {
        return false;
    }
    return true;
}

// The contribution state in one of the two bundle placements the field lists cover.
ApplicationServiceCompletion with_state(const core::ContributionState &state, bool intent) {
    RecordedApplicationBundle bundle;
    if (intent)
        bundle.intent.expected_contribution_state = state;
    else
        bundle.contribution =
            ApplicationContributionSnapshot{{1}, state, core::ContributionApplication::applied};
    return completion(std::move(bundle));
}

// One change to the evidence (controls) or settlement admission of a legacy-default state.
enum Change { policy_code, choice_code, reason_code, policy_over, decision_over, actor_over,
              empty_refs, vector_v1, vector_v2, vector_v3, vector_v4, vector_v5 };
core::ContributionState state_for(bool settlement, int k) {
    core::ContributionState s;
    s.payment_evidence = core::PaymentEvidence::confirmed;
    s.conditions.settlement = core::SettlementGate::clear;
    s.conditions.evidence_admission = {core::EvidencePolicy::accept_provider_report, "policy", {}};
    auto &e = s.conditions.evidence_admission;
    auto &a = s.conditions.settlement_admission;
    const std::string over(ReferenceAdapterLimits{}.reference_bytes + 1, 'r');
    if (k >= vector_v1) {
        const auto &v = acct_012::vectors()[size_t(k - vector_v1)];
        s.conditions.settlement = v.gate;
        a = v.admission;
        return s;
    }
    if (settlement) {
        a.review_decision = core::SettlementReviewDecision{
            core::SettlementReviewChoice::accept_labelled_completion, "decision", "actor"};
        if (k == policy_code)
            a.policy = static_cast<core::SettlementPolicy>( // first unknown code (3)
                int(core::SettlementPolicy::record_only) + 1);
        if (k == choice_code)
            a.review_decision->choice = static_cast<core::SettlementReviewChoice>( // 2
                int(core::SettlementReviewChoice::accept_labelled_completion) + 1);
        if (k == reason_code)
            a.reason = static_cast<core::UnresolvedSettlementReason>( // 2
                int(core::UnresolvedSettlementReason::refund_coverage_unverified) + 1);
        if (k == policy_over)
            a.policy_ref = over;
        if (k == decision_over)
            a.review_decision->decision_ref = over;
        if (k == actor_over)
            a.review_decision->actor_ref = over;
    } else {
        e.review_decision = core::EvidenceReviewDecision{
            core::EvidenceReviewChoice::accept_labelled_report, "decision", "actor"};
        if (k == policy_code)
            e.policy = static_cast<core::EvidencePolicy>(99);
        if (k == choice_code)
            e.review_decision->choice = static_cast<core::EvidenceReviewChoice>(99);
        if (k == policy_over)
            e.policy_ref = over;
        if (k == decision_over)
            e.review_decision->decision_ref = over;
        if (k == actor_over)
            e.review_decision->actor_ref = over;
        if (k == empty_refs)
            e = {core::EvidencePolicy::accept_provider_report, "",
                 core::EvidenceReviewDecision{core::EvidenceReviewChoice::accept_labelled_report,
                                              "", ""}};
    }
    return s;
}
} // namespace

class Acct012ReferenceSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void referenceValues_data() {
        QTest::addColumn<bool>("intent");
        QTest::addColumn<bool>("settlement");
        QTest::addColumn<int>("change");
        QTest::addColumn<int>("expected"); // -1: accepted
        const int tag = int(Error::invalid_tag), limit = int(Error::input_limit);
        const struct {
            const char *name;
            bool settlement;
            int change, expected;
        } rows[] = {
            {"evidence-control-policy-code", false, policy_code, tag},
            {"evidence-control-choice-code", false, choice_code, tag},
            {"evidence-control-policy-over", false, policy_over, limit},
            {"evidence-control-decision-over", false, decision_over, limit},
            {"evidence-control-actor-over", false, actor_over, limit},
            {"evidence-control-empty-refs-accepted", false, empty_refs, -1},
            {"settlement-policy-code", true, policy_code, tag},
            {"settlement-choice-code", true, choice_code, tag},
            {"settlement-reason-code", true, reason_code, tag},
            {"settlement-policy-over", true, policy_over, limit},
            {"settlement-decision-over", true, decision_over, limit},
            {"settlement-actor-over", true, actor_over, limit},
            {"settlement-accepts-V1", true, vector_v1, -1},
            {"settlement-accepts-V2", true, vector_v2, -1},
            {"settlement-accepts-V3", true, vector_v3, -1},
            {"settlement-accepts-V4", true, vector_v4, -1},
            {"settlement-accepts-V5", true, vector_v5, -1},
        };
        for (const bool intent : {false, true})
            for (const auto &r : rows)
                QTest::newRow(QByteArray(intent ? "intent-" : "before-") + r.name)
                    << intent << r.settlement << r.change << r.expected;
    }

    // Evidence rows are controls. Settlement code and over-bound rows (intended red) are
    // tag-checked and charged exactly as the evidence fields (Correction 1; unknown codes fail
    // closed). Settlement acceptance rows (controls): the carrier accepts empty evidence
    // references, so V3 and V5 are accepted too (C1046-K-W).
    void referenceValues() {
        QFETCH(bool, intent);
        QFETCH(bool, settlement);
        QFETCH(int, change);
        QFETCH(int, expected);
        check([&] {
            Rig r;
            const auto c = with_state(state_for(settlement, change), intent);
            if (expected < 0)
                require(accepts(r, c), "The valid admission is accepted");
            else
                input_failure([&] { r.adapters.settle(c, {}); }, Error(expected));
        });
    }

    void referenceBlockers_data() {
        QTest::addColumn<int>("extra"); // a blocker code after settlement_review_required
        QTest::addColumn<bool>("accepted");
        QTest::newRow("srr-control") << -1 << true;
        QTest::newRow("srr-sro") << int(core::ContributionBlocker::settlement_record_only) << true;
        QTest::newRow("past-sro-control")
            << int(core::ContributionBlocker::settlement_record_only) + 1 << false;
    }

    // TB-ref: settlement_record_only is a known blocker after settlement_review_required
    // (Correction 1 code table, intended red); the code after it stays an invalid tag (control).
    void referenceBlockers() {
        QFETCH(int, extra);
        QFETCH(bool, accepted);
        check([&] {
            Rig r;
            std::vector blockers{core::ContributionBlocker::settlement_review_required};
            if (extra >= 0)
                blockers.push_back(static_cast<core::ContributionBlocker>(extra));
            const auto c = completion(blockers);
            if (accepted)
                require(accepts(r, c), "The known blocker list is accepted");
            else
                input_failure([&] { r.adapters.settle(c, {}); }, Error::invalid_tag);
        });
    }
};

QTEST_GUILESS_MAIN(Acct012ReferenceSettlementTests)
#include "reference_settlement_tests.moc"
