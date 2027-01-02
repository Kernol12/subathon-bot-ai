// SPDX-License-Identifier: GPL-3.0-or-later
#include "../storage_003/release_store.hpp"

namespace {
using namespace storage_003_fixture;

constexpr auto allocator = "SELECT last_allocated FROM main.subathon_contribution_allocator "
                           "WHERE singleton=1";
constexpr auto allocate = "UPDATE main.subathon_contribution_allocator "
                          "SET last_allocated=X'000000000000002A' WHERE singleton=1";
constexpr auto reserved_delete =
    "WITH chosen(v) AS (VALUES(1)) DELETE FROM main.[Subathon_Migration_History] "
    "WHERE version IN (SELECT v FROM chosen)";
constexpr auto schema_query =
    "SELECT type,name,tbl_name,sql FROM main.sqlite_schema ORDER BY type,name";
constexpr auto allocator_bad =
    "UPDATE main.subathon_contribution_allocator SET last_allocated=X'01' WHERE singleton=1";
constexpr auto ordinary_alias =
    "UPDATE main.subathon_contribution_allocator AS subathon_catalog "
    "SET last_allocated=CASE WHEN 'subathon_migration_history'='subathon_migration_history' "
    "THEN X'000000000000002A' ELSE NULL END WHERE subathon_catalog.singleton=1";
constexpr auto ordinary_with = "WITH subathon_catalog(v) AS (VALUES(X'000000000000002A')) "
                               "UPDATE main.subathon_contribution_allocator SET last_allocated="
                               "(SELECT v FROM subathon_catalog) WHERE singleton=1";

SqlRows read(const DisposableFile &file, const QString &sql) {
    SqliteReader reader;
    require(reader.open(file.path()) == StorageError::none, "Independent reader opens fixture");
    const auto result = reader.read({sql, {}}, 1024);
    require(result.error == StorageError::none, "Independent reader executes selected query");
    return result.rows;
}

void expect_snapshot(const DisposableFile &file, const SqlRows &schema) {
    release::require_store(file.path(), 1); // the header, the one history row and the schema
    expect_rows(read(file, schema_query), schema, "The schema before the row");
}

void open(SqliteWriter &writer, const DisposableFile &file, StorageLimits limits = setup_profile) {
    require(writer.open(file.path(), limits) == StorageError::none, "Normal writer opens fixture");
}

void drain(SqliteWriter &writer) {
    auto done = std::make_shared<bool>(false);
    require(writer.shutdown([done] { *done = true; }) == StorageError::none &&
                QTest::qWaitFor([done] { return *done; }, 10000),
            "Shutdown drains all accepted items and closes the writer");
}

MigrationManifest other_target(const QString &target) {
    auto manifest = compiled_successor();
    if (target == "predecessor")
        return milestone_slot_interruption_repository_manifest();
    if (target == "noncanonical") {
        manifest.steps.back().id = "storage-033-noncanonical";
    } else {
        const auto schema = manifest.steps.back().expected_schema;
        manifest.steps.append({23, "storage-033-successor", {"SELECT 1"}, schema});
        manifest.supported_starting_versions.append(23);
    }
    return manifest;
}

struct QueueReceipt {
    QList<MigrationResult> migrations;
    QList<WriteResult> batches;
    int probes{0};
};

void denied_statements() {
    QTest::addColumn<QString>("sql");
    QTest::newRow("create") << QString(
        "CREATE TABLE IF NOT EXISTS subathon_contribution_allocator(x INTEGER)");
    QTest::newRow("temp-table") << QString("CREATE TEMP TABLE storage_033_probe(x INTEGER)");
    QTest::newRow("temp-trigger") << QString(
        "CREATE TEMP TRIGGER storage_033_probe AFTER UPDATE ON "
        "main.subathon_contribution_allocator BEGIN SELECT 1; END");
    QTest::newRow("drop") << QString("DROP TABLE IF EXISTS storage_033_missing");
    QTest::newRow("alter") << QString(
        "ALTER TABLE main.subathon_contribution_allocator ADD COLUMN extra INTEGER");
    QTest::newRow("attach") << QString("ATTACH DATABASE ':memory:' AS storage_033_probe");
    QTest::newRow("detach") << QString("DETACH DATABASE storage_033_probe");
    QTest::newRow("cte-delete") << QString(reserved_delete);
    QTest::newRow("double-quoted")
        << QString("UPDATE \"main\".\"SUBATHON_CATALOG\" SET catalog_format=1 WHERE singleton=1");
    QTest::newRow("single-quoted")
        << QString("UPDATE 'subathon_catalog' SET catalog_format=1 WHERE singleton=1");
    QTest::newRow("backtick") << QString(
        "DELETE FROM main.`Subathon_Migration_History` WHERE version=1");
    QTest::newRow("insert") << QString("INSERT INTO main.subathon_migration_history VALUES "
                                       "(23,'storage-033-probe',zeroblob(32))");
    QTest::newRow("replace") << QString(
        "REPLACE INTO main.subathon_catalog VALUES (1,1,'subathon.sqlite-store')");
    QTest::newRow("zero-row-update")
        << QString("UPDATE main.subathon_catalog SET catalog_format=2 WHERE singleton=99");
    QTest::newRow("insert-or-ignore") << QString(
        "INSERT OR IGNORE INTO main.subathon_catalog VALUES (1,2,'subathon.sqlite-store')");
    QTest::newRow("update-or-abort")
        << QString("UPDATE OR ABORT main.subathon_catalog SET catalog_format=1 WHERE singleton=1");
    QTest::newRow("cte-upsert") << QString(
        "WITH proposed(v) AS (VALUES(1)) INSERT INTO main.subathon_catalog "
        "SELECT 1,v,'subathon.sqlite-store' FROM proposed WHERE 1 "
        "ON CONFLICT(singleton) DO UPDATE SET catalog_format=excluded.catalog_format");
}
} // namespace

class Storage033WriterPolicyTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void governedBatch_data() { denied_statements(); }

    void governedBatch() {
        QFETCH(QString, sql);
        check([&] {
            DisposableFile file;
            create_release(file);
            const auto schema = read(file, schema_query);
            const auto receipt = std::make_shared<QueueReceipt>();
            SqliteWriter writer;
            open(writer, file);
            const auto status = writer.enqueue(
                {{allocate, {}}, {sql, {}}, {"SELECT 99", {}}},
                [receipt](auto result) { receipt->batches.append(std::move(result)); });
            // An unexpected admission is itself the first mismatch. Destruction
            // closes the disposable writer before the queued SQL can dispatch.
            require(status == StorageError::invalid_batch, "First stop: governed batch admission");
            drain(writer);
            require(receipt->batches.isEmpty(), "Synchronous refusal has no completion");
            expect_rows(read(file, allocator), {{QVariant{}}},
                        "Prior allocator change never executes");
            expect_snapshot(file, schema);
        });
    }

    void stickyWork_data() { denied_statements(); }

    void stickyWork() {
        QFETCH(QString, sql);
        check([&] {
            DisposableFile file;
            create_release(file);
            const auto schema = read(file, schema_query);
            SqliteWriter writer;
            open(writer, file);
            auto observed = std::make_shared<QList<WorkError>>();
            const auto result = qt_test_support::run_work(
                writer,
                [observed, sql](auto context) {
                    const auto session = context.begin();
                    (void)session.execute({allocate, {}});
                    try {
                        (void)session.execute({sql, {}});
                    } catch (const SqliteWorkFailure &error) {
                        observed->append(error.error());
                    }
                    if (observed->isEmpty()) {
                        session.rollback();
                        return 99;
                    }
                    try {
                        session.commit();
                    } catch (const SqliteWorkFailure &error) {
                        observed->append(error.error());
                    }
                    return 99;
                },
                10000);
            require(*observed ==
                        QList<WorkError>{WorkError::invalid_statement, WorkError::session_closed},
                    "First stop: prohibited execute poisons the live work transaction");
            require(result.transaction == TransactionOutcome::rolled_back &&
                        result.error == WorkError::invalid_statement && !result.value,
                    "Caught failure remains sticky and returns no value");
            drain(writer);
            expect_rows(read(file, allocator), {{QVariant{}}}, "Allocator update rolls back");
            expect_snapshot(file, schema);
        });
    }

    void ordinaryControl_data() {
        QTest::addColumn<QString>("sql");
        QTest::newRow("literal-example") << QString(allocate);
        QTest::newRow("alias-and-literals") << QString(ordinary_alias);
        QTest::newRow("with") << QString(ordinary_with);
    }

    void ordinaryControl() {
        QFETCH(QString, sql);
        check([&] {
            DisposableFile file;
            create_release(file);
            const auto schema = read(file, schema_query);
            SqliteWriter writer;
            open(writer, file);
            auto result = std::make_shared<std::optional<WriteResult>>();
            require(writer.enqueue(
                        {{sql, {}},
                         {"WITH subathon_catalog(v) AS (VALUES('subathon_migration_history')) "
                          "SELECT v FROM subathon_catalog",
                          {}},
                         {"SELECT catalog_format FROM main.subathon_catalog WHERE singleton=1", {}},
                         {"PRAGMA foreign_keys", {}}},
                        [result](auto value) { *result = std::move(value); }) == StorageError::none,
                    "Ordinary DML, CTE, catalog read and diagnostic PRAGMA are admitted");
            drain(writer);
            require(*result && (**result).error == StorageError::none &&
                        (**result).rows.size() == 4,
                    "Ordinary batch commits one result per statement");
            expect_rows((**result).rows[1], {{QStringLiteral("subathon_migration_history")}},
                        "CTE literal is data");
            expect_rows((**result).rows[2], {{integer(2)}}, "Catalog read returns its format");
            expect_rows((**result).rows[3], {{integer(1)}}, "Foreign keys remain enabled");
            expect_rows(read(file, allocator), {{blob(QByteArray::fromHex("000000000000002a"))}},
                        "Committed independently fixed allocator bytes");
            expect_snapshot(file, schema);
        });
    }

    void ordinaryWorkControl() {
        check([] {
            DisposableFile file;
            create_release(file);
            const auto schema = read(file, schema_query);
            SqliteWriter writer;
            open(writer, file);
            expect_commit(qt_test_support::run_work(
                writer,
                [](auto context) {
                    const auto session = context.begin();
                    (void)session.execute({allocate, {}});
                    // Clear the value before each control so a skipped update cannot satisfy the
                    // assertion.
                    for (const auto *sql : {ordinary_alias, ordinary_with}) {
                        (void)session.execute({"UPDATE main.subathon_contribution_allocator "
                                               "SET last_allocated=NULL WHERE singleton=1",
                                               {}});
                        (void)session.execute({sql, {}});
                        expect_rows(session.execute({allocator, {}}),
                                    {{blob(QByteArray::fromHex("000000000000002a"))}},
                                    "Ordinary target commits despite reserved names in the SQL");
                    }
                    expect_rows(session.execute({"WITH subathon_catalog(v) AS "
                                                 "(VALUES('subathon_migration_history')) "
                                                 "SELECT v FROM subathon_catalog",
                                                 {}}),
                                {{QStringLiteral("subathon_migration_history")}},
                                "CTE literal is data");
                    expect_rows(session.execute({"SELECT catalog_format FROM main.subathon_catalog "
                                                 "WHERE singleton=1",
                                                 {}}),
                                {{integer(2)}}, "Committed work may read the reserved relation");
                    session.commit();
                    return 1;
                },
                10000));
            drain(writer);
            expect_rows(read(file, allocator), {{blob(QByteArray::fromHex("000000000000002a"))}},
                        "Independent reader sees committed ordinary work");
            expect_snapshot(file, schema);
        });
    }

    void ordinaryDriverFailure() {
        check([] {
            DisposableFile file;
            create_release(file);
            const auto schema = read(file, schema_query);
            SqliteWriter writer;
            open(writer, file);
            auto result = std::make_shared<std::optional<WriteResult>>();
            require(writer.enqueue({{allocator_bad, {}}},
                                   [result](auto value) { *result = std::move(value); }) ==
                        StorageError::none,
                    "Ordinary malformed allocator value reaches SQLite");
            drain(writer);
            require(*result && (**result).error == StorageError::sql_failure &&
                        (**result).rows.isEmpty(),
                    "SQLite rejects the one-byte allocator value");
            expect_rows(read(file, allocator), {{QVariant{}}}, "Allocator remains NULL");
            expect_snapshot(file, schema);
        });
    }

    void otherGenericAdvance_data() {
        QTest::addColumn<QString>("target");
        for (const auto *target : {"predecessor", "noncanonical", "successor"})
            QTest::newRow(target) << QString::fromLatin1(target);
    }

    void otherGenericAdvance() {
        QFETCH(QString, target);
        check([&] {
            DisposableFile file;
            create_release(file);
            const auto schema = read(file, schema_query);
            SqliteWriter writer;
            open(writer, file);
            const auto receipt = std::make_shared<QueueReceipt>();
            auto command = request(MigrationMode::advance, other_target(target));
            command.cancel = [receipt](auto) {
                ++receipt->probes;
                return true;
            };
            const auto admission =
                SqliteMigrationRunner::enqueue(writer, std::move(command), [receipt](auto result) {
                    receipt->migrations.append(std::move(result));
                });
            drain(writer);
            require(admission.error == StorageError::invalid_options &&
                        admission.reason == MigrationReason::invalid_manifest,
                    "First stop: noncanonical or noncurrent generic advance refuses admission");
            require(receipt->probes == 0 && receipt->migrations.isEmpty(),
                    "Refusal reaches neither checkpoint nor completion");
            expect_snapshot(file, schema);
        });
    }
};

QTEST_GUILESS_MAIN(Storage033WriterPolicyTests)
#include "writer_policy_tests.moc"
