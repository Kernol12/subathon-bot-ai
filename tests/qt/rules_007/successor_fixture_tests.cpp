// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 fixture successor list checks (advisor 776.60). Built with
// SUBATHON_SUCCESSOR_FIXTURE_CATALOG and the real leaf, so sqlite_successor_catalog() is the
// rules_007 list (successor/successor_fixture_entries.inc).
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
};
} // namespace

QTEST_GUILESS_MAIN(Rules007SuccessorFixture)
#include "successor_fixture_tests.moc"
