// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2b: the reference values carrier (reference_runtime_internal.hpp field
// lists: Tags and Measure) and the reference enum codec's blocker bound
// (reference_enum_internal.hpp), sqlite-contributions-v1.md Correction 1 and C1046-K-W. The
// vehicle is ReferenceApplicationAdapters::settle with an outcome_unknown completion: it
// measures and tag-checks the whole completion before any binding check. The implementation
// stage (PR-I1) adds the exact-bound rows (R1046P2B-2), the aggregate charge (V1099-1) and
// the per-field aggregate charge (R1046I1-1).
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
              empty_refs, policy_exact, decision_exact, actor_exact,
              vector_v1, vector_v2, vector_v3, vector_v4, vector_v5 };
core::ContributionState state_for(bool settlement, int k) {
    core::ContributionState s;
    s.payment_evidence = core::PaymentEvidence::confirmed;
    s.conditions.settlement = core::SettlementGate::clear;
    s.conditions.evidence_admission = {core::EvidencePolicy::accept_provider_report, "policy", {}};
    auto &e = s.conditions.evidence_admission;
    auto &a = s.conditions.settlement_admission;
    const std::string over(ReferenceAdapterLimits{}.reference_bytes + 1, 'r');
    const std::string exact(ReferenceAdapterLimits{}.reference_bytes, 'x');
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
        if (k == policy_exact)
            a.policy_ref = exact;
        if (k == decision_exact)
            a.review_decision->decision_ref = exact;
        if (k == actor_exact)
            a.review_decision->actor_ref = exact;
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
        if (k == policy_exact)
            e.policy_ref = exact;
        if (k == decision_exact)
            e.review_decision->decision_ref = exact;
        if (k == actor_exact)
            e.review_decision->actor_ref = exact;
        if (k == empty_refs)
            e = {core::EvidencePolicy::accept_provider_report, "",
                 core::EvidenceReviewDecision{core::EvidenceReviewChoice::accept_labelled_report,
                                              "", ""}};
    }
    return s;
}

// V1099-1: the settlement references count toward the aggregate value_owned_bytes charge,
// as the evidence references do. Each reference stays below reference_bytes, so only the
// aggregate can refuse. The budget is a fixture parameter, not an expected value: the
// baseline control shows that the base completion fits, and the evidence control shows that
// the same reference bytes on the evidence admission exceed it.
enum AggregateRefs { aggregate_none, aggregate_evidence, aggregate_settlement };
constexpr std::uint64_t aggregate_budget = 8192;
core::ContributionState aggregate_state(int refs) {
    auto s = state_for(false, -1); // the base: evidence policy, decision and actor refs
    const std::string near(ReferenceAdapterLimits{}.reference_bytes - 1, 'a');
    if (refs == aggregate_evidence)
        s.conditions.evidence_admission = {
            core::EvidencePolicy::accept_provider_report, near,
            core::EvidenceReviewDecision{core::EvidenceReviewChoice::accept_labelled_report,
                                         near, near}};
    if (refs == aggregate_settlement) {
        s.conditions.settlement = core::SettlementGate::unresolved;
        s.conditions.settlement_admission = {
            core::SettlementPolicy::accept_provider_settlement, near,
            core::UnresolvedSettlementReason::refund_coverage_unverified,
            core::SettlementReviewDecision{
                core::SettlementReviewChoice::accept_labelled_completion, near, near}};
    }
    return s;
}

// R1046I1-1: each settlement reference is charged to the aggregate on its own. The budget
// equals reference_bytes (4096): the baseline control shows that the base completion fits it,
// and a completion that also carries one more 4095-byte reference needs 4095 bytes plus the
// base's own non-empty references, so it cannot fit; the evidence controls show this for the
// charged evidence references. Exactly one field carries the 4095-byte reference.
enum SingleRef { single_none = -1, single_policy, single_decision, single_actor };
constexpr std::uint64_t single_ref_budget = 4096;
core::ContributionState single_ref_state(bool settlement, int field) {
    auto s = state_for(false, -1); // the base: evidence policy, decision and actor refs
    const std::string near(ReferenceAdapterLimits{}.reference_bytes - 1, 'a');
    if (field == single_none)
        return s;
    if (!settlement) {
        auto &e = s.conditions.evidence_admission;
        (field == single_policy     ? e.policy_ref
         : field == single_decision ? e.review_decision->decision_ref
                                    : e.review_decision->actor_ref) = near;
        return s;
    }
    s.conditions.settlement = core::SettlementGate::unresolved;
    auto &a = s.conditions.settlement_admission;
    a = {core::SettlementPolicy::accept_provider_settlement, "settlement-policy",
         core::UnresolvedSettlementReason::refund_coverage_unverified,
         core::SettlementReviewDecision{core::SettlementReviewChoice::accept_labelled_completion,
                                        "settlement-decision", "settlement-actor"}};
    (field == single_policy     ? a.policy_ref
     : field == single_decision ? a.review_decision->decision_ref
                                : a.review_decision->actor_ref) = near;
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
            {"evidence-control-policy-exact", false, policy_exact, -1},
            {"evidence-control-decision-exact", false, decision_exact, -1},
            {"evidence-control-actor-exact", false, actor_exact, -1},
            {"settlement-policy-code", true, policy_code, tag},
            {"settlement-choice-code", true, choice_code, tag},
            {"settlement-reason-code", true, reason_code, tag},
            {"settlement-policy-over", true, policy_over, limit},
            {"settlement-decision-over", true, decision_over, limit},
            {"settlement-actor-over", true, actor_over, limit},
            // R1046P2B-2 (controls): a reference of exactly reference_bytes is accepted.
            {"settlement-policy-exact", true, policy_exact, -1},
            {"settlement-decision-exact", true, decision_exact, -1},
            {"settlement-actor-exact", true, actor_exact, -1},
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
    // references, so V3 and V5 are accepted too (C1046-K-W). Exact-bound rows (controls): a
    // reference of exactly reference_bytes is within the bound on either admission.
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

    void referenceAggregate_data() {
        QTest::addColumn<bool>("intent");
        QTest::addColumn<int>("refs");
        QTest::addColumn<bool>("accepted");
        for (const bool intent : {false, true}) {
            const QByteArray at(intent ? "intent-" : "before-");
            QTest::newRow(at + "baseline-control") << intent << int(aggregate_none) << true;
            QTest::newRow(at + "evidence-control") << intent << int(aggregate_evidence) << false;
            QTest::newRow(at + "settlement") << intent << int(aggregate_settlement) << false;
        }
    }

    // V1099-1: the settlement references share the aggregate value_owned_bytes charge
    // (Correction 1: "exactly as the evidence admission fields"). Settlement rows are intended
    // red; the baseline and evidence rows are controls.
    void referenceAggregate() {
        QFETCH(bool, intent);
        QFETCH(int, refs);
        QFETCH(bool, accepted);
        check([&] {
            ReferenceRuntimeLimits limits;
            limits.values.value_owned_bytes = aggregate_budget;
            Rig r("standard", limits);
            const auto c = with_state(aggregate_state(refs), intent);
            if (accepted)
                require(accepts(r, c), "The base completion fits the aggregate budget");
            else
                input_failure([&] { r.adapters.settle(c, {}); }, Error::input_limit);
        });
    }

    void referenceSingleRef_data() {
        QTest::addColumn<bool>("intent");
        QTest::addColumn<bool>("settlement");
        QTest::addColumn<int>("field");
        QTest::addColumn<bool>("accepted");
        const struct {
            const char *name;
            bool settlement;
            int field;
            bool accepted;
        } rows[] = {
            {"single-baseline-control", false, single_none, true},
            {"single-evidence-control-policy", false, single_policy, false},
            {"single-evidence-control-decision", false, single_decision, false},
            {"single-evidence-control-actor", false, single_actor, false},
            {"single-settlement-policy", true, single_policy, false},
            {"single-settlement-decision", true, single_decision, false},
            {"single-settlement-actor", true, single_actor, false},
        };
        for (const bool intent : {false, true})
            for (const auto &r : rows)
                QTest::newRow(QByteArray(intent ? "intent-" : "before-") + r.name)
                    << intent << r.settlement << r.field << r.accepted;
    }

    // R1046I1-1: one 4095-byte settlement reference alone pushes the completion past the
    // aggregate budget, for each settlement field (intended red); evidence rows and the
    // baseline are controls.
    void referenceSingleRef() {
        QFETCH(bool, intent);
        QFETCH(bool, settlement);
        QFETCH(int, field);
        QFETCH(bool, accepted);
        check([&] {
            ReferenceRuntimeLimits limits;
            limits.values.value_owned_bytes = single_ref_budget;
            Rig r("standard", limits);
            const auto c = with_state(single_ref_state(settlement, field), intent);
            if (accepted)
                require(accepts(r, c), "The base completion fits the single-reference budget");
            else
                input_failure([&] { r.adapters.settle(c, {}); }, Error::input_limit);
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
