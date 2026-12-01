// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2, I1046-C1: the modifier-capture reference budget charges settlement
// references "exactly as the evidence admission fields" (Correction 1, C1046-K-W).
#include "../modifier_005/fixture.hpp"
#include "settlement_vectors.hpp"

namespace {
using namespace modifier_005_fixture;

template <class Test> void scenario(Test test) {
    try {
        test();
    } catch (const std::exception &error) {
        QFAIL(error.what());
    }
}

// The modifier_005 override case (capture_tests.cpp OverrideCase): an original plan-A
// revision 1 and an independently calculated authorized override candidate.
struct Override {
    Case c;
    ModifierArrivalInput input = arrival_a();
    core::ApplicationPlan plan;

    Override() {
        c.config("cfg-A");
        c.initial_main();
        c.live_original();
        const auto receipt = c.original(input, award());
        auto [cid, state] = c.support(receipt);
        plan = initial_plan(
            c, selected(c.select(receipt, input.event, cid), plan_event(input, receipt, cid)),
            state);
        c.replace();
        c.config("cfg-override-A");
    }

    core::CapturedPlanRevision candidate() const {
        auto capture = plan.revisions[0].captured;
        capture.requested_effects[0].exact_requested_units = 30000;
        capture.requested_effects[0].requested_units = 30000;
        const std::vector<core::ModifierSelection> rows{
            {"a-new", "k0", "timer.main", "g-override", "multiply", "multiply", "0.50"}};
        RuleSource rules;
        ModifierSource mods(capture.event, rows);
        return core::revise_application_plan(plan, 1, capture, authorized, rules, mods)
            .revisions[1];
    }

    ModifierRecalculationResult retain(const core::CapturedPlanRevision &next) {
        ModifierRecalculationResult result;
        // A refusal settles (rolls back) the session itself; only its result is used.
        const auto out = run(c.db, [&](auto ctx) {
            auto s = ctx.begin();
            result = retain_modifier_recalculation(s, {"plan-A", 1}, authorized, override_cut(),
                                                   bases, next, limits);
        });
        if (out.second)
            std::rethrow_exception(out.second);
        return result;
    }
};

const std::string over_reference(limits.reference_bytes + 1, 'r');
} // namespace

class Acct012ModifierBudgetSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // Control: the same bound already refuses an over-long evidence policy_ref.
    void evidencePolicyRefOverBoundIsRefused() {
        scenario([] {
            Override x;
            auto next = x.candidate();
            next.captured.contribution_state.conditions.evidence_admission.policy_ref =
                over_reference;
            require(x.retain(next) == Failure::resource_limit,
                    "Evidence policy_ref over reference_bytes is refused");
        });
    }

    // I1046-C1 (intended red): the settlement policy_ref is charged by the same bound.
    void settlementPolicyRefOverBoundIsRefused() {
        scenario([] {
            Override x;
            auto next = x.candidate();
            next.captured.contribution_state.conditions.settlement_admission.policy_ref =
                over_reference;
            require(x.retain(next) == Failure::resource_limit,
                    "Settlement policy_ref over reference_bytes is refused");
        });
    }

    // T1046P2A-3 (intended red): the settlement decision_ref is charged by the same bound as
    // the evidence decision_ref (request_input: refs({decision_ref, actor_ref})).
    void settlementDecisionRefOverBoundIsRefused() {
        scenario([] {
            Override x;
            auto next = x.candidate();
            next.captured.contribution_state.conditions.settlement_admission.review_decision =
                core::SettlementReviewDecision{core::SettlementReviewChoice::await_settlement,
                                               over_reference, "actor"};
            require(x.retain(next) == Failure::resource_limit,
                    "Settlement decision_ref over reference_bytes is refused");
        });
    }

    // Control: the budget requires non-empty evidence decision references
    // (modifier_capture.cpp request_input: refs({decision_ref, actor_ref}) is required).
    void evidenceDecisionWithEmptyReferencesIsRefused() {
        scenario([] {
            Override x;
            auto next = x.candidate();
            next.captured.contribution_state.conditions.evidence_admission.review_decision =
                core::EvidenceReviewDecision{core::EvidenceReviewChoice::accept_labelled_report,
                                             "", ""};
            require(x.retain(next) == Failure::invalid,
                    "Empty evidence decision references are refused as invalid");
        });
    }

    // V3 on the budget (intended red): a settlement decision with empty references is refused
    // as the evidence decision is (C1046-K-W; mirrors the control above). Only V3's decision is
    // set, so the refusal cannot come from another field.
    void settlementDecisionWithEmptyReferencesIsRefused() {
        scenario([] {
            Override x;
            auto next = x.candidate();
            next.captured.contribution_state.conditions.settlement_admission.review_decision =
                acct_012::vectors()[2].admission.review_decision;
            require(x.retain(next) == Failure::invalid,
                    "Empty settlement decision references are refused as invalid");
        });
    }
};

QTEST_GUILESS_MAIN(Acct012ModifierBudgetSettlementTests)
#include "modifier_budget_settlement_tests.moc"
