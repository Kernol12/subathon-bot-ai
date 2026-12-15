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
                        SqlRows{{26}},
                    "Precondition: the store is at catalog head 26");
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
};

QTEST_GUILESS_MAIN(Acct012StatusSettlementTests)
#include "status_settlement_tests.moc"
