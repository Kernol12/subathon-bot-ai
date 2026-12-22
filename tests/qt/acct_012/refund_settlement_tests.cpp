// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) tests stage, PR1: H012-REFUND rows E13a/E13b and controls C1–C4 of
// PR #1047 (eligibility Correction 1 refund acceptance, advisor 1046.4/1046.5).
// Base: the default OriginalCredit (20.0000 EUR; Main 300000 ms actually added, debt 0,
// score 40000000, count 7) with a started timer. The real original is applied by the
// fixture; each row then writes only its settlement dimension (and, for C3, application)
// as a synthetic seeded stored update through the contribution repository port.
#include "../support/fresh_head_fixture.hpp"
#include "../support/sqlite_financial_refunds_fixture.hpp"

namespace {
using namespace financial_refund_fixture;
using core::SettlementAdmission;
using core::SettlementPolicy;
using core::SettlementReviewChoice;
using core::UnresolvedSettlementReason;

template <class Scenario> void check(Scenario scenario) {
    try {
        scenario();
    } catch (const std::exception &error) {
        QFAIL(error.what());
    }
}

SettlementAdmission admission(SettlementPolicy policy, UnresolvedSettlementReason reason,
                              std::optional<SettlementReviewChoice> choice = {}) {
    SettlementAdmission a{policy, "settlement-policy-se-r1", reason, {}};
    if (choice)
        a.review_decision = core::SettlementReviewDecision{*choice, "settlement-decision-r1",
                                                           "actor-owner"};
    return a;
}

core::ContributionState stored(File &f) {
    std::optional<core::ContributionState> state;
    f.write([&](const auto &s) {
        const auto inputs = SqliteApplicationBundleStore(s).read_inputs(
            original_plan, ApplicationSubjectKind::contribution);
        require(inputs.disposition == SqliteBundleInputDisposition::ready && inputs.inputs &&
                    inputs.inputs->current_contribution,
                "Read the stored current contribution");
        state = inputs.inputs->current_contribution->contribution.state;
    });
    return *state;
}

// The seeded state: gate unresolved plus the row's admission; everything else as applied.
void seed(File &f, const SettlementAdmission &a,
          core::ContributionApplication application = core::ContributionApplication::applied) {
    auto state = stored(f);
    require(state.conditions.application == core::ContributionApplication::applied &&
                state.conditions.settlement == core::SettlementGate::clear &&
                state.payment_evidence == core::PaymentEvidence::confirmed,
            "Fixture original is applied, clear and confirmed before seeding");
    state.conditions.settlement = core::SettlementGate::unresolved;
    state.conditions.settlement_admission = a;
    state.conditions.application = application;
    normal(f.work([&](auto context) -> QVariant {
        SqliteContributionRepository repository(context);
        auto tx = repository.begin();
        tx->update_state(f.cid, state);
        tx->commit();
        return 1;
    }));
}

// Derived from sqlite-refund-entitlements-v1.md l.86–93 for 5.00 of 20.0000 EUR:
// F = 1/4; time X = 300000 + 0 so R = 75000 (Main -75000, restore 0, residual 0);
// score R = 10000000 (increment -10000000); count held at 0 (exact 7/4) until full.
FinancialEntitlement quarter() {
    const auto f = fraction(1, 4);
    FinancialEntitlement p{fraction(0), fraction(5), f, false,
                           GroupedRefundEntitlement{{original, 1, CK::main_delta}, 1, 0, {},
                                                    {75000, 0}, fraction(75000), fraction(0),
                                                    -75000, 0},
                           {}};
    p.components = {{2, {original, 2, CK::score}, 0, 0, 10000000, -10000000, f,
                     fraction(10000000), fraction(0), false},
                    {3, {original, 3, CK::whole_count}, 0, 0, 0, 0, f, fraction(7, 4),
                     fraction(7, 4), false}};
    return p;
}

FinancialWorkReply refund_once(File &f, Effects &effects) {
    const auto c = f.command("acct012-refund", f.refund("acct012-delivery",
                                                        core::ReceiptMoney{"5.00", "EUR"}),
                             0);
    return f.refund_reply(c, quarter(), effects);
}

// Revised baseline (1046.17): E13a/E13b run on the production head shape at v26 (fresh store and
// W1) in place of the v15 catalog; the v15 setup's head and empty history are preconditions.
void accepted(const SettlementAdmission &a) {
    File f({}, {.fresh_head = fresh_head_fixture::production()});
    require(f.rows("SELECT max(version) FROM subathon_migration_history") == SqlRows{{31}},
            "Precondition: the store is at catalog head 31");
    f.check_head(300000, 0, 40000000, 7);
    require(!f.history(), "Precondition: no refund yet, so no payment history");
    seed(f, a);
    Effects effects;
    effects.apply(-75000, 0, {75000});
    const auto reply = refund_once(f, effects);
    require(reply.disposition == D::applied,
            "Admitted applied input: the verified refund is accepted, not refused");
    const auto &r = std::get<FinancialRefundRecord>(reply.record);
    require(r.payment_position == 1 && r.entitlement.fraction == fraction(1, 4) &&
                r.entitlement.time && r.entitlement.time->main_request == -75000 &&
                r.entitlement.time->restoration_request == 0 &&
                r.timer == RefundTimerOutcome{TD::applied, {75000}},
            "Exact first-quarter time entitlement and applied Main removal");
    require(r.application.reversals.size() == 2 &&
                r.application.reversals[0].original.component_kind == CK::score &&
                r.application.reversals[0].requested_increment == -10000000 &&
                r.application.reversals[1].original.component_kind == CK::whole_count &&
                r.application.reversals[1].requested_increment == 0,
            "Score reverses -10000000; count is held at 0 until the refund is full");
    const auto after = stored(f);
    require(after.conditions.settlement == core::SettlementGate::unresolved &&
                after.conditions.settlement_admission == a,
            "Gate stays unresolved and the captured admission (the label) is kept");
}

// Revised baseline 2 (1046.19): the controls run on the same v26 head as accepted(), with the same
// preconditions, since the v15 catalog cannot hold the seeded admission (C1046-L2).
void refused(const SettlementAdmission &a,
             core::ContributionApplication application = core::ContributionApplication::applied) {
    File f({}, {.fresh_head = fresh_head_fixture::production()});
    require(f.rows("SELECT max(version) FROM subathon_migration_history") == SqlRows{{31}},
            "Precondition: the store is at catalog head 31");
    f.check_head(300000, 0, 40000000, 7);
    require(!f.history(), "Precondition: no refund yet, so no payment history");
    seed(f, a, application);
    Effects effects;
    const auto reply = refund_once(f, effects);
    require(reply.disposition == D::invalid_financial_input &&
                std::holds_alternative<std::monostate>(reply.record) &&
                effects.observations == 0 && effects.adjustments == 0,
            "Refused as invalid_financial_input without a record or effect");
}
} // namespace

class Acct012RefundSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // E13a (intended red): admitted by accept_provider_settlement.
    void e13aAcceptPolicyAdmittedInputIsRefundable() {
        check([] {
            accepted(admission(SettlementPolicy::accept_provider_settlement,
                               UnresolvedSettlementReason::refund_coverage_unverified));
        });
    }

    // E13b (intended red): admitted by a scoped accept_labelled_completion decision.
    void e13bLabelledCompletionDecisionAdmittedInputIsRefundable() {
        check([] {
            accepted(admission(SettlementPolicy::require_settlement_review,
                               UnresolvedSettlementReason::refund_coverage_unverified,
                               SettlementReviewChoice::accept_labelled_completion));
        });
    }

    // C1 (control): never admitted, since rule 1 does not admit unclassified.
    void c1AcceptPolicyUnclassifiedIsRefused() {
        check([] {
            refused(admission(SettlementPolicy::accept_provider_settlement,
                              UnresolvedSettlementReason::unclassified));
        });
    }

    // C2 (control): default policy without a decision never admits.
    void c2DefaultPolicyWithoutDecisionIsRefused() {
        check([] {
            refused(admission(SettlementPolicy::require_settlement_review,
                              UnresolvedSettlementReason::refund_coverage_unverified));
        });
    }

    // C3 (control, I1046-C3): started timer, admitted policy, seeded not_applied; the
    // application clause (sqlite_financial_refunds.cpp l.1231) refuses it.
    void c3NotAppliedAdmittedInputIsRefused() {
        check([] {
            refused(admission(SettlementPolicy::accept_provider_settlement,
                              UnresolvedSettlementReason::refund_coverage_unverified),
                    core::ContributionApplication::not_applied);
        });
    }

    // C4 (control, I1046-C4): a decision under record_only changes nothing.
    void c4RecordOnlyWithDecisionIsRefused() {
        check([] {
            refused(admission(SettlementPolicy::record_only,
                              UnresolvedSettlementReason::refund_coverage_unverified,
                              SettlementReviewChoice::accept_labelled_completion));
        });
    }

    // V012P1-1 (a) (control): an await_settlement decision never admits (table row 3).
    void v012p1_1aAwaitDecisionWithCoverageIsRefused() {
        check([] {
            refused(admission(SettlementPolicy::require_settlement_review,
                              UnresolvedSettlementReason::refund_coverage_unverified,
                              SettlementReviewChoice::await_settlement));
        });
    }

    // V012P1-1 (b) (control): no decision ever admits unclassified (rule 1).
    void v012p1_1bLabelledDecisionWithUnclassifiedIsRefused() {
        check([] {
            refused(admission(SettlementPolicy::require_settlement_review,
                              UnresolvedSettlementReason::unclassified,
                              SettlementReviewChoice::accept_labelled_completion));
        });
    }
};

QTEST_GUILESS_MAIN(Acct012RefundSettlementTests)
#include "refund_settlement_tests.moc"
