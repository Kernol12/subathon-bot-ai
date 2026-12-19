// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) tests stage, PR1: row S1 (advisor 1046.6 K2). Eligibility Correction 1
// makes settlement_record_only a record-without-progression hold for status projections,
// like record_only_policy: a settlement record_only, clear, confirmed live input reports
// record_only from its owning evidence phase.
#include "../api_006/boundary_fixture.hpp"
#include "../support/fresh_head_fixture.hpp"

using namespace api_006_fixture;

namespace {
using S = intake::IntakeStatus;
using P = intake::Phase;

// The committed source fence after activation (as policy_tests.cpp live_source).
intake::Selection live_source(Fixture &f) {
    const auto rows = f.store.db.rows(
        "SELECT epoch,revision,policy_revision,generation FROM main.subathon_intake_sources "
        "WHERE installation=? AND provider=? AND account=? AND stream=?",
        {source.scope.installation, source.scope.provider, source.scope.account,
         source.scope.stream});
    require(rows.size() == 1 && rows.front().size() == 4, "Read exact committed source selection");
    const auto &row = rows.front();
    return {source.scope,
            {row[0].toLongLong(), row[1].toLongLong(), row[2].toLongLong(), row[3].toByteArray()},
            source.profile};
}

// PR-I2 X1-X4 (examples.md A): SE-accept is #1103's file policy with a synthetic R2-shaped ref and
// #371's refund_coverage_unverified reason on an unresolved gate.
const std::string r2 = "server-file/1/" + std::string(64, '0') + "/file";
core::SettlementAdmission
se_accept(core::UnresolvedSettlementReason reason =
              core::UnresolvedSettlementReason::refund_coverage_unverified) {
    return {core::SettlementPolicy::accept_provider_settlement, r2, reason, {}};
}

// The v26 production head with the reviewed api_006 head (80000/0/90), activated.
void live_v26(Fixture &f) {
    require(f.store.db.rows("SELECT max(version) FROM subathon_migration_history") == SqlRows{{29}},
            "Precondition: the store is at catalog head 29");
    f.store.head(80000, 0, 90);
    require(f.activate(baseline(intake::CatchUpMode::automatic)).status == S::committed,
            "Precondition: the qualified first-connect cut commits");
}

// What each SQL carrier holds for the one live item, read through its normal entry point: the
// retained plan revision, the current contribution and its support anchor (bundle inputs), and,
// once applied, the bundle intent and its contribution snapshot.
struct Stored {
    core::ContributionConditions plan, current, support;
    std::optional<core::ContributionConditions> intent, snapshot;
};
Stored stored(Fixture &f) {
    const auto refs = f.store.db.rows("SELECT plan_ref FROM main.subathon_plan_headers");
    require(refs.size() == 1, "Exactly one retained plan");
    const auto ref = refs.front().front().toByteArray().toStdString();
    Stored out;
    f.store.db.write([&](const auto &s) {
        const auto plan = SqliteApplicationPlanStore(s).find(ref);
        require(plan && plan->revisions.size() == 1, "Read back the retained plan");
        out.plan = plan->revisions[0].captured.contribution_state.conditions;
        const SqliteApplicationBundleStore bundles(s);
        const auto inputs = bundles.read_inputs({ref, 1}, ApplicationSubjectKind::contribution);
        require(
            inputs.inputs && inputs.inputs->current_contribution &&
                inputs.inputs->current_contribution->support_anchor.observation.support_conditions,
            "Read back the current contribution and its support anchor");
        const auto &c = *inputs.inputs->current_contribution;
        out.current = c.contribution.state.conditions;
        out.support = *c.support_anchor.observation.support_conditions;
        if (const auto recorded = bundles.lookup({"api006.intake", ref})) {
            if (recorded->intent.expected_contribution_state)
                out.intent = recorded->intent.expected_contribution_state->conditions;
            if (recorded->contribution)
                out.snapshot = recorded->contribution->before.conditions;
        }
    });
    return out;
}
bool keeps(const core::ContributionConditions &c, const core::SettlementAdmission &a) {
    return c.settlement == core::SettlementGate::unresolved && c.settlement_admission == a;
}
std::set<core::ContributionBlocker> blockers(const core::ContributionConditions &c) {
    return core::assess_contribution_eligibility({core::PaymentEvidence::confirmed, c}).blockers;
}
} // namespace

class Acct012StatusSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void s1SettlementRecordOnlyReportsRecordOnly() {
        check([] {
            // Revised baseline (1046.17): the v26 production head shape in place of the v20
            // closure; the v20 setup's head is a precondition.
            Fixture f(fresh_head_fixture::production());
            require(f.store.db.rows("SELECT max(version) FROM subathon_migration_history") ==
                        SqlRows{{29}},
                    "Precondition: the store is at catalog head 29");
            f.store.head(80000, 0, 90);
            require(f.activate(baseline(intake::CatchUpMode::automatic)).status == S::committed,
                    "Qualified first-connect cut commits on a fresh installed store");
            f.settlement_admission = {core::SettlementPolicy::record_only,
                                      "settlement-policy-se-r1",
                                      core::UnresolvedSettlementReason::unclassified,
                                      {}};
            const auto live = item("L");
            const auto selection = live_source(f);
            const auto receipt = f.phase(live.key, P::receipt, live, {}, {}, selection);
            Fixture::result(receipt, S::committed, "Live receipt phase commits its receipt");
            storage::finance::normal(receipt.work);
            const auto evidence = f.phase(live.key, P::evidence, {}, {}, {}, selection);
            Fixture::result(evidence, S::record_only,
                            "Settlement record_only (gate clear, evidence confirmed) projects "
                            "record_only, like record_only_policy");
            storage::finance::normal(evidence.work);
        });
    }

    // X1 (intended red; eligibility Correction 1 table row 1, "Admission never sets the gate to
    // clear"; SQL Correction 1 "must round-trip"): the admitted SE tip is credited, and every SQL
    // carrier keeps the exact admission with the gate unresolved.
    void x1SeAcceptCredits() {
        check([] {
            Fixture f(fresh_head_fixture::production());
            live_v26(f);
            f.settlement = core::SettlementGate::unresolved;
            f.settlement_admission = se_accept();
            f.requested_ms = 5000;
            const auto live = item("L");
            f.arm_award(live, 5000);
            const auto out = f.submit(live, live_source(f));
            require(out.status == S::applied, "X1: the admitted SE tip is credited");
            f.store.head(85000, 0, 90);
            const auto s = stored(f);
            require(keeps(s.plan, se_accept()) && keeps(s.current, se_accept()) &&
                        keeps(s.support, se_accept()),
                    "X1: plan revision, current contribution and support keep SE-accept, "
                    "unresolved");
            require(s.intent && keeps(*s.intent, se_accept()) && s.snapshot &&
                        keeps(*s.snapshot, se_accept()),
                    "X1: the bundle intent and its contribution snapshot keep SE-accept");
        });
    }

    // X2 control (1103.1 Q3; C1046-L2 "a default admission writes as today"): the resolver
    // refused, so the default admission holds the tip with settlement_review_required.
    void x2DefaultAdmissionHeldControl() {
        check([] {
            Fixture f(fresh_head_fixture::production());
            live_v26(f);
            f.settlement = core::SettlementGate::unresolved;
            f.requested_ms = 5000;
            const auto live = item("L");
            f.arm_award(live, 5000);
            require(f.submit(live, live_source(f)).status != S::applied,
                    "X2: the default admission is not credited");
            f.store.head(80000, 0, 90);
            f.no_award();
            require(blockers(stored(f).current) ==
                        std::set{core::ContributionBlocker::settlement_review_required},
                    "X2: held with exactly settlement_review_required");
        });
    }

    // X3 (intended red; Correction 1 rule 1): SE-accept with reason unclassified is held, and the
    // carriers keep its exact admission.
    void x3UnclassifiedHeld() {
        check([] {
            Fixture f(fresh_head_fixture::production());
            live_v26(f);
            const auto admission = se_accept(core::UnresolvedSettlementReason::unclassified);
            f.settlement = core::SettlementGate::unresolved;
            f.settlement_admission = admission;
            f.requested_ms = 5000;
            const auto live = item("L");
            f.arm_award(live, 5000);
            require(f.submit(live, live_source(f)).status != S::applied,
                    "X3: an unclassified reason is not credited");
            f.store.head(80000, 0, 90);
            f.no_award();
            const auto s = stored(f);
            require(keeps(s.plan, admission) && keeps(s.current, admission) &&
                        keeps(s.support, admission),
                    "X3: the carriers keep the exact unclassified SE-accept admission");
            require(blockers(s.current) ==
                        std::set{core::ContributionBlocker::settlement_review_required},
                    "X3: held with exactly settlement_review_required");
        });
    }

    // X4 (intended red; SQL Correction 1, the bundle snapshot round-trips): after X1's credit a
    // new writer replays the same item exactly, with no second credit.
    void x4ReplayAfterReopenCreditsOnce() {
        check([] {
            Fixture f(fresh_head_fixture::production());
            live_v26(f);
            f.settlement = core::SettlementGate::unresolved;
            f.settlement_admission = se_accept();
            f.requested_ms = 5000;
            const auto live = item("L");
            f.arm_award(live, 5000);
            (void)f.submit(live, live_source(f));
            f.store.db.reopen(work_profile);
            require(f.submit(live, live_source(f)).status == S::exact_replay,
                    "X4: the reopened writer replays the item exactly");
            f.store.head(85000, 0, 90);
            require(f.store.db.rows("SELECT count(*) FROM main.subathon_app_contributions") ==
                        SqlRows{{1}},
                    "X4: exactly one credited contribution snapshot");
        });
    }

    // C1046-STATUS (intended red; 1046.12 Q11): pending_review takes precedence over
    // settlement_record_only. The support carrier keeps both holds.
    void c1046StatusPendingReviewOverRecordOnly() {
        check([] {
            Fixture f(fresh_head_fixture::production());
            live_v26(f);
            f.ordinary_review = true;
            f.settlement_admission = {core::SettlementPolicy::record_only,
                                      "settlement-policy-se-r12",
                                      core::UnresolvedSettlementReason::unclassified,
                                      {}};
            const auto live = item("L");
            const auto selection = live_source(f);
            const auto receipt = f.phase(live.key, P::receipt, live, {}, {}, selection);
            Fixture::result(receipt, S::committed, "Live receipt phase commits its receipt");
            storage::finance::normal(receipt.work);
            const auto evidence = f.phase(live.key, P::evidence, {}, {}, {}, selection);
            const auto result = Fixture::result(
                evidence, S::pending_review,
                "Review pending with settlement record_only projects pending_review");
            storage::finance::normal(evidence.work);
            std::optional<core::ContributionConditions> support;
            storage::finance::normal(qt_test_support::run_work(
                f.store.db.writer(),
                [&](SqliteWorkContext context) -> QVariant {
                    SqliteContributionRepository repository(context);
                    auto tx = repository.begin();
                    const auto record = tx->find_receipt(result.attempt->receipt);
                    if (record && record->observation.support_conditions)
                        support = record->observation.support_conditions;
                    tx->commit();
                    return 1;
                },
                10000));
            const std::set both{core::ContributionBlocker::review_pending,
                                core::ContributionBlocker::settlement_record_only};
            require(support && std::ranges::includes(blockers(*support), both),
                    "The stored support conditions carry review_pending and "
                    "settlement_record_only");
        });
    }
};

QTEST_GUILESS_MAIN(Acct012StatusSettlementTests)
#include "status_settlement_tests.moc"
