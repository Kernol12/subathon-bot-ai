// SPDX-License-Identifier: GPL-3.0-or-later
// Self-check of the revised RULES-007 fakes (776.56, 776.64, 776.65; I776FR-1). It passes at
// stage 1 and is test infrastructure, not part of the red: the stub never reaches these paths.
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

class Rules007FakeSelfCheck : public QObject {
    Q_OBJECT
  private slots:
    // L2 advance from the v23 base, and the owner's reopen through the hook vn() wires.
    void advanceReachesV24AndReopens() {
        Scenario s;
        (void)s.vn(); // Stage 1: the stub answers not_implemented; make() wires the hook.
        QCOMPARE(int(s.successor.advance(*s.writer, {})), int(ChainRefusal::none));
        QCOMPARE(s.scalar("SELECT max(version) FROM subathon_migration_history"), qint64(24));
    }
    // 776.64: staged groups get complete seed rows that satisfy every FK, and reset() by
    // milestone marks only that milestone's group.
    void seedGroupsSatisfyForeignKeysAndReset() {
        Scenario s;
        (void)s.vn();
        QCOMPARE(int(s.successor.advance(*s.writer, {})), int(ChainRefusal::none));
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
        (void)s.vn();
        QCOMPARE(int(s.successor.advance(*s.writer, {})), int(ChainRefusal::none));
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
