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

#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTest>
#include <algorithm>
#include <tuple>

#ifdef SUBATHON_RULES_007_RELEASES
#include "v25_entry.hpp"
#endif

namespace {
namespace sd = subathon::server::detail;
namespace r7 = rules_007_successor;

using Object = std::tuple<QString, QString, QString, QString>; // type, name, table, sql ("" = NULL)

QString text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

using namespace rules_007;

// Fixture vN as the compiled rules_007 list holds it.
MigrationStep fixture_step(qsizetype version) {
    const auto &compiled = sd::compiled_successor_catalog();
    require(std::holds_alternative<sd::CompiledSuccessorCatalog>(compiled), "List compiles");
    return std::get<sd::CompiledSuccessorCatalog>(compiled).manifest.steps.at(version - 1);
}
MigrationStep fixture_vn() { return fixture_step(per_list(3, 25)); }

qint64 head(Scenario &s) { return s.scalar("SELECT max(version) FROM subathon_migration_history"); }

// Brings `s` to fixture vN at either stage (I776FR-6): vn() wires the reopen hook and, once
// implemented, advances itself; the fake's advance runs only while the store is still at v23,
// so no second (verify-only) advance ever runs.
void at_vn(Scenario &s) {
    (void)s.vn();
    if (head(s) == per_list(1, 23))
        require(s.successor.advance(*s.writer, {}) == ChainRefusal::none,
                "The fake's L2 advance from v23 succeeds");
    require(head(s) == per_list(3, 25), "The store is at fixture vN with the writer reopened");
}

#ifdef SUBATHON_RULES_007_RELEASES
// The objects of version 1 on the tables that `owned` names, as an earlier step added them.
std::vector<Object> release_objects(const std::function<bool(const QString &)> &owned) {
    std::vector<Object> out;
    for (const auto &o : sd::sqlite_successor_catalog().entries[0].projection)
        if (owned(text(o.table_name)))
            out.emplace_back(text(o.type), text(o.name), text(o.table_name),
                             o.sql ? text(*o.sql) : QString());
    return out;
}
// The real advance from a stopped version `from`, with the recognition of its open {attempts, SQL
// bytes, rows, cells, value bytes}, what the writer and the rule host accept there, and the reopen
// by its owner. Only version 3 is the last one and starts the host.
void advance_from(int from, const QString &stopped, const std::array<qsizetype, 5> &charge) {
    const storage_003_fixture::DisposableFile file;
    require(QFile::copy(stopped, file.path()), "Copy the stopped store");
    if (from == 2)
        add_effects(file);
    const auto before = picture(file.path());
    SqliteWriter writer;
    FakeSuccessorCatalog port;
    FakeArrivals arrivals;
    FakeActions actions;
    FakeMilestones milestones;
    port.reopen = [&] {
        require(writer.open(file.path(), storage_003_fixture::setup_profile) == StorageError::none,
                "The owner opens the store");
    };
    const auto expect_open = [&](int version) {
        bool release = false, rules = true;
        storage_035_fixture::in_session(writer, [&](const auto &s) {
            release = sd::CatalogWriterAccess::verified_release(s);
            rules = sd::CatalogWriterAccess::verified_rules007(s);
        });
        require(
            storage_035_fixture::head(writer) == version && release == (version != 2) && !rules,
            QString("Version %1 governs, and only the versions 1 and 3 are releases").arg(version));
        RuleChainHost host(writer, "I", HostPorts{arrivals, actions, milestones, nullptr});
        require(host.start() ==
                    (version == 3 ? ChainRefusal::none : ChainRefusal::unsupported_version),
                "The host starts on the last version alone");
    };
    port.reopen();
    require(storage_035_fixture::Fixture::recognition_charge(writer) == charge,
            QString("The exact recognition charge of version %1").arg(from));
    expect_open(from);
    require(picture(file.path()) == before, "The open changes nothing");
    expect_head(file.path(), from);
    require(port.advance(writer, {}) == ChainRefusal::none && port.applied == 3 - from &&
                port.reopened == (from == 3 ? 0 : 1),
            "The later steps alone, and a reopen only after an applied commit");
    expect_open(3);
    expect_advanced(file.path(), before.tables);
}
#endif

class Rules007SuccessorFixture : public QObject {
    Q_OBJECT
  private slots:
    // K19 (revised baseline 776.79): the rates copy at v24, then vN at v25 by L2, both under the
    // reserved prefix, accepted by the shipped literal check of the fixture build.
    // #738: on format 2, release 1 and the two steps with the synthetic tables. The first and the
    // last version are the releases, each named apart from its entry.
    void listIsRatesCopyThenVn() {
        const auto &list = sd::sqlite_successor_catalog();
#ifdef SUBATHON_RULES_007_RELEASES
        expect_rules_list();
#else
        QCOMPARE(list.entries.size(), std::size_t{2});
        QCOMPARE(list.entries[0].version, sd::sqlite_v23_step_data().version + 1);
        QVERIFY(list.entries[0].id == r7::rates_copy_id);
        QCOMPARE(list.entries[1].version, sd::sqlite_v23_step_data().version + 2);
        QVERIFY(list.entries[1].id == r7::vn_id && list.entries[1].id.starts_with("fixture-"));
#endif
        QVERIFY(sd::check_successor_literals(list));
    }
    // K19 drift row (V776K-1): the v24 copy under the shipped rates ID, with its full projection,
    // has the shipped rates v24 step digest, so its statement and projection equal the
    // production entry byte for byte.
    // #738: on format 2 no step is the rates entry any more. Its objects are those of release 1
    // without the tables of the versions 25 to 38, and its statement makes the same table there.
    void ratesCopyMatchesShippedRatesV24() {
#ifdef SUBATHON_RULES_007_RELEASES
        const auto expected = scene_publications_v38::history38().at(23);
        QCOMPARE(expected[1].toString(), QString("rate-sync-publications-v1"));
        const QString rates = "subathon_rate_sync_publication_occurrences";
        MigrationStep step{24, expected[1].toString(), {text(rates_015::statement)}, {}};
        const QRegularExpression later(
            "^subathon_(rule_(chain_\\w+|intake)|restore(_marker)?s|(app_contribution|contribution|"
            "observation|plan_revision)_settlements|identity_\\w+|intake_(holds|payment_keys)|"
            "twitch_management_audit|overlay_\\w+|scene_\\w+|reporting_currency|manual_history|"
            "history_days|rate_sync_state|setup_sections|timer_adjustments)$");
        for (const auto &o : domain::frozen().objects)
            if (!later.match(QString(o[2].bytes)).hasMatch())
                step.expected_schema.append({QString(o[0].bytes), QString(o[1].bytes),
                                             QString(o[2].bytes),
                                             o[3].type == 'n' ? std::nullopt : std::optional {
                                                 QString(o[3].bytes)
                                             }});
        QCOMPARE(step.expected_schema.size(), qsizetype{297});
        QCOMPARE(subathon::server::migration_content_sha256(step), expected[2].toByteArray());
        QCOMPARE(expected[2].toByteArray().toHex(),
                 "add365e2e34bca62754db656035a1f0599365809f292bb8fea4a8ea9a5bb8f3a");
        const auto made = release_objects([&](const auto &table) { return table == rates; });
        QCOMPARE(made.size(), std::size_t{3});
        QVERIFY(1 == std::ranges::count(made,
                                        Object{"table", rates, rates, text(rates_015::statement)}));
#else
        auto step = fixture_step(24);
        QCOMPARE(step.expected_schema.size(), qsizetype{297});
        step.id = text(sd::rates_v24_identity.id);
        QCOMPARE(subathon::server::migration_content_sha256(step).toHex(),
                 QByteArray(sd::rates_v24_identity.step_sha256_hex.data(), 64));
#endif
    }
    // K19 drift row (776.84, 776.87, 776.89): the production-side fixture vN identity constant
    // equals the compiled fixture vN entry: version, ID, and the .toHex() of the step digest
    // derived in code. Red while the constant is the tests-stage stub.
    void fixtureVnIdentityConstantMatchesDerivedSeal() {
#ifdef SUBATHON_RULES_007_RELEASES
        const sd::SuccessorIdentity identity{
            3, "fixture-rules-owners",
            "a61b676bd1d67b5f976ade7d8ed92e11e97d3be7db69b0887cd68add5eccdfaf"};
#else
        const auto &identity = sd::rules007_fixture_vn_identity;
#endif
        const auto vn = fixture_vn();
        QCOMPARE(identity.version, vn.version);
        QCOMPARE(text(identity.id), vn.id);
        QCOMPARE(
            QByteArray(identity.step_sha256_hex.data(), qsizetype(identity.step_sha256_hex.size())),
            subathon::server::migration_content_sha256(vn).toHex());
    }
    // The drift gate's reference: the intended RULES-007 statements come first, then the four
    // synthetic owner tables, and nothing else.
    void statementsAreVnThenSyntheticOwners() {
#ifdef SUBATHON_RULES_007_RELEASES
        const auto entries = sd::sqlite_successor_catalog().entries;
        QCOMPARE(entries.size(), std::size_t{3});
        QCOMPARE(r7::vn_statements.size(), std::size_t{18});
        for (const auto sql : r7::vn_statements)
            QVERIFY(std::ranges::count(entries[0].statements, sql) == 1 &&
                    std::ranges::count(entries[0].projection, sql, &sd::V23SchemaObject::sql) == 1);
        QVERIFY(std::ranges::equal(
            entries[1].statements,
            std::array<std::string_view, 1>{
                "CREATE TABLE rules007_effects(rule BLOB NOT NULL, event BLOB NOT NULL, ms INTEGER "
                "NOT NULL CHECK(ms<>13))"}));
        QVERIFY(std::ranges::equal(
            entries[2].statements,
            std::array<std::string_view, 3>{
                "CREATE TABLE rules007_modifiers(name BLOB NOT NULL, active INTEGER NOT NULL)",
                "CREATE TABLE rules007_jobs(job BLOB NOT NULL)",
                "CREATE TABLE rules007_groups(source BLOB NOT NULL, occurrence BLOB NOT NULL, "
                "queue_order INTEGER NOT NULL, state INTEGER NOT NULL)"}));
#else
        QCOMPARE(sd::sqlite_successor_catalog().entries.size(), std::size_t{2});
        const auto statements = sd::sqlite_successor_catalog().entries.back().statements;
        QCOMPARE(statements.size(), r7::vn_statements.size() + r7::synthetic_statements.size());
        QVERIFY(std::ranges::equal(statements.first(r7::vn_statements.size()), r7::vn_statements));
        QVERIFY(std::ranges::equal(statements.last(r7::synthetic_statements.size()),
                                   r7::synthetic_statements));
#endif
    }
    // L3/L4: the derived digest, prefix, limits and allowance equal the shipped compiler's.
    void shippedCompilerAcceptsTheSeal() {
        const auto compiled = sd::compile_successor_catalog(sd::sqlite_successor_catalog());
        QVERIFY2(std::holds_alternative<sd::CompiledSuccessorCatalog>(compiled),
                 "compile_successor_catalog refused the rules_007 fixture list");
        const auto &manifest = std::get<sd::CompiledSuccessorCatalog>(compiled).manifest;
        QCOMPARE(manifest.steps.size(), per_list<qsizetype>(3, 25));
        QCOMPARE(manifest.steps.back().id,
                 per_list(QString("fixture-rules-owners"), text(r7::vn_id)));
    }
    // Each entry's projection beyond its predecessor's is exactly what SQLite records for that
    // entry's statements (I776K-11 for the v24 copy).
    void projectionMatchesSqliteSchema_data() {
        QTest::addColumn<int>("entry");
        QTest::newRow("v24 rates copy") << 0;
        QTest::newRow("v25 vN") << 1;
    }
    void projectionMatchesSqliteSchema() {
        QFETCH(int, entry);
        const auto &entries = sd::sqlite_successor_catalog().entries;
        QCOMPARE(entries.size(), per_list<std::size_t>(3, 2));
#ifdef SUBATHON_RULES_007_RELEASES
        // Version 1 has the objects of the old entry, and the next step adds its own.
        const auto &step = entries[std::size_t(entry) + 1];
        const auto base = entries[std::size_t(entry)].projection;
        std::vector<std::string_view> statements{rates_015::statement};
        auto expected = release_objects([&](const auto &table) {
            return entry == 0 ? table == "subathon_rate_sync_publication_occurrences"
                              : rules_007_v25::v25_table(table);
        });
        if (entry == 1)
            statements.assign(r7::vn_statements.begin(), r7::vn_statements.end());
        QCOMPARE(expected.size(), std::size_t(entry == 0 ? 3 : 41));
        statements.insert(statements.end(), step.statements.begin(), step.statements.end());
#else
        const auto &step = entries[std::size_t(entry)];
        const auto statements = step.statements;
        std::vector<Object> expected;
        const auto base =
            entry == 0 ? sd::sqlite_v23_step_data().projection : entries[0].projection;
#endif
        for (const auto &o : step.projection) {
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
            for (const auto sql : statements)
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
    void advanceReachesV25AndReopens() {
        Scenario s;
        QCOMPARE(head(s), per_list<qint64>(1, 23));
        at_vn(s);
        QCOMPARE(head(s), per_list<qint64>(3, 25));
#ifdef SUBATHON_RULES_007_RELEASES
        const auto last = s.path() + ".last";
        s.copy_store(s.path(), last);
        advance_from(1, v23_base(), {6, 661, 412, 4912, 470'676});
        advance_from(2, v23_base(), {6, 661, 414, 4931, 471'217});
        advance_from(3, last, {6, 661, 418, 4974, 472'412});
#endif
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
        QCOMPARE(vn.version, per_list(3, 25));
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

#ifdef SUBATHON_RULES_007_RELEASES
QTEST_GUILESS_MAIN(Rules007SuccessorFixture)
#else
// #738: as a child of the programs on format 2 it writes the stopped v23 store that a Scenario has
// before its first step, for the state format, document, Main and score track of the arguments.
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 7 && qstrcmp(argv[1], "--export-v23") == 0) {
        using namespace subathon::core;
        const auto hex = [&](int i) { return QByteArray::fromHex(argv[i]).toStdString(); };
        ApplicationStateSnapshot head{
            "A",
            {hex(3), QByteArray::fromHex(argv[4])},
            "W",
            {TimerLifecycle::Active, CountdownPhase::Main, QByteArray(argv[5]).toLongLong(), 0, false},
            0,
            {}};
        if (qstrcmp(argv[6], "1") == 0)
            head.balances = {{ApplicationBalanceKind::score, "track-a", 0}};
        const storage_003_fixture::DisposableFile base;
        build_v23_base(base, head);
        Scenario s({}, base.path());
        s.copy_store(s.path(), QString::fromLocal8Bit(argv[2]));
        return 0;
    }
    Rules007SuccessorFixture tests;
    return QTest::qExec(&tests, argc, argv);
}
#endif
#include "successor_fixture_tests.moc"
