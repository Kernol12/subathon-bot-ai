// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-035 (#943) tests PR B2, contract r5: the writer-lifecycle rows of §10 on the fixture
// list (N = 25) in server_storage_035_fixture: E10-E13, E14/E16 (fixture parts), E15, E17,
// E18, E19, E21-E25, E28, E29, E31, E35, E39 and E40's reopen branch. Stores at v24-v26 are
// written outside the writer, so setup needs no successor code. STORAGE-047 (#1170) adds the
// E19 latch checks and E19's lost-ROLLBACK-acknowledgement row.
// The rows run through the real successor admission and the writer lifecycle. Expected
// figures come from contract r5 and derive_b.py's per-head schedules (B5), never from a run.
#include "../storage_047/latch_fixture.hpp"
#include "../storage_047/path_forms.hpp"
#include "../support/writer_open_probe.hpp"
#include "contribution_review_writer_access.hpp"
#include "fake_ops02_update_hold.hpp"
#include "sqlite_clock_checkpoint.hpp"
#include "sqlite_successor_readers.hpp"
#include "successor_fixture_digests.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"

#include <QFile>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QTemporaryDir>
#include <QUuid>
#include <functional>
#include <map>
#include <memory>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#ifdef SUBATHON_KEYED_RECOVERY_WRITER_BASELINE
// #1252 rows A24 and A26, placed here by advisor 1252.14 (fixture list).
#include "../support/keyed_recovery_writer_fixture.hpp"
namespace krf = keyed_recovery_fixture;
#endif

namespace {
using namespace storage_035_fixture;
using sd::testing::FakeOps02UpdateHoldIssuer;
using Reading = sd::SuccessorMeterReading;

// E17 (K21): allowance minus schedule. Statements peak at 23, rows and bytes at 25.
constexpr Reading left_at_23{0, 0, 5, 1'420, 197};
constexpr Reading left_at_24{2, 0, 3, 921, 197};
constexpr Reading left_at_25{5, 0, 0, 0, 197};
constexpr MigrationAdmission busy{StorageError::busy, MigrationReason::busy};
const WriteBatch probe_batch{{"PRAGMA foreign_keys", {}}};

bool operator==(const Reading &a, const Reading &b) {
    return a.statements == b.statements && a.bindings == b.bindings && a.rows == b.rows &&
           a.values == b.values && a.statement_utf8_bytes == b.statement_utf8_bytes;
}

// A separate Qt SQL connection on the store: setup, and drift made outside the writer (A3).
class Raw final {
  public:
    explicit Raw(const QString &path) : name_(QUuid::createUuid().toString()) {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name_);
        db.setDatabaseName(path);
        require(db.open(), "Open a raw connection on the disposable store");
    }
    ~Raw() {
        QSqlDatabase::database(name_, false).close();
        QSqlDatabase::removeDatabase(name_);
    }
    SqlRows run(const QString &sql, const QVariantList &bindings = {}) {
        QSqlQuery query(QSqlDatabase::database(name_, false));
        require(query.prepare(sql), "Prepare raw SQL: " + sql);
        for (const auto &value : bindings)
            query.addBindValue(value);
        require(query.exec(), "Raw SQL: " + query.lastError().text());
        SqlRows rows;
        while (query.next()) {
            rows.append(SqlRow{});
            for (int i = 0; i < query.record().count(); ++i)
                rows.back().append(query.value(i));
        }
        return rows;
    }
    void append(int version, const QString &id, const QByteArray &digest) {
        run("INSERT INTO main.subathon_migration_history(version,migration_id,content_sha256) "
            "VALUES (?,?,?)",
            {version, id, digest});
    }
    // Fixture entry `version` applied outside the writer: its DDL, then its history row.
    void apply(int version) {
        const bool a = version == 24;
        for (const auto sql :
             a ? std::vector{fixture_a_table} : std::vector{fixture_b_table, fixture_b_index})
            run(text(sql));
        append(version, a ? fixture_a_id : fixture_b_id,
               QByteArray::fromHex(a ? fixture_a_digest : fixture_b_digest));
    }
    // The file's state before the advance (contract l.173), read through SQLite rather than as
    // bytes because a close checkpoints the WAL into the main file: every table's rows, every
    // schema definition, the schema cookie and the persistent settings (sqlite.org/pragma.html,
    // fileformat2.html#the_database_header). In: user_version, application_id, journal_mode (WAL
    // persists), page_size, auto_vacuum (FULL<->INCREMENTAL persists without VACUUM), encoding,
    // and default_cache_size where the build provides it (an unknown pragma returns no row).
    // Out: the header counters (change counter, size, freelist, version-valid-for, library
    // version), which can vary on any checkpoint or write, and connection-local settings, not
    // stored in the file (data_version, foreign_keys, synchronous, ...).
    std::map<QString, SqlRows> dump() {
        SqlRows settings;
        for (const char *pragma : {"user_version", "application_id", "journal_mode", "page_size",
                                   "auto_vacuum", "encoding", "default_cache_size"})
            settings += run(QString("PRAGMA main.") + pragma);
        std::map<QString, SqlRows> tables{
            {"settings", settings},
            {"schema_cookie", run("PRAGMA main.schema_version")},
            {"sqlite_schema", run("SELECT type,name,tbl_name,sql FROM main.sqlite_schema "
                                  "ORDER BY type,name")}};
        for (const auto &r : run("SELECT name FROM main.sqlite_schema WHERE type='table'"))
            tables[r[0].toString()] = run("SELECT * FROM main.\"" + r[0].toString() + "\"");
        return tables;
    }

  private:
    QString name_;
};

std::map<QString, SqlRows> dump(const QString &path) { return Raw(path).dump(); }

// W1's initial clock checkpoint (sqlite_application_bundle.cpp:124), as STORAGE-021 stages it.
std::variant<SqliteBundleInitialDisposition, WorkError> stage_w1(SqliteWriter &writer) {
    using namespace subathon::core;
    std::optional<std::variant<SqliteBundleInitialDisposition, WorkError>> staged;
    s3::expect_commit(writer.run_idle_owner_work([&staged](auto context) {
        const auto session = context.begin();
        const ApplicationStateSnapshot snapshot{
            "A", {"E", "active"},
            "W", {TimerLifecycle::Active, CountdownPhase::Main, 10000, 0, false},
            0,   {}};
        staged = sd::stage_clock_checkpoint_initial(
            session, {{RetainedKind::configuration, "W"}, "configuration", {}}, snapshot,
            {"I", "T", "L", {"S", "J"}, 1000, 0, s3::slot_document, s3::seed_root});
        session.commit();
        return 1;
    }));
    return *staged;
}

// E12's populated v23 store: the pinned v22 donor, W1's clock checkpoint and evidence, then
// the real private rebuild.
void build_populated_v23(const s3::DisposableFile &file) {
    require(QFile::copy(qEnvironmentVariable("STORAGE_035_DONOR"), file.path()),
            "Copy the stopped STORAGE-021 v22 donor");
    {
        SqliteWriter writer;
        require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open v22");
        const auto staged = stage_w1(writer);
        require(std::get_if<SqliteBundleInitialDisposition>(&staged) &&
                    std::get<SqliteBundleInitialDisposition>(staged) ==
                        SqliteBundleInitialDisposition::inserted,
                "W1 stages the clock checkpoint at v22");
        s3::shutdown_writer(writer);
    }
    auto witness = sd::inspect_v22_pre_open(file.path(), s3::setup_profile);
    require(std::holds_alternative<sd::V22PreOpenWitness>(witness), "Authenticate the v22 store");
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open v22");
    s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                           return sd::enqueue_v23_rebuild(std::get<sd::V22PreOpenWitness>(witness),
                                                          FakeOps02UpdateHoldIssuer::issue(),
                                                          sd::V23RebuildAccess::acquire(writer), {},
                                                          {}, std::move(done));
                       }),
                       23, 1);
    s3::shutdown_writer(writer);
    const auto rows = dump(file.path());
    require(rows.at("subathon_clock_checkpoint").size() == 1 &&
                !rows.at("subathon_clock_evidence").isEmpty(),
            "The v23 store holds a clock checkpoint and evidence rows");
}

struct Store {
    s3::DisposableFile file;
    SqliteWriter writer;
    QString path() const { return file.path(); }
    void open() {
        require(writer.open(path(), s3::setup_profile) == StorageError::none, "Open the store");
    }
};

SqlRows history_to(qint32 last) {
    auto rows = s3::history23();
    if (last >= 24)
        rows.append({s3::integer(24), QString(fixture_a_id),
                     s3::blob(QByteArray::fromHex(fixture_a_digest))});
    if (last >= 25)
        rows.append({s3::integer(25), QString(fixture_b_id),
                     s3::blob(QByteArray::fromHex(fixture_b_digest))});
    return rows;
}

// Closed by the advance without stopping_ (§8): ordinary submission reports not_open.
void require_closed_unstopped(SqliteWriter &writer) {
    require(writer.enqueue(probe_batch, [](auto) {}) == StorageError::not_open,
            "The writer is closed without stopping_");
}
void require_stopped_closed(SqliteWriter &writer, const QString &path) {
    require(writer.enqueue(probe_batch, [](auto) {}) == StorageError::shutting_down &&
                writer.open(path, s3::setup_profile) == StorageError::shutting_down,
            "The writer is stopping and closed; open() gets shutting_down");
}

// A probe that records every checkpoint and never cancels.
auto recording(std::shared_ptr<QList<MigrationCheckpoint>> log) {
    return [log](const MigrationProgress &p) {
        log->append(p.checkpoint);
        return false;
    };
}
} // namespace

class Storage035FixtureLifecycleTests final : public QObject {
    Q_OBJECT

    s3::DisposableFile v23_;

    // A copy of the populated v23 store, raised to `head` outside the writer (26: a row past
    // the list; `forged`: a v24 row with the fixture ID and a wrong digest), writer open.
    std::unique_ptr<Store> store(qint32 head = 23, bool forged = false) {
        auto s = std::make_unique<Store>();
        v23_.copy_to(s->file);
        {
            Raw raw(s->path());
            for (int version = 24; version <= std::min(head, 25); ++version)
                raw.apply(version);
            if (head == 26)
                raw.append(26, "fixture-successor-c-v1", QByteArray(32, '\x26'));
            if (forged)
                raw.append(24, fixture_a_id, QByteArray(32, '\0'));
        }
        s->open();
        return s;
    }

    // STORAGE-047 A4: a different canonical file opens.
    static void other_file_opens() {
        QTemporaryDir other;
        require(other.isValid() &&
                    storage_047_forms::attempt(other.filePath("other.sqlite"), s3::setup_profile) ==
                        StorageError::none,
                "A4: a different canonical file opens");
    }

    // E12: the populated v23 store advanced through both entries.
    MigrationResult applied(Store &s, AdvanceHooks hooks = {},
                            std::function<void(Reading)> reading = {}) {
        auto result = advance(s.writer, std::move(reading), std::move(hooks));
        s3::expect_current(result, 25, 2);
        return result;
    }

  private slots:
    void initTestCase() {
        row([this] {
            build_populated_v23(v23_);
            const bool cache = !Raw(v23_.path()).run("PRAGMA main.default_cache_size").isEmpty();
            qInfo().noquote() << "default_cache_size:"
                              << (cache ? "available" : "unavailable (pragma returns no row)");
        });
    }

    void e10_forged_v24_row() {
        row([this] {
            const auto s = store(23, true);
            refuse(s->path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(s->writer, {}, done); });
            require(s->writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                        StorageError::invalid_work,
                    "Recognition refuses the forged v24 row (catalog_mismatch)");
        });
    }

    void e11_head_past_the_list() {
        row([this] {
            const auto s = store(26);
            refuse(s->path(), {StorageError::invalid_options, MigrationReason::unsupported_version},
                   [&](auto done) { return Fixture::enqueue(s->writer, {}, done); });
        });
    }

    void e12_populated_v23_crosses_both_entries() {
        row([this] {
            const auto s = store();
            const auto before = dump(s->path());
            applied(*s);
            require_closed_unstopped(s->writer);
            auto after = dump(s->path());
            s3::expect_rows(after.at("subathon_migration_history"), history_to(25),
                            "History gains (24, id, digest) and then (25, id, digest)");
            after.erase("subathon_migration_history");
            after.erase("fixture_successor_a");
            after.erase("fixture_successor_b");
            after.erase("sqlite_schema");
            after.erase("schema_cookie"); // the cookie moves with the new entries
            auto earlier = before;
            earlier.erase("subathon_migration_history");
            earlier.erase("sqlite_schema");
            earlier.erase("schema_cookie");
            require(after == earlier, "Every earlier row, clock rows included, is byte-equal");
        });
    }

    void e13_v24_applies_only_v25() {
        row([this] {
            const auto s = store(24);
            s3::expect_current(advance(s->writer), 25, 1);
            s3::expect_rows(dump(s->path()).at("subathon_migration_history"), history_to(25),
                            "One history row, v25");
        });
    }

    // RATES-015 (#872), advisor 872.24: E13's fixture v24 store is governing at head 24, but
    // its entry is fixture-successor-a-v1, not the sealed rates v24 identity, so the v24
    // witness and the reader routing it feeds stay false (872.23).
    void rates_015_fixture_v24_is_not_routed() {
        row([this] {
            const auto s = store(24);
            require(head(s->writer) == 24, "The fixture v24 store is governing at head 24");
            bool witness = true, routed = true;
            in_session(s->writer, [&](const auto &session) {
                witness = sd::CatalogWriterAccess::verified_v24(session);
                routed = sd::routed_successor(session);
            });
            require(!witness, "verified_v24 is false for the fixture identity at 24");
            require(!routed, "routed_successor is false for the fixture identity at 24");
        });
    }

    // RULES-007 (#776) K19, I776K-4: E13's advanced fixture v25 store is governing at head 25,
    // but its entry is fixture_b_id, not the RULES-007 identity, so the reader routing stays
    // false. Part (a) adds verified_rules007 to routed_successor; a head-only witness
    // (head == 25) would route this store and fail the row.
    void rules_007_fixture_v25_is_not_routed() {
        row([this] {
            const auto s = store(24);
            s3::expect_current(advance(s->writer), 25, 1);
            s->open();
            require(head(s->writer) == 25, "The advanced fixture store is governing at head 25");
            bool routed = true, witness = true;
            in_session(s->writer, [&](const auto &session) {
                routed = sd::routed_successor(session);
                witness = sd::CatalogWriterAccess::verified_rules007(session); // 776.89
            });
            require(!routed, "routed_successor is false for the fixture identity at 25");
            require(!witness, "verified_rules007 is false for the fixture identity at 25");
        });
    }

    // RULES-007 (#776) K19 (776.84, 776.89): verified_rules007 is false at storage-035's
    // governing fixture v24 head (fixture-successor-a-v1). Labelled control, as the rates v24
    // row in the production suite.
    void rules_007_witness_false_at_fixture_v24() {
        row([this] {
            const auto s = store(24);
            require(head(s->writer) == 24, "The fixture v24 store is governing at head 24");
            bool witness = true;
            in_session(s->writer, [&](const auto &session) {
                witness = sd::CatalogWriterAccess::verified_rules007(session);
            });
            require(!witness, "verified_rules007 is false for the fixture identity at 24");
        });
    }

    void e14_verify_only_at_fixture_v25() {
        row([this] {
            const auto s = store(25);
            std::optional<Reading> reading;
            s3::expect_current(advance(s->writer, [&reading](auto r) { reading = r; }), 25, 0);
            require(reading && *reading == left_at_25,
                    "E17 at N: only five statements left, width 197");
            require(head(s->writer) == 25, "The writer stays open at v25");
            s3::expect_rows(history(s->writer), history_to(25), "Verify-only appends nothing");
            (void)s3::owner_pragmas(s->writer, probe_batch);
        });
    }

    // C943-4 / V943-10: after E12's completion has returned, the same writer reopens.
    void e15_reopen_after_applied_advance() {
        row([this] {
            const auto s = store();
            applied(*s);
            s->open();
            bool v22 = true, v23 = true;
            in_session(s->writer, [&](const auto &x) {
                v22 = sd::CatalogWriterAccess::verified_v22(x);
                v23 = sd::CatalogWriterAccess::verified_v23(x);
            });
            require(!v22 && !v23 && head(s->writer) == 25,
                    "Head 25, governing; verified_v22 and verified_v23 false");
            const auto before = dump(s->path());
            const auto staged = stage_w1(s->writer);
            require(std::get_if<WorkError>(&staged) &&
                        std::get<WorkError>(staged) == WorkError::invalid_statement,
                    "Clock initial staging returns invalid_statement");
            require(dump(s->path()) == before, "Staging writes no rows");
            (void)s3::owner_pragmas(
                s->writer,
                {{"INSERT INTO fixture_successor_a(id,label) VALUES (1,'governed')", {}}});
            s3::expect_rows(dump(s->path()).at("fixture_successor_a"),
                            {{s3::integer(1), QString("governed")}},
                            "The governed batch committed");
        });
    }

    void e16_append_text_refused_at_reopened_v25() {
        row([this] {
            const auto s = store();
            applied(*s);
            s->open();
            const auto append = "INSERT INTO main.subathon_migration_history(version,migration_id,"
                                "content_sha256) VALUES (25,'" +
                                QString(fixture_b_id).replace("'", "''") + "',X'" +
                                fixture_b_digest + "')";
            std::optional<WorkError> error;
            (void)qt_test_support::run_work(
                s->writer,
                [&](auto context) {
                    try {
                        (void)context.begin().execute({append, {}});
                    } catch (const SqliteWorkFailure &failure) {
                        error = failure.error();
                    }
                    return QVariant(1);
                },
                10000);
            const WriteBatch batch{{append, {}}};
            require(error == WorkError::invalid_statement &&
                        s->writer.enqueue(batch, [](auto) {}) == StorageError::invalid_batch,
                    "invalid_statement as work and invalid_batch as a batch, as on main");
        });
    }

    void e17_meter_reading_at_23_and_24() {
        row([this] {
            for (const qint32 start : {23, 24}) {
                const auto s = store(start);
                std::optional<Reading> reading;
                s3::expect_current(advance(s->writer, [&reading](auto r) { reading = r; }), 25,
                                   start == 23 ? 2 : 1);
                require(
                    reading && *reading == (start == 23 ? left_at_23 : left_at_24),
                    QString("Remaining counters at h = %1 equal allowance - schedule").arg(start));
            }
        });
    }

    void e18_cancel_before_commit() {
        row([this] {
            const auto s = store();
            const auto before = dump(s->path());
            const auto result =
                advance(s->writer, {}, {[](const MigrationProgress &p) {
                            return p.checkpoint == MigrationCheckpoint::before_commit;
                        }});
            s3::expect_migration_rollback(result, MigrationReason::cancelled);
            require(dump(s->path()) == before && head(s->writer) == 23,
                    "Schema and rows unchanged; writer open at v23");
            applied(*s);
            s3::expect_rows(dump(s->path()).at("subathon_migration_history"), history_to(25),
                            "A clean retry applies each entry once");
        });
    }

    void e19_lost_commit_acknowledgement() {
        row([this] {
            const auto s = store();
            using subathon::server::testing::SqliteWriterWorkAccess;
            require(
                SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    s->writer, subathon::server::testing::WorkControlFault::lose_next_commit_ack) ==
                    StorageError::none,
                "Arm one lost commit acknowledgement");
            const auto connections = storage_047::writer_connections();
            const auto result = advance(s->writer);
            require(result.work.transaction == TransactionOutcome::outcome_unknown &&
                        result.reason == MigrationReason::uncertain_outcome,
                    "outcome_unknown / uncertain_outcome");
            require_stopped_closed(s->writer, s->path());
            // V1170I-3: the fail-close closed the owner's own connection (writer-transactions-v1
            // l.186, sqlite-writer-v1-corrections C6), not only admission.
            require(storage_047::writer_connections() == connections - 1,
                    "The fail-close closed the owner's connection");
            // #1170 revised baseline (advisor 1170.19 point 1): the uncertain outcome latches the
            // path in this process (sqlite-writer-v1-corrections C2 (a), C6, C9). The latch is
            // process-local and only a restart clears it (C2 l.74-75, l.78): a writer in another
            // process opens the same path.
            SqliteWriter fresh;
            require(fresh.open(s->path(), s3::setup_profile) == StorageError::restart_required,
                    "The path lease is latched: a fresh writer in this process gets "
                    "restart_required");
            require(writer_open_probe::open_in_child(s->path()) ==
                        static_cast<int>(StorageError::none),
                    "Only a process restart clears the latch: a writer in another process opens "
                    "the path");
            // R1170IT-1: the probe reports the child's own result. A file that is not a database
            // is open_failed (sqlite-writer-v1 l.19-20, "failed PRAGMA setup are open_failed").
            const QString not_a_database = s->path() + ".not-a-database";
            QFile junk(not_a_database);
            require(junk.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                        junk.write(QByteArray(4096, 'x')) == 4096,
                    "Write a file that is not a database");
            junk.close();
            require(writer_open_probe::open_in_child(not_a_database) ==
                        static_cast<int>(StorageError::open_failed),
                    "The child reports open_failed for a file that is not a database");
            s3::shutdown_writer(fresh);
            // The latched object's own shutdown does not release the latch (C2, C4).
            s3::shutdown_writer(s->writer);
            require(storage_047_forms::attempt(s->path(), s3::setup_profile) ==
                        StorageError::restart_required,
                    "After the latched writer's shutdown a new writer still gets "
                    "restart_required");
        });
    }

    // 1170.21 item 3 (A3b): the successor's lost ROLLBACK acknowledgement. A cancel at
    // before_commit rolls the advance back (E18); with the acknowledgement lost the outcome is
    // outcome_unknown / uncertain_outcome (writer-transactions-v1 l.179), the owner's
    // connection closes and the path latches (C2 (a), C6), also after the object's shutdown (C4).
    void e19_lost_rollback_acknowledgement() {
        row([this] {
            const auto s = store();
            using subathon::server::testing::SqliteWriterWorkAccess;
            require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        s->writer,
                        subathon::server::testing::WorkControlFault::lose_next_rollback_ack) ==
                        StorageError::none,
                    "Arm one lost rollback acknowledgement");
            const auto connections = storage_047::writer_connections();
            const auto result =
                advance(s->writer, {}, {[](const MigrationProgress &p) {
                            return p.checkpoint == MigrationCheckpoint::before_commit;
                        }});
            require(result.work.transaction == TransactionOutcome::outcome_unknown &&
                        result.reason == MigrationReason::uncertain_outcome,
                    "outcome_unknown / uncertain_outcome");
            require_stopped_closed(s->writer, s->path());
            require(storage_047::writer_connections() == connections - 1,
                    "The fail-close closed the owner's connection");
            require(storage_047_forms::attempt(s->path(), s3::setup_profile) ==
                        StorageError::restart_required,
                    "The path lease is latched: a new writer gets restart_required");
            s3::shutdown_writer(s->writer);
            require(storage_047_forms::attempt(s->path(), s3::setup_profile) ==
                        StorageError::restart_required,
                    "After the latched writer's shutdown a new writer still gets "
                    "restart_required");
        });
    }

    void e21_submissions_inside_the_completion() {
        row([this] {
            const auto s = store();
            const auto ran = std::make_shared<bool>(false);
            const auto submit = [&] {
                require(s->writer.enqueue_work([ran](auto) { return QVariant(*ran = true); },
                                               [](auto) {}) == StorageError::busy &&
                            s->writer.enqueue(probe_batch, [ran](auto) { *ran = true; }) ==
                                StorageError::busy,
                        "Work and WriteBatch are busy inside the completion");
            };
            applied(*s, {{}, [&](const auto &) {
                             submit();
                             s->open();
                             submit();
                         }});
            QCoreApplication::processEvents();
            require(!*ran, "Neither submission runs, before or after the reopen");
        });
    }

    void e22_second_request_after_reopen() {
        row([this] {
            const auto s = store();
            const auto calls = std::make_shared<int>(0);
            applied(*s, {{}, [&](const auto &) {
                             s->open();
                             const auto before = file_state(s->path());
                             expect_admission(
                                 Fixture::enqueue(s->writer, {}, [calls](auto) { ++*calls; }),
                                 busy);
                             require(file_state(s->path()) == before && *calls == 0,
                                     "No SQL and no completion: main file and WAL unchanged");
                         }});
            QCoreApplication::processEvents();
            require(head(s->writer) == 25 && *calls == 0, // after the queued work has drained
                    "No second completion; the reopened writer stays open");
        });
    }

    void e23_owner_turns_inside_the_completion() {
        row([this] {
            const auto s = store();
            sd::V23StoppedWriterLease lease;
            applied(*s, {{}, [&](const auto &) {
                             s->open();
                             require(s->writer.run_idle_owner_work([](auto) { return 1; }).error ==
                                         WorkError::protocol_error,
                                     "run_idle_owner_work gives protocol_error");
                             lease = sd::V23RebuildAccess::acquire(s->writer);
                             require(!sd::ContributionReviewWriterAccess::acquire(s->writer),
                                     "Review acquire refuses");
                         }});
            require(s->writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                        StorageError::none,
                    "The v23 acquire inside the completion gave an empty lease");
        });
    }

    void e24_reopen_after_the_completion() {
        row([this] {
            const auto s = store();
            applied(*s);
            s->open();
            require(head(s->writer) == 25, "Ordinary admission; queued work runs against v25");
        });
    }

    void e25_lease_gap() {
        row([this] {
            const auto s = store();
            SqliteWriter other;
            applied(*s, {{}, [&](const auto &) {
                             require(other.open(s->path(), s3::setup_profile) == StorageError::none,
                                     "A second writer opens the path in the lease gap");
                             require(s->writer.open(s->path(), s3::setup_profile) ==
                                         StorageError::writer_already_open,
                                     "The owner's reopen gets writer_already_open");
                         }});
            s3::shutdown_writer(other);
        });
    }

    void e28_drift_applied_outside_the_writer() {
        row([this] {
            const auto s = store();
            Raw(s->path()).apply(24);
            const auto before = dump(s->path()); // baseline after the drift
            const auto log = std::make_shared<QList<MigrationCheckpoint>>();
            const auto result = advance(s->writer, {}, {recording(log)});
            s3::expect_migration_rollback(result, MigrationReason::catalog_mismatch);
            require(*log == QList{MigrationCheckpoint::before_begin}, "Probe log {before_begin}");
            require(dump(s->path()) == before, "The store equals its pre-advance state");
            require_closed_unstopped(s->writer);
            s->open();
            require(head(s->writer) == 24, "The reopen gives head 24");
        });
    }

    void e29_every_object_dropped_outside_the_writer() {
        row([this] {
            const auto s = store();
            {
                Raw raw(s->path());
                raw.run("PRAGMA foreign_keys=OFF");
                for (const auto &r : raw.run("SELECT name FROM main.sqlite_schema WHERE "
                                             "type='table' AND name NOT LIKE 'sqlite_%'"))
                    raw.run("DROP TABLE main.\"" + r[0].toString() + "\"");
            }
            const auto before = dump(s->path()); // baseline after the drift
            const auto log = std::make_shared<QList<MigrationCheckpoint>>();
            const auto result = advance(s->writer, {}, {recording(log)});
            s3::expect_migration_rollback(result, MigrationReason::unsupported_version);
            require(*log == QList{MigrationCheckpoint::before_begin} && dump(s->path()) == before,
                    "Probe log {before_begin}; the store equals its pre-advance state");
            require(Raw(s->path()).run("SELECT count(*) FROM main.sqlite_schema") ==
                        SqlRows{{s3::integer(0)}},
                    "sqlite_schema is still empty: no bootstrap");
            require_closed_unstopped(s->writer);
        });
    }

    void e31_forged_row_outside_the_writer() {
        row([this] {
            const auto s = store();
            Raw(s->path()).append(24, fixture_a_id, QByteArray(32, '\0'));
            const auto before = dump(s->path()); // baseline after the drift
            const auto log = std::make_shared<QList<MigrationCheckpoint>>();
            const auto result = advance(s->writer, {}, {recording(log)});
            s3::expect_migration_rollback(result, MigrationReason::catalog_mismatch);
            require(*log == QList{MigrationCheckpoint::before_begin} && dump(s->path()) == before,
                    "Probe log {before_begin}; the store equals its pre-advance state");
            require_closed_unstopped(s->writer);
            s->open();
            refuse(s->path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(s->writer, {}, done); });
        });
    }

    void e35_escaped_append_and_width() {
        row([this] {
            const auto s = store();
            std::optional<Reading> reading;
            applied(*s, {}, [&reading](auto r) { reading = r; });
            require(reading && reading->statement_utf8_bytes == 197, "The reading's width is 197");
            s->open();
            require(head(s->writer) == 25, "The reopen authenticates v25");
            s3::expect_rows(history(s->writer).mid(24), history_to(25).mid(24),
                            "Row 25 reads back with the raw ID byte for byte");
            const auto &list = sd::sqlite_successor_catalog();
            const sd::SuccessorCatalog raw_width{list.entries,
                                                 {list.sealed.migration, {17, 195, 650, 703'152}}};
            const auto refused = sd::compile_successor_catalog(raw_width);
            const auto *reason = std::get_if<MigrationReason>(&refused);
            require(reason && *reason == MigrationReason::invalid_manifest,
                    "A seal counted with the raw ID (195) fails compilation" +
                        (reason ? stub_note(*reason) : QString()));
        });
    }

    void e39_after_commit_throws() {
        row([this] {
            const auto s = store();
            const auto result =
                advance(s->writer, {}, {{}, {}, [] { throw std::runtime_error("after_commit"); }});
            require(result.work.transaction == TransactionOutcome::committed &&
                        result.work.error == WorkError::work_exception &&
                        result.reason == MigrationReason::sql_failure && !result.report,
                    "committed / work_exception, reason sql_failure, no report");
            require_stopped_closed(s->writer, s->path());
            SqliteWriter fresh;
            require(fresh.open(s->path(), s3::setup_profile) == StorageError::none &&
                        head(fresh) == 25,
                    "A new writer opens at head 25");
            s3::expect_rows(history(fresh), history_to(25), "History rows 24 and 25 persisted");
            s3::shutdown_writer(fresh);
        });
    }

    // STORAGE-047 (#1170) rows 10, 11 and 27: the lease gap after an applied advance (S3c) and
    // E39's stop-and-close (S7) release the lease for every path form (catalog l.136, l.145,
    // l.216; sqlite-writer-v1 corrections 9 and 10).
    void lease_gap_owner_reopens() {
        row([this] {
            const auto s = store();
            applied(*s);
            require(s->writer.open(s->path(), s3::setup_profile) == StorageError::none,
                    "Row 10: the owner reopens after the applied advance");
        });
    }
    void lease_gap_new_writer() {
        row([this] {
            const auto s = store();
            applied(*s);
            storage_047_forms::expect_each(storage_047_forms::same_file(s->path()),
                                           StorageError::none, s3::setup_profile);
            other_file_opens();
        });
    }
    void e39_alias_and_other_file() {
        row([this] {
            const auto s = store();
            const auto result =
                advance(s->writer, {}, {{}, {}, [] { throw std::runtime_error("after_commit"); }});
            require(result.work.transaction == TransactionOutcome::committed &&
                        result.work.error == WorkError::work_exception,
                    "E39: committed / work_exception");
            require_stopped_closed(s->writer, s->path());
            storage_047_forms::expect_each(storage_047_forms::aliases(s->path()),
                                           StorageError::none, s3::setup_profile);
            other_file_opens();
        });
    }

    void e40_shutdown_inside_the_reopened_completion() {
        row([this] {
            const auto s = store();
            const auto stopped = std::make_shared<bool>(false);
            const auto calls = std::make_shared<int>(0);
            applied(
                *s,
                {{}, [&](const auto &) {
                     s->open();
                     require(s->writer.shutdown([stopped] { *stopped = true; }) ==
                                 StorageError::none,
                             "shutdown() inside the completion");
                     // shutdown() only marks the writer; it closes after delivery.
                     const auto before = file_state(s->path());
                     require(!sd::ContributionReviewWriterAccess::acquire(s->writer) &&
                                 s->writer.enqueue(probe_batch, [](auto) {}) == StorageError::busy,
                             "Review acquire false; enqueue busy");
                     expect_admission(Fixture::enqueue(s->writer, {}, [calls](auto) { ++*calls; }),
                                      busy);
                     require(file_state(s->path()) == before && *calls == 0,
                             "No SQL and no completion: main file and WAL unchanged");
                 }});
            require(s->writer.enqueue(probe_batch, [](auto) {}) == StorageError::shutting_down,
                    "After the completion, enqueue gets shutting_down");
            require(QTest::qWaitFor([stopped] { return *stopped; }, 10000),
                    "The shutdown completion runs");
            QCoreApplication::processEvents();
            require(*calls == 0,
                    "After the shutdown turn the refused request still has no completion");
        });
    }

    // STORAGE-049 (#1296; 1296.1 (a), (b)): the fixture heads 24 and 25 are not routed, so W1
    // refuses there even on an empty store, writes nothing and leaves W1's relations empty.
    void s1296_w1_empty_unrouted_fixture_heads_refuse() {
        row([] {
            s3::DisposableFile empty_v23;
            build_empty_v22(empty_v23);
            rebuild_v23(empty_v23);
            for (const qint32 at : {24, 25}) {
                const auto where = QString("Empty unrouted fixture head %1").arg(at);
                Store s;
                empty_v23.copy_to(s.file);
                {
                    Raw raw(s.path());
                    for (int version = 24; version <= at; ++version)
                        raw.apply(version);
                }
                s.open();
                require(head(s.writer) == at, where + ": the store is at that head");
                require(!routed(s.writer), where + ": the head is not routed");
                expect_w1_rows(w1_rows(s.writer), no_w1_rows(), where + " before W1");
                const auto before = file_state(s.path());
                expect_w1(stage_initial(s.writer), WorkError::invalid_statement, where);
                require(file_state(s.path()) == before, where + ": main file and WAL unchanged");
                expect_w1_rows(w1_rows(s.writer), no_w1_rows(), where + " after W1");
            }
        });
    }
#ifdef SUBATHON_KEYED_RECOVERY_WRITER_BASELINE
    // #1252 A24 (CW), one sequenced case: a successor fence whose committed advance closed the
    // connection; nothing reopens it. A24.i inside the completion: busy. A24.ii after
    // applied(): the probe and an ordinary control are not_open.
    void keyed_recovery_a24_fence_with_closed_connection() {
        row([this] {
            const auto s = store();
            const auto inner = std::make_shared<krf::ProbeCalls>(),
                       outer = std::make_shared<krf::ProbeCalls>(),
                       control = std::make_shared<krf::ProbeCalls>();
            std::optional<std::pair<QByteArray, QByteArray>> snapshot;
            auto inside = StorageError::none;
            applied(*s, {{}, [&](const auto &) {
                             snapshot = file_state(s->path());
                             inside = krf::catalog_probe(s->writer, inner);
                         }});
            const auto after = krf::catalog_probe(s->writer, outer);
            const auto ordinary =
                s->writer.enqueue_work([control](auto) { return QVariant(++control->body); },
                                       [control](auto) { ++control->done; });
            QCoreApplication::processEvents();
            require(inside == StorageError::busy,
                    "A24.i: the keyed probe inside the completion is busy" +
                        krf::admission_note(inside));
            require(after == StorageError::not_open,
                    "A24.ii: the keyed probe after applied() is not_open" +
                        krf::admission_note(after));
            require(ordinary == StorageError::not_open,
                    "A24.ii negative control: the ordinary work is not_open");
            for (const auto &calls : {inner, outer, control})
                require(calls->body == 0 && calls->done == 0, "No body or completion ran");
            require(snapshot && file_state(s->path()) == *snapshot,
                    "The main file and WAL equal the snapshot taken inside the completion");
        });
    }

    // #1252 A26 (CW): a successor fence and a full queue (pending_batches 1). The keyed probe in
    // the admission turn is busy; the advance then delivers and e12's witness holds.
    void keyed_recovery_a26_fence_with_full_queue() {
        row([this] {
            Store s;
            v23_.copy_to(s.file);
            auto profile = s3::setup_profile;
            profile.pending_batches = 1;
            require(s.writer.open(s.path(), profile) == StorageError::none,
                    "Open once with s3::setup_profile but pending_batches 1");
            const auto before = dump(s.path());
            const auto probe = std::make_shared<krf::ProbeCalls>();
            const auto result = std::make_shared<std::optional<MigrationResult>>();
            expect_admission(
                Fixture::enqueue(s.writer, {},
                                 [result](MigrationResult value) { *result = std::move(value); }),
                {});
            const auto keyed = krf::catalog_probe(s.writer, probe);
            require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
                    "The successor advance delivers its completion");
            QCoreApplication::processEvents();
            require(keyed == StorageError::busy,
                    "A26: the keyed recovery probe is busy" + krf::admission_note(keyed));
            require(probe->body == 0 && probe->done == 0,
                    "The probe's body and completion ran 0 times");
            s3::expect_current(result->value(), 25, 2);
            auto after = dump(s.path());
            s3::expect_rows(after.at("subathon_migration_history"), history_to(25),
                            "History gains (24, id, digest) and then (25, id, digest)");
            for (const auto *key : {"subathon_migration_history", "fixture_successor_a",
                                    "fixture_successor_b", "sqlite_schema", "schema_cookie"})
                after.erase(key);
            auto earlier = before;
            for (const auto *key : {"subathon_migration_history", "sqlite_schema", "schema_cookie"})
                earlier.erase(key);
            require(after == earlier, "Every earlier row, clock rows included, is byte-equal");
        });
    }
#endif
};

int run_fixture_lifecycle_tests(int argc, char **argv) {
    Storage035FixtureLifecycleTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "fixture_lifecycle_original.moc"
