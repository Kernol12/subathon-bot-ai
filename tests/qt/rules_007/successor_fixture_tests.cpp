// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 fixture successor list checks (advisor 776.60). Built with
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG and the real leaf, so sqlite_successor_catalog() is the
// rules_007 list (successor/successor_fixture_entries.inc).
// The last three cases self-check the revised fakes (776.56, 776.64, 776.65; I776FR-1, moved
// here under 776.67). They are test infrastructure, not part of the red, and must pass both at
// stage 1 (where the stub's vn() stops at not_implemented before advancing) and at
// implementation (where vn() advances).
#include "fixture.hpp"
#include "sqlite_successor_catalog.hpp"
#include "successor/rule_chain_vn_ddl.hpp"

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTest>
#include <algorithm>
#include <tuple>

namespace {
namespace sd = subathon::server::detail;
namespace r7 = rules_007_successor;

using Object = std::tuple<QString, QString, QString, QString>; // type, name, table, sql ("" = NULL)

QString text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

using namespace rules_007;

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

class Rules007SuccessorFixture : public QObject {
    Q_OBJECT
  private slots:
    // L2 and L1: one entry at the highest version (v23) plus one, under the reserved prefix,
    // accepted by the shipped literal check of the fixture build.
    void listIsOneFixtureEntryAfterV23() {
        const auto &list = sd::sqlite_successor_catalog();
        QCOMPARE(list.entries.size(), std::size_t{1});
        const auto &entry = list.entries.front();
        QCOMPARE(entry.version, sd::sqlite_v23_step_data().version + 1);
        QVERIFY(entry.id == r7::vn_id && entry.id.starts_with("fixture-"));
        QVERIFY(sd::check_successor_literals(list));
    }
    // The drift gate's reference: the intended RULES-007 statements come first, then the four
    // synthetic owner tables, and nothing else.
    void statementsAreVnThenSyntheticOwners() {
        QCOMPARE(sd::sqlite_successor_catalog().entries.size(), std::size_t{1});
        const auto statements = sd::sqlite_successor_catalog().entries.front().statements;
        QCOMPARE(statements.size(), r7::vn_statements.size() + r7::synthetic_statements.size());
        QVERIFY(std::ranges::equal(statements.first(r7::vn_statements.size()), r7::vn_statements));
        QVERIFY(std::ranges::equal(statements.last(r7::synthetic_statements.size()),
                                   r7::synthetic_statements));
    }
    // L3/L4: the derived digest, prefix, limits and allowance equal the shipped compiler's.
    void shippedCompilerAcceptsTheSeal() {
        const auto compiled = sd::compile_successor_catalog(sd::sqlite_successor_catalog());
        QVERIFY2(std::holds_alternative<sd::CompiledSuccessorCatalog>(compiled),
                 "compile_successor_catalog refused the rules_007 fixture list");
        const auto &manifest = std::get<sd::CompiledSuccessorCatalog>(compiled).manifest;
        QCOMPARE(manifest.steps.size(), qsizetype{24});
        QCOMPARE(manifest.steps.back().id, text(r7::vn_id));
    }
    // The projection beyond v23 is exactly what SQLite records for the vN statements.
    void projectionMatchesSqliteSchema() {
        QCOMPARE(sd::sqlite_successor_catalog().entries.size(), std::size_t{1});
        std::vector<Object> expected;
        const auto base = sd::sqlite_v23_step_data().projection;
        for (const auto &o : sd::sqlite_successor_catalog().entries.front().projection) {
            const bool in_base = std::ranges::any_of(base, [&](const sd::V23SchemaObject &b) {
                return b.type == o.type && b.name == o.name && b.table_name == o.table_name &&
                       b.sql == o.sql;
            });
            if (!in_base)
                expected.emplace_back(text(o.type), text(o.name), text(o.table_name),
                                      o.sql ? text(*o.sql) : QString());
        }
        std::vector<Object> actual;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "rules007_successor_fixture");
            db.setDatabaseName(":memory:");
            QVERIFY(db.open());
            QSqlQuery query(db);
            for (const auto sql : sd::sqlite_successor_catalog().entries.front().statements)
                QVERIFY2(query.exec(text(sql)), qPrintable(query.lastError().text()));
            QVERIFY(query.exec("SELECT type,name,tbl_name,sql FROM sqlite_schema"));
            while (query.next())
                actual.emplace_back(
                    query.value(0).toString(), query.value(1).toString(), query.value(2).toString(),
                    query.value(3).isNull() ? QString() : query.value(3).toString());
        }
        QSqlDatabase::removeDatabase("rules007_successor_fixture");
        std::ranges::sort(expected);
        std::ranges::sort(actual);
        QCOMPARE(actual.size(), expected.size());
        QVERIFY(actual == expected);
    }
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

QTEST_GUILESS_MAIN(Rules007SuccessorFixture)
#include "successor_fixture_tests.moc"
