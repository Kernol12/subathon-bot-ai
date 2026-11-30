// SPDX-License-Identifier: GPL-3.0-or-later
// Self-check of the revised RULES-007 fakes (776.56, 776.64, 776.65; I776FR-1). It is test
// infrastructure, not part of the red, and must pass both at stage 1 (where the stub's vn()
// stops at not_implemented before advancing) and at implementation (where vn() advances).
#include "fixture.hpp"

namespace {
using namespace rules_007;
namespace sd = subathon::server::detail;

// Fixture vN as the compiled rules_007 list holds it.
MigrationStep fixture_vn() {
    const auto &compiled = sd::compiled_successor_catalog();
    require(std::holds_alternative<sd::CompiledSuccessorCatalog>(compiled), "List compiles");
    return std::get<sd::CompiledSuccessorCatalog>(compiled).manifest.steps.back();
}

qint64 head(Scenario &s) { return s.scalar("SELECT max(version) FROM subathon_migration_history"); }

// Brings `s` to fixture vN at either stage (I776FR-6): vn() wires the reopen hook and, once
// implemented, advances itself; the fake's advance runs only while the store is still at v23,
// so no second (verify-only) advance ever runs.
void at_vn(Scenario &s) {
    (void)s.vn();
    if (head(s) == 23)
        require(s.successor.advance(*s.writer, {}) == ChainRefusal::none,
                "The fake's L2 advance from v23 succeeds");
    require(head(s) == 24, "The store is at fixture vN (head 24) with the writer reopened");
}

class Rules007FakeSelfCheck : public QObject {
    Q_OBJECT
  private slots:
    // L2 advance from the v23 base, and the owner's reopen through the hook vn() wires.
    void advanceReachesV24AndReopens() {
        Scenario s;
        QCOMPARE(head(s), qint64(23));
        at_vn(s);
        QCOMPARE(head(s), qint64(24));
    }
    // 776.64: staged groups get complete seed rows that satisfy every FK, and reset() by
    // milestone marks only that milestone's group.
    void seedGroupsSatisfyForeignKeysAndReset() {
        Scenario s;
        at_vn(s);
        s.milestones.plan["src"] = {{"O1-src", "M1", 1}, {"O2-src", "M2", 2}};
        const auto staged = qt_test_support::run_work(
            *s.writer,
            [&](SqliteWorkContext ctx) {
                const auto session = ctx.begin();
                const auto groups = s.milestones.stage(session, {{"I", "R"}, "src", {}, "c", {}});
                session.commit();
                return QVariant(qint64(groups.size()));
            },
            10000);
        QVERIFY(staged.transaction == TransactionOutcome::committed && staged.value == 2);
        QCOMPARE(s.scalar("SELECT count(*) FROM subathon_milestone_groups"), qint64(2));
        QCOMPARE(s.scalar("SELECT count(*) FROM rules007_groups"), qint64(2));
        QCOMPARE(s.scalar("SELECT count(*) FROM pragma_foreign_key_check"), qint64(0));
        (void)s.reset({"M1"}, "r1");
        const auto state = [&](const char *occurrence) {
            return s.scalar("SELECT state FROM rules007_groups WHERE occurrence=?",
                            {QByteArray(occurrence)});
        };
        QCOMPARE(state("O1-src"), qint64(int(GroupState::reset)));
        QCOMPARE(state("O2-src"), qint64(int(GroupState::pending)));
    }
    // 776.65: recognition accepts the unchanged vN and refuses a changed one, including a
    // changed statement under the fixture ID (#943 E10 shape).
    void recognizeSeparatesUnchangedFromChanged() {
        Scenario s;
        at_vn(s);
        const auto vn = fixture_vn();
        QCOMPARE(vn.version, 24);
        const auto copy = [&](const char *suffix) {
            const auto path = s.path() + suffix;
            s.copy_store(s.path(), path);
            return path;
        };
        QCOMPARE(int(FakeSuccessorCatalog::recognize(copy(".same"), vn)),
                 int(MigrationReason::none));
        const MigrationStep changed{0,
                                    "rule-chain-state-changed",
                                    {"CREATE TABLE changed(x)"},
                                    {{"table", "changed", "changed", "CREATE TABLE changed(x)"}}};
        QCOMPARE(int(FakeSuccessorCatalog::recognize(
                     copy(".changed"), FakeSuccessorCatalog::manifest(changed).steps.back())),
                 int(MigrationReason::catalog_mismatch));
        auto same_id = vn;
        same_id.sql = {"CREATE TABLE changed(x)"};
        QCOMPARE(int(FakeSuccessorCatalog::recognize(copy(".same-id"), same_id)),
                 int(MigrationReason::catalog_mismatch));
    }
};
} // namespace

QTEST_GUILESS_MAIN(Rules007FakeSelfCheck)
#include "fake_self_check_tests.moc"
