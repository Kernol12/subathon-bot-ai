// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2, I1046-C1 and C1046-K-W: the modifier-capture reference budget.
#include "../modifier_005/fixture.hpp"
#include "../modifier_006/restart_cases.hpp"
#include "../support/fresh_head_fixture.hpp"
#include "../support/sas1_document.hpp"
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

// initial_main()'s configuration and head (modifier_005/fixture.hpp).
RetainedDocument configuration(const std::string &ref) {
    return {{RetainedKind::configuration, ref}, QByteArray::fromStdString(ref + "-data"), {}};
}
const ApplicationStateSnapshot initial_head{"main-before-A",
                                            finance::document(),
                                            "cfg-apply-A",
                                            finance::timer(finance::Life::Active, 3540000),
                                            0,
                                            {}};

// The modifier_005 OverrideCase: plan-A revision 1 and an authorized override candidate.
// Revised baseline 2 (1046.19): on the v26 head (fresh store), where W1 stages initial_main()'s
// configuration and head as the first write, so cfg-A follows it.
struct Override {
    Case c{fresh_head_fixture::production()};
    ModifierArrivalInput input = arrival_a();
    core::ApplicationPlan plan;

    Override() {
        c.db.write([](const auto &s) {
            fresh_head_fixture::initial(s, configuration("cfg-apply-A"), initial_head);
        });
        c.config("cfg-A");
        c.live_original();
        const auto receipt = c.original(input, award());
        auto [cid, state] = c.support(receipt);
        plan = initial_plan(
            c, selected(c.select(receipt, input.event, cid), plan_event(input, receipt, cid)),
            state);
        c.replace();
        c.config("cfg-override-A");
    }

    // Preconditions: head N = 1, and the v20 setup's head and configurations, byte for byte.
    void require_v20_pre_state() {
        require(c.db.rows("SELECT max(version) FROM subathon_migration_history") == SqlRows{{1}},
                "Precondition: the store is at catalog head 1");
        const auto head =
            c.read([](const auto &s) { return SqliteApplicationBundleStore(s).read_state(); });
        require(head && sas1_document::snapshot_difference(*head, initial_head, "head").isEmpty(),
                "Precondition: the head is initial_main()'s");
        for (const auto *ref : {"cfg-apply-A", "cfg-A", "cfg-override-A"})
            require(c.read([&](const auto &s) {
                return SqliteRetainedContextStore(s).find({RetainedKind::configuration, ref});
            }) == configuration(ref),
                    "Precondition: each configuration keeps its bytes");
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

// One reference change on the evidence (controls) or settlement admission. refs() makes an
// over-bound reference resource_limit and each empty decision reference invalid.
enum Case { policy_over, decision_over, both_empty, decision_empty, actor_empty, v1, v5 };
void change(core::ContributionConditions &c, bool settlement, int k) {
    const std::string decision = k == decision_over                       ? over_reference
                                 : k == both_empty || k == decision_empty ? ""
                                                                          : "decision";
    const std::string actor = k == both_empty || k == actor_empty ? "" : "actor";
    auto &policy = settlement ? c.settlement_admission.policy_ref : c.evidence_admission.policy_ref;
    if (k == v1 || k == v5) { // valid admissions: V5's empty policy_ref is charged required=false
        const auto &v = acct_012::vectors()[k == v1 ? 0 : 4];
        c.settlement = v.gate;
        c.settlement_admission = v.admission;
    } else if (k == policy_over)
        policy = over_reference;
    else if (settlement)
        c.settlement_admission.review_decision = core::SettlementReviewDecision{
            k == decision_over ? core::SettlementReviewChoice::await_settlement // as at 2c57cf50
                               : core::SettlementReviewChoice::accept_labelled_completion,
            decision, actor};
    else
        c.evidence_admission.review_decision = core::EvidenceReviewDecision{
            core::EvidenceReviewChoice::accept_labelled_report, decision, actor};
}
} // namespace

class Acct012ModifierBudgetSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void referenceBudget_data() {
        QTest::addColumn<bool>("settlement");
        QTest::addColumn<int>("change");
        QTest::addColumn<int>("expected");
        const auto limit = int(Failure::resource_limit), invalid = int(Failure::invalid);
        for (const bool settlement : {false, true}) {
            const QByteArray side = settlement ? "settlement-" : "evidence-control-";
            QTest::newRow(side + "policy-over") << settlement << int(policy_over) << limit;
            QTest::newRow(side + "decision-over") << settlement << int(decision_over) << limit;
            QTest::newRow(side + "both-empty") << settlement << int(both_empty) << invalid;
            QTest::newRow(side + "decision-empty") << settlement << int(decision_empty) << invalid;
            QTest::newRow(side + "actor-empty") << settlement << int(actor_empty) << invalid;
        }
        QTest::newRow("settlement-accepts-V1") << true << int(v1) << -1; // control
        QTest::newRow("settlement-accepts-V5") << true << int(v5) << -1; // control
    }

    // Evidence rows: controls. Settlement rows: refused or accepted as the evidence ones.
    void referenceBudget() {
        QFETCH(bool, settlement);
        QFETCH(int, change);
        QFETCH(int, expected);
        scenario([&] {
            Override x;
            x.require_v20_pre_state();
            auto next = x.candidate();
            ::change(next.captured.contribution_state.conditions, settlement, change);
            const auto want = expected < 0 ? ModifierRecalculationResult{} : Failure(expected);
            require(x.retain(next) == want,
                    "The reference is charged as the evidence equivalent is");
        });
    }

    // MODIFIER-006 A (#225): the saved bonus at a restart, on the same fresh store and W1 head.
    void modifierRestart_data() {
        QTest::addColumn<int>("row");
        for (std::size_t i = 0; i < modifier_006_fixture::rows.size(); ++i)
            QTest::newRow(modifier_006_fixture::rows[i].name) << int(i);
    }
    void modifierRestart() {
        QFETCH(int, row);
        scenario([&] {
            modifier_005_fixture::Case c{fresh_head_fixture::production()};
            c.db.write([](const auto &s) {
                fresh_head_fixture::initial(s, configuration("cfg-apply-A"), initial_head);
            });
            modifier_006_fixture::rows[std::size_t(row)].run(c);
        });
    }
};

QTEST_GUILESS_MAIN(Acct012ModifierBudgetSettlementTests)
#include "modifier_budget_settlement_tests.moc"
