// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2 T1: settlement admission round trips through the SQL carriers of
// Correction 1: "Each carrier must round-trip non-default values".
#include "../support/fresh_head_fixture.hpp"
#include "../support/sqlite_financial_refunds_fixture.hpp"
#include "settlement_vectors.hpp"
#include <subathon/server/contribution_evidence.hpp>

namespace {
using namespace financial_refund_fixture;
using acct_012::SettlementVector;

template <class Scenario> void check(Scenario scenario) {
    try {
        scenario();
    } catch (const std::exception &error) {
        QFAIL(error.what());
    }
}

// The fixture's own support shape (link_support) with the vector's settlement dimension.
core::ContributionState state_for(const ContributionReceipt &r, const SettlementVector &v) {
    core::ContributionState state;
    state.payment_evidence = core::PaymentEvidence::confirmed;
    auto &c = state.conditions;
    c.valuation = {true, r.facts.money, "quote", false};
    c.review = core::ContributionReview::not_required;
    c.evidence_admission = {core::EvidencePolicy::accept_provider_report, "policy", {}};
    c.settlement = v.gate;
    c.settlement_admission = v.admission;
    return state;
}

struct Observed {
    ContributionReceipt receipt;
    core::ContributionId cid;
    core::ContributionState state;
    VerifiedActivityIdentity activity;
};

// One new support receipt observed through the real evidence service and SQL repository.
Observed observe(File &f, const SettlementVector &v) {
    const std::string name = std::string("acct012-") + v.name;
    const auto receipt = f.intake(name, core::ReceiptMoney{"4.20", "EUR"}, "support", name);
    const auto state = state_for(receipt, v);
    const VerifiedActivityIdentity activity{receipt.identity.origin, "support-v1", name};
    std::optional<core::ContributionId> cid;
    normal(f.work([&](auto context) -> QVariant {
        SqliteContributionRepository repository(context);
        const auto linked = ContributionEvidenceService(repository).observe(
            {receipt, ContributionObservationKind::support, state.payment_evidence,
             VerifiedActivityLink{activity, "proof"}, state.conditions});
        require(linked.disposition == ContributionLinkDisposition::created &&
                    linked.contribution_id,
                "Real support observation created its contribution");
        cid = linked.contribution_id;
        return 1;
    }));
    return {receipt, *cid, state, activity};
}

bool same_settlement(const core::ContributionConditions &a, const SettlementVector &v) {
    return a.settlement == v.gate && a.settlement_admission == v.admission;
}

// Revised baseline (1046.17): the production head shape at v26 (fresh store and W1) in place of
// the v15 catalog; every pre-state value a row reads is required equal to the v15 setup's.
FileSeed v26() { return {.fresh_head = fresh_head_fixture::production()}; }
void require_v26(File &f) {
    require(f.rows("SELECT max(version) FROM subathon_migration_history") == SqlRows{{26}},
            "Precondition: the store is at catalog head 26");
}
} // namespace

class Acct012StorageSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void t1SqlCurrentStateAndSupportConditions_data() {
        QTest::addColumn<int>("vector");
        for (int i = 0; i < int(acct_012::vectors().size()); ++i)
            QTest::newRow(acct_012::vectors()[size_t(i)].name) << i;
    }

    // T1 (intended red): current state and support conditions. V3 mirrors the evidence row
    // SC08, sqlite_contributions_tests.cpp:568–572 (C1046-K-W).
    void t1SqlCurrentStateAndSupportConditions() {
        QFETCH(int, vector);
        check([&] {
            File f({}, v26());
            require_v26(f);
            const auto &v = acct_012::vectors()[size_t(vector)];
            const auto observed = observe(f, v);
            std::optional<ContributionRecord> current;
            std::optional<ContributionEvidenceRecord> support;
            normal(f.work([&](auto context) -> QVariant {
                SqliteContributionRepository repository(context);
                auto tx = repository.begin();
                current = tx->find_activity(observed.activity);
                support = tx->find_receipt(observed.receipt.id);
                tx->commit();
                return 1;
            }));
            require(current && support && support->observation.support_conditions,
                    "Read back the stored contribution and its support observation");
            require(same_settlement(current->state.conditions, v),
                    "Current contribution state keeps the exact settlement admission");
            require(same_settlement(*support->observation.support_conditions, v),
                    "Support conditions keep the exact settlement admission");
        });
    }

    void t1RetainedPlanRevision_data() { t1SqlCurrentStateAndSupportConditions_data(); }

    // Control: empty evidence references survive the plan store; V3 mirrors it (C1046-K-W).
    void planEvidenceEmptyReferencesControl() {
        check([] {
            File f;
            auto observed = observe(f, acct_012::vectors()[0]);
            auto &evidence = observed.state.conditions.evidence_admission;
            evidence.policy_ref.clear();
            evidence.review_decision = core::EvidenceReviewDecision{
                core::EvidenceReviewChoice::accept_labelled_report, "", ""};
            std::optional<core::ApplicationPlan> plan;
            f.write([&](const auto &s) {
                File::retain_plan(
                    s, {"acct012-evidence-plan", 1},
                    File::valued_capture(observed.receipt, observed.cid, observed.state,
                                         {request(Unit::milliseconds, 1000, "main")}));
                plan = SqliteApplicationPlanStore(s).find("acct012-evidence-plan");
            });
            require(plan && plan->revisions[0].captured.contribution_state.conditions
                                    .evidence_admission == evidence,
                    "Plan revision keeps empty evidence references");
        });
    }

    // T1 (intended red): plan revision contribution state; V3 mirrors the control above.
    void t1RetainedPlanRevision() {
        QFETCH(int, vector);
        check([&] {
            File f({}, v26());
            require_v26(f);
            const auto &v = acct_012::vectors()[size_t(vector)];
            const auto observed = observe(f, v);
            const std::string plan_ref = std::string("acct012-plan-") + v.name;
            std::optional<core::ApplicationPlan> plan;
            f.write([&](const auto &s) {
                File::retain_plan(
                    s, {plan_ref, 1},
                    File::valued_capture(observed.receipt, observed.cid, observed.state,
                                         {request(Unit::milliseconds, 1000, "main")}));
            });
            f.write([&](const auto &s) { plan = SqliteApplicationPlanStore(s).find(plan_ref); });
            require(plan && plan->revisions.size() == 1, "Read back the retained plan");
            require(same_settlement(plan->revisions[0].captured.contribution_state.conditions, v),
                    "Plan revision keeps the exact settlement admission");
        });
    }

    void t1BundleContributionSnapshot_data() {
        QTest::addColumn<int>("vector");
        QTest::newRow("V1") << 0;
        QTest::newRow("V3") << 2; // present decision, empty refs: kept, not absent (C1046-K-W)
        QTest::newRow("V5-ref") << 4;
    }

    // T1 (intended red): refund bundle intent and snapshot; each input is refundable once
    // applied (paraphrase of eligibility Correction 1 l.133–139).
    void t1BundleContributionSnapshot() {
        QFETCH(int, vector);
        check([&] {
            File f({}, v26());
            require_v26(f);
            // Preconditions: the v15 setup's head after the original credit, and no refund yet.
            f.check_head(300000, 0, 40000000, 7);
            require(!f.history(), "Precondition: no refund yet, so no payment history");
            const auto v = vector == 4 ? acct_012::with_policy_ref(acct_012::vectors()[4], "sp-5")
                                       : acct_012::vectors()[size_t(vector)];
            std::optional<core::ContributionState> current;
            f.write([&](const auto &s) {
                const auto inputs = SqliteApplicationBundleStore(s).read_inputs(
                    original_plan, ApplicationSubjectKind::contribution);
                require(inputs.inputs && inputs.inputs->current_contribution,
                        "Read the fixture's applied original");
                current = inputs.inputs->current_contribution->contribution.state;
            });
            require(current->conditions.application == core::ContributionApplication::applied &&
                        current->conditions.settlement == core::SettlementGate::clear &&
                        current->payment_evidence == core::PaymentEvidence::confirmed,
                    "Precondition: the original is applied, clear and confirmed");
            auto state = *current;
            state.conditions.settlement = v.gate;
            state.conditions.settlement_admission = v.admission;
            normal(f.work([&](auto context) -> QVariant {
                SqliteContributionRepository repository(context);
                auto tx = repository.begin();
                tx->update_state(f.cid, state);
                tx->commit();
                return 1;
            }));
            const auto c = f.command("acct012-bundle", f.refund("acct012-bundle-delivery",
                                                                core::ReceiptMoney{"5.00", "EUR"}),
                                     0);
            require(same_settlement(c.expected_contribution.conditions, v),
                    "Current contribution read for the bundle keeps the settlement admission");
            Effects effects;
            effects.apply(-75000, 0, {75000});
            const auto reply = f.refund_reply(c, quarter(), effects);
            require(reply.disposition == D::applied, "The applied input is refundable");
            const auto history = f.history();
            require(history && history->refunds.size() == 1, "Read back the recorded refund");
            const auto &bundle = history->refunds[0].application;
            require(bundle.intent.expected_contribution_state &&
                        same_settlement(bundle.intent.expected_contribution_state->conditions, v),
                    "Bundle intent keeps the exact settlement admission");
            require(bundle.contribution && same_settlement(bundle.contribution->before.conditions, v),
                    "Persisted contribution snapshot keeps the exact settlement admission");
        });
    }

  private:
    // PR1 E13 first quarter (refund entitlements l.86–93): Main -75000, score -10000000.
    static FinancialEntitlement quarter() {
        const auto q = fraction(1, 4);
        FinancialEntitlement p{fraction(0), fraction(5), q, false,
                               GroupedRefundEntitlement{{original, 1, CK::main_delta}, 1, 0, {},
                                                        {75000, 0}, fraction(75000), fraction(0),
                                                        -75000, 0},
                               {}};
        p.components = {{2, {original, 2, CK::score}, 0, 0, 10000000, -10000000, q,
                         fraction(10000000), fraction(0), false},
                        {3, {original, 3, CK::whole_count}, 0, 0, 0, 0, q, fraction(7, 4),
                         fraction(7, 4), false}};
        return p;
    }
};

QTEST_GUILESS_MAIN(Acct012StorageSettlementTests)
#include "storage_settlement_tests.moc"
