// SPDX-License-Identifier: GPL-3.0-or-later
// #1304 STORAGE fresh store (advisor 1304.1): rows X01-X15 of
// docs/contracts/sqlite-successor-catalog-v1.md §10 for the fresh-store entry of §8a, on the
// production list (release 1 of catalog format 2, #738). Expected values come from the contract,
// the examples table and the independent literals of the release (frozen_v38_compare.hpp), never
// from the implementation. X05 and X06 evaluate FS6's formulas over the shipped statements and
// projection after checking that the step hashes to its independent digest, and pin the 609.16
// empty-store values: statements 209, rows 414, value bytes 470,699, bound values 45 B, width 8,804
// (<= 65,536). The program -old-store has X08, X09 and the snapshot after an advance, on the list
// of format 1 with its head 38.
#include "../access_001a/v27_entry.hpp"
#include "../acct_012/v26_entry.hpp"
#include "../api_882/v28_entry.hpp"
#include "../storage_035/v38_entry.hpp"
#include "contribution_review_writer_access.hpp"
#include "frozen_v38_compare.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QUuid>
#include <map>
#include <numeric>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>
#include <thread>
#include <type_traits>

namespace {
using namespace storage_035_fixture;
namespace v25 = rules_007_v25;
namespace v26 = acct_012_v26;
namespace v27 = access_001a_v27;
namespace v28 = api_882_v28;
namespace v29 = twitch_963_v29;
namespace v30 = rule_intake_v30;
namespace v31 = overlay_v31;
namespace v32 = scene_v32;
namespace v33 = history_v33;
namespace v34 = rate_state_v34;
namespace v35 = setup_sections_v35;
namespace v36 = restore_review_v36;
namespace v37 = timer_adjustments_v37;
namespace v38 = scene_publications_v38;

#ifdef SUBATHON_OLD_STORE_CASES
constexpr qint32 head_n = 38;
SqlRows sealed_history() { return v38::history38(); }
#else
constexpr qint32 head_n = 1;
SqlRows sealed_history() { return frozen_v38::release_history(); }
#endif
constexpr MigrationAdmission busy{StorageError::busy, MigrationReason::busy};
const WriteBatch probe_batch{{"PRAGMA foreign_keys", {}}};

// A disposable store and its ordinary writer, closed before the file goes.
struct Store {
    s3::DisposableFile file;
    SqliteWriter writer;
    QString path() const { return file.path(); }
    void open() {
        require(writer.open(path(), s3::setup_profile) == StorageError::none,
                "The ordinary writer opens the disposable store");
    }
};

// A raw QSQLITE connection beside the writer (fixture_lifecycle_tests.cpp's Raw pattern).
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
    void refused(const QString &sql, const QString &reason) {
        QSqlQuery query(QSqlDatabase::database(name_, false));
        require(!query.exec(sql) && query.lastError().databaseText().startsWith(reason),
                reason + " constraint on " + sql);
    }
    Raw(const Raw &) = delete;
    Raw &operator=(const Raw &) = delete;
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

  private:
    QString name_;
};

// The file's logical contents, read through SQLite: a close checkpoints the WAL into the main
// file, so bytes are compared only where the writer stays open (contract l.173). Every schema
// definition, every table's rows and the persistent settings.
std::map<QString, SqlRows> contents(const QString &path) {
    Raw raw(path);
    std::map<QString, SqlRows> out;
    SqlRows settings;
    for (const char *pragma :
         {"user_version", "application_id", "journal_mode", "page_size", "auto_vacuum", "encoding"})
        settings += raw.run(QString("PRAGMA main.") + pragma);
    out["settings"] = settings;
    out["schema"] =
        raw.run("SELECT type,name,tbl_name,sql FROM main.sqlite_schema ORDER BY type,name");
    for (const auto &table : raw.run("SELECT name FROM main.sqlite_schema WHERE type='table' AND "
                                     "name NOT LIKE 'sqlite_%' ORDER BY name"))
        out["table " + table[0].toString()] =
            raw.run("SELECT * FROM main.\"" + table[0].toString() + "\" ORDER BY rowid");
    return out;
}

using SchemaRow = std::tuple<QString, QString, QString, std::optional<QString>>;

std::vector<SchemaRow> projection_of(const sd::SuccessorEntry &entry) {
    std::vector<SchemaRow> rows;
    for (const auto &o : to_step(entry).expected_schema)
        rows.emplace_back(o.type, o.name, o.table_name, o.sql);
    std::ranges::sort(rows);
    return rows;
}

std::vector<SchemaRow> sealed_projection() {
    require(production().entries.size() == (head_n == 1 ? 1u : 15u),
            "The production list ends at its last entry, release 1 or v38");
    return projection_of(production().entries.back());
}

std::vector<SchemaRow> stored_schema(Raw &db) {
    std::vector<SchemaRow> rows;
    for (const auto &r : db.run("SELECT type,name,tbl_name,sql FROM main.sqlite_schema"))
        rows.emplace_back(r[0].toString(), r[1].toString(), r[2].toString(),
                          r[3].isNull() ? std::nullopt : std::optional{r[3].toString()});
    std::ranges::sort(rows);
    return rows;
}

std::vector<SchemaRow> stored_schema(const QString &path) {
    Raw db(path);
    return stored_schema(db);
}

// Closed by the commit without stopping_ (§8): ordinary submission reports not_open.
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
sd::V23Cancellation recording(std::shared_ptr<QList<MigrationProgress>> log) {
    return [log](const MigrationProgress &p) {
        log->append(p);
        return false;
    };
}
QList<MigrationCheckpoint> checkpoints(const QList<MigrationProgress> &log) {
    QList<MigrationCheckpoint> out;
    for (const auto &p : log)
        out.append(p.checkpoint);
    return out;
}

// The production entry, admitted and delivered.
MigrationResult fresh(SqliteWriter &writer, sd::V23Cancellation cancel = {}) {
    return s3::collect_migration<MigrationResult>([&](auto done) {
        return sd::enqueue_fresh_store(writer, std::move(cancel), std::move(done));
    });
}

// The entry through the testing friend, with A6's hooks.
MigrationResult fresh_hooked(SqliteWriter &writer,
                             std::function<void(sd::SuccessorMeterReading)> reading,
                             std::function<void()> after_commit = {}) {
    return s3::collect_migration<MigrationResult>([&](auto done) {
        return Fixture::enqueue_fresh(writer, {}, std::move(done), std::move(reading),
                                      std::move(after_commit));
    });
}

// FS6 over the shipped v1-vN statements and projections. Every step first hashes to its
// independent digest, so these are the sealed steps. Costs are §5's: an empty-store inspection
// is encoding, schema, integrity and foreign keys (4 statements; the encoding row 13 B and the
// integrity row 10 B); bootstrap is two DDL statements and one header insert bound to
// {1, 2, store identity}; each version adds its statements and one append; the final
// inspection is 6 statements and P_N + N + 3 rows.
struct FreshSchedule {
    qsizetype statements, width, rows, values, bindings;
};
FreshSchedule derived_schedule() {
    MigrationManifest manifest;
    for (const auto &entry : production().entries)
        manifest.steps.append(to_step(entry));
    require(manifest.steps.size() == head_n &&
                migration_content_sha256(manifest.steps[0]).toHex() ==
                    literal(frozen_v38::release_digest),
            "The production list is release 1, which hashes to its independent digest");

    const auto utf8 = [](const QString &value) { return qsizetype(value.toUtf8().size()); };
    FreshSchedule s{4 + 3 + 6, 187, 0, 0, 8 + 8 + 8 + utf8("subathon.sqlite-store")};
    qsizetype history_bytes = 0;
    for (const auto &step : manifest.steps) {
        s.statements += step.sql.size() + 1;
        for (const auto &sql : step.sql)
            s.width = std::max(s.width, utf8(sql));
        auto id = step.id;
        id.replace("'", "''");
        s.width = std::max(s.width, utf8("INSERT INTO main.subathon_migration_history"
                                         "(version,migration_id,content_sha256) VALUES (" +
                                         QString::number(step.version) + ",'" + id + "',X'" +
                                         QString(64, u'0') + "')"));
        history_bytes += 103 + 2 * utf8(step.id);
    }
    const auto &projection = manifest.steps.back().expected_schema;
    qsizetype schema_bytes = 0;
    for (const auto &o : projection)
        schema_bytes += 112 + 2 * (utf8(o.type) + utf8(o.name) + utf8(o.table_name) +
                                   (o.sql ? utf8(*o.sql) : 0));
    s.rows = 2 + (projection.size() + head_n + 3);
    s.values = (13 + 10) + (13 + schema_bytes + 116 + 10 + history_bytes);
    return s;
}

// #1588 B01-B08, sqlite-timer-adjustments-v1.md, and #445. One row, its columns in the order of
// the table and its values as quote() spells them, which shows the type and every byte.
struct Correction {
    QStringList names, values;
    QString table;
    explicit Correction(const QString &row, const QString &into = "subathon_timer_adjustments")
        : table(into) {
        for (const auto &column : row.split(' ')) {
            names << column.section('=', 0, 0);
            values << column.section('=', 1);
        }
    }
    Correction with(const QString &columns) const {
        const Correction changes(columns);
        auto changed = *this;
        for (qsizetype i = 0; i < changes.names.size(); ++i)
            changed.values[names.indexOf(changes.names[i])] = changes.values[i];
        return changed;
    }
    QString insert(const QString &verb = "INSERT") const {
        return verb + " INTO " + table + '(' + names.join(',') + ") VALUES(" + values.join(',') +
               ')';
    }
};
// ED02: +8 on an active Main 100 with Grace 73, debt 5 and cap 60, no time elapsed.
const Correction
    ed02("root_revision=1 root_ordinal=0 installation_ref=X'49' timer_ref=X'54' actor_ref=X'41' "
         "operation_ref=X'4F' revision_before=X'7231' revision_after=X'7232' "
         "permission_revision=X'0000000000000001' observed_utc_ms=500 reason=NULL requested_ms=8 "
         "negative_policy=NULL cap_ms=60 main_ms_before=100 grace_ms_before=73 debt_ms_before=5 "
         "phase_before=0 waiting_before=0 lifecycle_before=1 main_ms_after=100 grace_ms_after=73 "
         "debt_ms_after=0 phase_after=0 waiting_after=0 lifecycle_after=1 transitions=X'0000' "
         "main_adjustment_ms=0 debt_repaid_ms=5 debt_added_ms=0 cap_limited_ms=3 unapplied_ms=0");
// ED05: -150 from 100/7 stops at zero and finishes: MainExpired, then Finished.
const auto ed05 = ed02.with(
    "reason=X'' requested_ms=-150 negative_policy=0 cap_ms=NULL debt_ms_before=7 main_ms_after=0 "
    "debt_ms_after=7 lifecycle_after=2 transitions=X'00020005' main_adjustment_ms=-100 "
    "debt_repaid_ms=0 cap_limited_ms=0 unapplied_ms=-50");
// ED06: the same request carries the excess as debt.
const auto ed06 =
    ed05.with("reason=X'00FF' negative_policy=1 debt_ms_after=57 debt_added_ms=50 unapplied_ms=0");

// A fresh store with a real clock root (revision 1, installation I, timer T), and a raw connection
// that enforces foreign keys.
struct Corrections {
    Store s;
    std::unique_ptr<Raw> db;
    Corrections() {
        s.open();
        s3::expect_commit(fresh(s.writer).work);
        require(!Raw(s.path())
                     .run("SELECT 1 FROM sqlite_schema WHERE name='subathon_timer_adjustments'")
                     .isEmpty(),
                "The fresh store has the table of corrections");
        s.open();
        expect_w1(stage_initial(s.writer), SqliteBundleInitialDisposition::inserted, "The root");
        connect();
    }
    void connect() {
        s3::shutdown_writer(s.writer);
        db = std::make_unique<Raw>(s.path());
        db->run("PRAGMA foreign_keys=ON");
    }
    // Another synthetic root for `timer` with an operation of its own.
    void root(int revision, const QString &timer = "X'54'") {
        db->run("CREATE TEMP TABLE root AS SELECT * FROM subathon_clock_evidence WHERE revision=1");
        db->run(QString("UPDATE root SET revision=%1,operation_ref=X'0%1',timer_ref=%2")
                    .arg(revision)
                    .arg(timer));
        db->run("INSERT INTO subathon_clock_evidence SELECT * FROM root");
        db->run("DROP TABLE root");
    }
    SqlRows select(const QString &columns, const QString &where = "1") {
        return db->run("SELECT " + columns + " FROM subathon_timer_adjustments WHERE " + where +
                       " ORDER BY root_revision");
    }
    void holds(const QList<Correction> &expected, const QString &where = "1") {
        SqlRows rows;
        for (const auto &one : expected)
            rows << SqlRow(one.values.begin(), one.values.end());
        require(select("quote(" + ed02.names.join("),quote(") + ')', where) == rows,
                "Exactly these rows with every type and byte");
    }
    // After a normal open in between. A repeat answers the six numbers, the disposition, the
    // prerequisite and the warning.
    void keeps(const QList<Correction> &expected, const QList<std::array<qint64, 6>> &results) {
        for (const auto &one : expected)
            db->run(one.insert());
        db.reset();
        SqliteWriter again;
        require(again.open(s.path(), s3::setup_profile) == StorageError::none,
                "A new writer opens it");
        s3::shutdown_writer(again);
        db = std::make_unique<Raw>(s.path());
        holds(expected);
        SqlRows wanted;
        for (const auto &r : results)
            wanted << SqlRow{r[0], r[1], r[2], r[3], r[4], r[5], "accepted", "none", QVariant()};
        s3::expect_rows(select("requested_ms,main_adjustment_ms,debt_repaid_ms,debt_added_ms,"
                               "cap_limited_ms,unapplied_ms,'accepted','none',NULL"),
                        wanted, "The recorded result");
    }
};

// #445 P2-P6, sqlite-scene-publications-v1.md. The bytes "abc", the empty digest and the actors U
// and V are opaque SQL controls, never an accepted scene.
const Correction
    first("ordinal=1 installation_ref=X'49' scene_id=X'53' publication_id=X'50' "
          "revision_id=X'41' route=1 draft_id=X'44' source_id=NULL expected_id=NULL "
          "actor_ref=X'55' operation_ref=X'58' permission_revision=X'0000000000000001' "
          "utc_ms=-1 projections=0 byte_length=3 sha256=X'" +
              QString(64, u'0') + "' frozen=X'616263'",
          "subathon_scene_publications");
// P, then Q for revision B, then R restores A from P.
const auto second = first.with("ordinal=2 publication_id=X'51' revision_id=X'42' "
                               "expected_id=X'50' operation_ref=X'59'"),
           third = first.with("ordinal=3 publication_id=X'52' route=2 draft_id=NULL "
                              "source_id=X'50' expected_id=X'51'");

// A fresh store with installation I and the scene S, whose draft D is at revision B after A.
struct Publications {
    Store s;
    std::unique_ptr<Raw> db;
    Publications() {
        s.open();
        s3::expect_commit(fresh(s.writer).work);
        require(Raw(s.path()).run("SELECT count(*) FROM sqlite_schema WHERE type='table' AND "
                                  "name='subathon_scene_publications'")[0][0] == 1,
                "The fresh store has the table of publications");
        s.open();
        s3::shutdown_writer(s.writer);
        connect();
        db->run("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
        draft("X'53'", "X'44'", "X'41'");
        db->run("INSERT INTO subathon_scene_revisions "
                "VALUES(X'49',X'53',X'42',X'44',X'41',X'02')");
        db->run("UPDATE subathon_scene_drafts SET head_id=X'42'");
    }
    void reopen() {
        db.reset();
        SqliteWriter again;
        require(again.open(s.path(), s3::setup_profile) == StorageError::none,
                "A new writer opens it");
        s3::shutdown_writer(again);
        connect();
    }
    // Only while every writer is stopped.
    void connect() {
        db = std::make_unique<Raw>(s.path());
        db->run("PRAGMA foreign_keys=ON");
        require(db->run("PRAGMA foreign_keys")[0][0] == 1, "Foreign keys are enforced");
    }
    void draft(const QString &scene, const QString &draft, const QString &revision) {
        const auto key = "X'49'," + scene + ',';
        db->run("BEGIN");
        db->run("INSERT INTO subathon_scene_revisions VALUES(" + key + revision + ',' + draft +
                ",NULL,X'01')");
        db->run("INSERT INTO subathon_scene_drafts VALUES(" + key + draft + ',' + revision +
                ",NULL)");
        db->run("COMMIT");
    }
    void store(const QList<Correction> &rows) {
        for (const auto &one : rows)
            db->run(one.insert());
    }
    void holds(const QList<Correction> &expected) {
        SqlRows rows;
        for (const auto &one : expected)
            rows << SqlRow(one.values.begin(), one.values.end());
        require(db->run("SELECT quote(" + first.names.join("),quote(") +
                        ") FROM subathon_scene_publications ORDER BY ordinal") == rows,
                "Exactly these rows with every type and byte");
    }
    // The pairs that a read finds, as "PA" for publication P of revision A.
    QStringList pairs(const QString &where) {
        QStringList found;
        for (const auto &one : db->run("SELECT publication_id||revision_id FROM "
                                       "subathon_scene_publications WHERE installation_ref=X'49' "
                                       "AND " +
                                       where))
            found << one[0].toString();
        return found;
    }
    QStringList live(const QString &scene = "X'53'") {
        return pairs("scene_id=" + scene + " ORDER BY ordinal DESC LIMIT 1");
    }
    QStringList before(int ordinal) {
        return pairs(QString("scene_id=X'53' AND ordinal<%1 ORDER BY ordinal DESC").arg(ordinal));
    }
    QStringList result(const QString &actor, int route) {
        return pairs(
            QString("actor_ref=%1 AND route=%2 AND operation_ref=X'58'").arg(actor).arg(route));
    }
};
} // namespace

#ifdef SUBATHON_SNAPSHOT_CASES
#include "snapshot_cases.hpp"
#endif

class Storage035FreshStoreTests final : public QObject {
    Q_OBJECT

    // Empty head-22 and head-23 stores (STORAGE-049's recipe), for X08 and X12.
    s3::DisposableFile empty_v22_, empty_v23_;

    // X01 on `s`, whose file is absent or zero-length.
    void expect_x01(Store &s) {
        s.open();
        const auto result = fresh(s.writer);
        s3::expect_current(result, head_n, head_n);
        require_closed_unstopped(s.writer);
        s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), sealed_history(),
                        "The history rows carry the sealed version, ID and digest");
        require(stored_schema(s.path()) == sealed_projection(),
                "The schema equals the sealed projection");
    }

#ifdef SUBATHON_SNAPSHOT_CASES
    static void snapshotRows(std::initializer_list<const char *> names) {
        QTest::addColumn<QString>("kind");
        for (const auto *name : names)
            QTest::newRow(name) << QString::fromLatin1(name);
    }
#endif

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
    void initTestCase() {
        row([this] {
            build_empty_v22(empty_v22_);
            empty_v22_.copy_to(empty_v23_);
            rebuild_v23(empty_v23_);
        });
    }

#ifdef SUBATHON_SNAPSHOT_CASES
    void snapshotB_upgraded() {
        row([this] { snapshots::installed(&empty_v23_); });
    }
#endif
#ifdef SUBATHON_OLD_STORE_CASES
  private:
#else
  private slots:
#endif
#ifdef SUBATHON_SNAPSHOT_CASES
    void snapshotA() { row(snapshots::committed_cut); }
    void snapshotB() {
        row([] { snapshots::installed(nullptr); });
    }

    void snapshotC_data() { snapshotRows({"rules", "file", "installation", "history", "check"}); }
    void snapshotC() {
        QFETCH(QString, kind);
        row([&] { snapshots::invalid_source(kind); });
    }
    void snapshotD_data() { snapshotRows({"same", "different", "length"}); }
    void snapshotD() {
        QFETCH(QString, kind);
        row([&] { snapshots::credentials(kind); });
    }
    void snapshotE_data() { snapshotRows({"equal", "source", "output", "output-equal"}); }
    void snapshotE() {
        QFETCH(QString, kind);
        row([&] { snapshots::extent(kind); });
    }
    void snapshotF() { row(snapshots::disk_full); }
    void snapshotG_data() { snapshotRows({"before", "during", "after"}); }
    void snapshotG() {
        QFETCH(QString, kind);
        row([&] { snapshots::cancellation(kind); });
    }
    void snapshotH_mode() {
        row([] { snapshots::unsafe_path(false); });
    }
    void snapshotH_link() {
        row([] { snapshots::unsafe_path(true); });
    }
    void snapshotH_overlap() { row(snapshots::overlap); }
    void snapshotJ_data() { snapshotRows({"orphan", "begin", "end", "prior", "foreign"}); }
    void snapshotJ() {
        QFETCH(QString, kind);
        row([&] { snapshots::cleanup(kind); });
    }
#endif

    // E41: verify intermediate projections independently of the runner's final inspection.
    void e41_each_production_projection() {
        row([] {
            s3::DisposableFile file;
            Raw db(file.path());
            db.run("PRAGMA foreign_keys=ON");
            db.run("BEGIN IMMEDIATE");
            db.run(sd::header_ddl);
            db.run(sd::history_ddl);
            db.run("INSERT INTO subathon_catalog VALUES (1,2,'subathon.sqlite-store')");
            for (const auto &entry : production().entries) {
                for (const auto sql : entry.statements)
                    db.run(text(sql));
                require(
                    stored_schema(db) == projection_of(entry),
                    QString("v%1 schema differs from its sealed projection").arg(entry.version));
                db.run(
                    "INSERT INTO subathon_migration_history(version,migration_id,content_sha256) "
                    "VALUES (?,?,?)",
                    {entry.version, text(entry.id),
                     QByteArray::fromHex(literal(entry.step_sha256_hex))});
            }
            db.run("ROLLBACK");
        });
    }

    void sceneConstraints_data() {
        QTest::addColumn<QString>("fault");
        QTest::addColumn<QString>("reason");
        for (QString table : {"drafts", "revisions"}) {
            QStringList fields{"installation_ref", "scene_id", "draft_id"};
            fields += table == "drafts" ? QStringList{"head_id", "base_id"}
                                        : QStringList{"revision_id", "parent_id", "content"};
            for (const auto &field : fields)
                QTest::newRow(qPrintable(table + "-" + field))
                    << "UPDATE subathon_scene_" + table + " SET " + field + "=X''"
                    << QString("CHECK");
        }
        QTest::newRow("self") << QString(
                                     "UPDATE subathon_scene_revisions SET parent_id=revision_id")
                              << QString("CHECK");
        QTest::newRow("installation")
            << QString("INSERT INTO subathon_scene_drafts VALUES(X'58',X'53',X'44',X'41',NULL)")
            << QString("FOREIGN KEY");
        QTest::newRow("head") << QString("UPDATE subathon_scene_drafts SET head_id=X'42'")
                              << QString("FOREIGN KEY");
        QTest::newRow("parent")
            << QString(
                   "UPDATE subathon_scene_revisions SET parent_id=X'42' WHERE revision_id=X'41'")
            << QString("FOREIGN KEY");
        QTest::newRow("draft") << QString("COMMIT") << QString("FOREIGN KEY");
        QTest::newRow("draft-key")
            << QString("INSERT INTO subathon_scene_drafts SELECT * FROM subathon_scene_drafts")
            << QString("UNIQUE");
        QTest::newRow("revision-key")
            << QString(
                   "UPDATE subathon_scene_revisions SET revision_id=X'42' WHERE revision_id=X'41'")
            << QString("UNIQUE");
        QTest::newRow("revision-unique")
            << QString(
                   "INSERT INTO subathon_scene_revisions SELECT * FROM subathon_scene_revisions")
            << QString("UNIQUE");
    }
    void sceneConstraints() {
        QFETCH(QString, fault);
        QFETCH(QString, reason);
        row([&] {
            Store s;
            s.open();
            s3::expect_current(fresh(s.writer), head_n, head_n);
            Raw db(s.path());
            db.run("PRAGMA foreign_keys=ON");
            db.run("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
            db.run("BEGIN");
            for (const auto &pair : {QString("X'41',X'44'"), QString("X'42',X'45'")}) {
                db.run("INSERT INTO subathon_scene_revisions VALUES(X'49',X'53'," + pair +
                       ",NULL,X'01')");
                db.run("INSERT INTO subathon_scene_drafts SELECT "
                       "installation_ref,scene_id,draft_id,revision_id,NULL FROM "
                       "subathon_scene_revisions WHERE draft_id=" +
                       pair.right(5));
            }
            db.run("COMMIT");
            db.run("BEGIN");
            if (fault == "COMMIT")
                db.run("INSERT INTO subathon_scene_revisions "
                       "VALUES(X'49',X'53',X'58',X'58',NULL,X'01')");
            if (fault.startsWith("INSERT INTO subathon_scene_drafts VALUES"))
                db.run("INSERT INTO subathon_scene_revisions "
                       "VALUES(X'58',X'53',X'41',X'44',NULL,X'01')");
            db.refused(fault, reason);
            db.run("ROLLBACK");
        });
    }

    // #1574 D. An empty reason is an accepted row.
    void historyConstraints_data() {
        QTest::addColumn<QString>("sql");
        QTest::addColumn<QString>("reason");
        const auto put = [](const char *name, const char *table, const char *values,
                            const char *reason = "") {
            QTest::newRow(name) << QString("INSERT INTO subathon_%1 VALUES(%2)").arg(table, values)
                                << QString(reason);
        };
        const auto *reporting = "reporting_currency", *manual = "manual_history",
                   *days = "history_days";
        put("reporting-key", reporting, "X'49',1,X'555344',X'41',5,X'50'", "UNIQUE");
        put("reporting-operation", reporting, "X'49',2,X'555344',X'41',5,X'4F'", "UNIQUE");
        put("reporting-installation", reporting, "X'58',1,X'555344',X'41',5,X'50'", "FOREIGN KEY");
        put("reporting-revision", reporting, "X'49',0,X'555344',X'41',5,X'50'", "CHECK");
        put("reporting-code", reporting, "X'49',2,X'757364',X'41',5,X'50'", "CHECK");
        put("reporting-actor", reporting, "X'49',2,X'555344',zeroblob(257),5,X'50'", "CHECK");
        put("manual-key", manual, "X'49',20806,X'41',X'42',1,X'31',X'41',5,X'50'", "UNIQUE");
        put("manual-operation", manual, "X'49',20806,X'41',X'42',2,X'31',X'41',5,X'4F'", "UNIQUE");
        put("manual-installation", manual, "X'58',20806,X'41',X'42',1,X'31',X'41',5,X'50'",
            "FOREIGN KEY");
        put("manual-revision", manual, "X'49',20806,X'41',X'42',0,X'31',X'41',5,X'50'", "CHECK");
        put("manual-code", manual, "X'49',20806,zeroblob(65),X'42',1,X'31',X'41',5,X'50'", "CHECK");
        put("manual-same-code", manual, "X'49',20806,X'41',X'41',1,X'31',X'41',5,X'50'", "CHECK");
        put("manual-long", manual, "X'49',20806,X'41',X'42',2,zeroblob(513),X'41',5,X'50'",
            "CHECK");
        put("manual-empty", manual, "X'49',20806,X'41',X'42',2,X'',X'41',5,X'50'", "CHECK");
        put("manual-removal", manual, "X'49',20806,X'41',X'42',2,NULL,X'41',5,X'50'");
        put("manual-reversed", manual, "X'49',20806,X'42',X'41',1,X'31',X'41',5,X'50'");
        put("day-key", days, "X'49',X'50',X'43',20806,X'02'", "UNIQUE");
        put("day-installation", days, "X'58',X'50',X'43',20806,X'02'", "FOREIGN KEY");
        put("day-provider", days, "X'49',zeroblob(257),X'43',20806,X'02'", "CHECK");
        put("day-batch", days, "X'49',X'50',X'44',20806,zeroblob(532481)", "CHECK");
        put("day-configuration", days, "X'49',X'50',X'44',20806,X'02'");
    }
    void historyConstraints() {
        QFETCH(QString, sql);
        QFETCH(QString, reason);
        row([&] {
            Store s;
            s.open();
            s3::expect_current(fresh(s.writer), head_n, head_n);
            Raw db(s.path());
            db.run("PRAGMA foreign_keys=ON");
            db.run("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
            // Only reporting currency and manual history share operation X'4F'. Past-day batches
            // have no operation column.
            db.run(
                "INSERT INTO subathon_reporting_currency VALUES(X'49',1,X'455552',X'41',5,X'4F')");
            db.run("INSERT INTO subathon_manual_history VALUES(X'49',20806,X'41',X'42',1,X'302E38',"
                   "X'41',5,X'4F')");
            db.run("INSERT INTO subathon_history_days VALUES(X'49',X'50',X'43',20806,X'01')");
            const auto rows = [&] {
                SqlRows all;
                for (auto table : v33::tables)
                    all += db.run("SELECT * FROM " + rates_015::qtext(table));
                return all;
            };
            const auto before = rows();
            if (reason.isEmpty())
                db.run(sql);
            else
                db.refused(sql, reason);
            const auto after = rows();
            require(before.size() == 3 && after.size() == (reason.isEmpty() ? 4 : 3) &&
                        std::ranges::all_of(before, [&](auto &r) { return after.contains(r); }),
                    "Earlier rows stay unchanged");
        });
    }

    // #1616 C1. An empty reason is an accepted row.
    void rateStateConstraints_data() {
        QTest::addColumn<QString>("values");
        QTest::addColumn<QString>("reason");
        const std::tuple<const char *, const char *, const char *> cases[]{
            {"smallest", "X'49',X'01'", ""},
            {"largest", "zeroblob(4096),zeroblob(65536)", ""},
            {"installation-null", "NULL,X'01'", "NOT NULL"},
            {"installation-text", "'I',X'01'", "CHECK"},
            {"installation-empty", "X'',X'01'", "CHECK"},
            {"installation-long", "zeroblob(4097),X'01'", "CHECK"},
            {"installation-twice", "X'49',X'01'),(X'49',X'02'", "UNIQUE"},
            {"installation-unknown", "X'58',X'01'", "FOREIGN KEY"},
            {"document-null", "X'49',NULL", "NOT NULL"},
            {"document-text", "X'49','RFS1'", "CHECK"},
            {"document-empty", "X'49',X''", "CHECK"},
            {"document-long", "X'49',zeroblob(65537)", "CHECK"}};
        for (const auto &[name, values, reason] : cases)
            QTest::newRow(name) << QString(values) << QString(reason);
    }
    void rateStateConstraints() {
        QFETCH(QString, values);
        QFETCH(QString, reason);
        row([&] {
            Store s;
            s.open();
            s3::expect_current(fresh(s.writer), head_n, head_n);
            Raw db(s.path());
            db.run("PRAGMA foreign_keys=ON");
            const QString parent = values.startsWith("zeroblob(4096)") ? "zeroblob(4096)" : "X'49'";
            db.run("INSERT INTO subathon_account_installation VALUES(1," + parent +
                   ",X'45',X'52')");
            const auto sql = "INSERT INTO subathon_rate_sync_state VALUES(" + values + ")";
            if (reason.isEmpty())
                db.run(sql);
            else
                db.refused(sql, reason);
            require(db.run("SELECT * FROM subathon_rate_sync_state").size() == reason.isEmpty(),
                    "Only the accepted row is stored");
        });
    }

    // #1682. One column of a sound row changes. An empty reason is an accepted row.
    void setupSectionConstraints_data() {
        QTest::addColumn<QString>("values");
        QTest::addColumn<QString>("reason");
        const auto times = [](int count, const char *text) {
            return QString("replace(hex(zeroblob(%1)),'00',%2)").arg(count).arg(text);
        };
        const QStringList sound{"X'49'", "'a'", "1", "'a'", "X'41'", "0"};
        const auto add = [&](const char *name, int column, const QString &value, auto reason) {
            auto values = sound;
            values[column] = value;
            QTest::newRow(name) << values.join(',') << QString(reason);
        };
        // char(252) has two bytes. 32 of them fill a section name, and 33 exceed only the bytes.
        const QString greatest = "9223372036854775807", longest = "zeroblob(4096)";
        add("smallest", 0, sound[0], "");
        QTest::newRow("largest") << QStringList{longest,  times(32, "char(252)"),
                                                greatest, times(262144, "'a'"),
                                                longest,  greatest}
                                        .join(',')
                                 << QString();
        const char *const columns[]{"installation", "section", "revision",
                                    "document",     "account", "time"};
        const QStringList wrong_types{"'I'", "X'61'", "'1x'", "X'61'", "'A'", "0.5"};
        for (int i = 0; i < 6; ++i) {
            add(qPrintable(QString("%1-null").arg(columns[i])), i, "NULL", "NOT NULL");
            add(qPrintable(QString("%1-type").arg(columns[i])), i, wrong_types[i], "CHECK");
        }
        for (int i : {0, 1, 3, 4})
            add(qPrintable(QString("%1-empty").arg(columns[i])), i, i % 4 ? "''" : "X''", "CHECK");
        add("installation-long", 0, "zeroblob(4097)", "CHECK");
        add("section-long", 1, times(65, "'a'"), "CHECK");
        add("section-bytes", 1, times(33, "char(252)"), "CHECK");
        add("document-long", 3, times(262145, "'a'"), "CHECK");
        add("document-bytes", 3, times(131073, "char(252)"), "CHECK");
        add("account-long", 4, "zeroblob(4097)", "CHECK");
        add("revision-zero", 2, "0", "CHECK");
        add("time-negative", 5, "-1", "CHECK");
        add("key-twice", 5, "0),(" + sound.join(','), "UNIQUE");
        add("installation-unknown", 0, "X'58'", "FOREIGN KEY");
    }
    void setupSectionConstraints() {
        QFETCH(QString, values);
        QFETCH(QString, reason);
        row([&] {
            Store s;
            s.open();
            s3::expect_current(fresh(s.writer), head_n, head_n);
            Raw db(s.path());
            db.run("PRAGMA foreign_keys=ON");
            const QString parent = values.startsWith("zeroblob(4096)") ? "zeroblob(4096)" : "X'49'";
            db.run("INSERT INTO subathon_account_installation VALUES(1," + parent +
                   ",X'45',X'52')");
            const auto sql = "INSERT INTO subathon_setup_sections VALUES(" + values + ")";
            if (reason.isEmpty())
                db.run(sql);
            else
                db.refused(sql, reason);
            require(db.run("SELECT * FROM subathon_setup_sections").size() == reason.isEmpty(),
                    "Only the accepted row is stored");
        });
    }

    // #1875. One column of a sound row changes. An empty reason is an accepted row.
    void restoreConstraints_data() {
        QTest::addColumn<QString>("values");
        QTest::addColumn<QString>("reason");
        const QStringList sound{
            "1",   "X'" + QString(64, 'a') + "'", "5", "X'0000000000000007'", "0", "NULL", "NULL",
            "NULL"};
        const auto add = [&](const char *name, const QMap<int, QString> &changes, auto reason) {
            auto values = sound;
            for (auto it = changes.begin(); it != changes.end(); ++it)
                values[it.key()] = it.value();
            QTest::newRow(name) << values.join(',') << QString(reason);
        };
        const QString id = "zeroblob(4096)", actor = "zeroblob(256)";
        add("waiting", {}, "");
        add("no-receipt", {{3, "NULL"}}, "");
        add("largest", {{4, "9223372036854775807"}}, "");
        add("before-1970", {{2, "-1"}}, "");
        add("decided", {{5, id}, {6, actor}, {7, "6"}}, "");
        add("ordinal-zero", {{0, "0"}}, "CHECK");
        add("restore-null", {{1, "NULL"}}, "NOT NULL");
        add("restore-short", {{1, "zeroblob(31)"}}, "CHECK");
        add("restore-text", {{1, "hex(zeroblob(16))"}}, "CHECK");
        add("restore-without-marker", {{1, "zeroblob(32)"}}, "FOREIGN KEY");
        add("time-null", {{2, "NULL"}}, "NOT NULL");
        add("time-text", {{2, "'soon'"}}, "CHECK");
        add("receipt-short", {{3, "X'07'"}}, "CHECK");
        add("receipt-zero", {{3, "zeroblob(8)"}}, "CHECK");
        add("receipt-integer", {{3, "7"}}, "CHECK");
        add("group-null", {{4, "NULL"}}, "NOT NULL");
        add("group-negative", {{4, "-1"}}, "CHECK");
        add("decision-alone", {{5, "X'44'"}}, "CHECK");
        add("actor-alone", {{6, "X'41'"}}, "CHECK");
        add("decided-time-alone", {{7, "6"}}, "CHECK");
        add("decision-without-actor", {{5, "X'44'"}, {7, "6"}}, "CHECK");
        add("decision-without-time", {{5, "X'44'"}, {6, "X'41'"}}, "CHECK");
        add("decision-empty", {{5, "X''"}, {6, actor}, {7, "6"}}, "CHECK");
        add("decision-long", {{5, "zeroblob(4097)"}, {6, actor}, {7, "6"}}, "CHECK");
        add("actor-long", {{5, id}, {6, "zeroblob(257)"}, {7, "6"}}, "CHECK");
        add("decided-time-text", {{5, id}, {6, actor}, {7, "'now'"}}, "CHECK");
        QTest::newRow("restore-twice")
            << sound.join(',') + "),(2" + sound.join(',').mid(1) << QString("UNIQUE");
    }
    void restoreConstraints() {
        QFETCH(QString, values);
        QFETCH(QString, reason);
        row([&] {
            Store s;
            s.open();
            s3::expect_current(fresh(s.writer), head_n, head_n);
            Raw db(s.path());
            db.run("PRAGMA foreign_keys=ON");
            db.run("INSERT INTO subathon_account_installation VALUES(1,X'49',X'45',X'52')");
            db.run("INSERT INTO subathon_restore_markers VALUES(X'" + QString(64, 'a') + "')");
            const auto sql = "INSERT INTO subathon_restores VALUES(" + values + ")";
            if (reason.isEmpty())
                db.run(sql);
            else
                db.refused(sql, reason);
            require(db.run("SELECT * FROM subathon_restores").size() == reason.isEmpty(),
                    "Only the accepted row is stored");
        });
    }

    void B01_debt_first() {
        row([] { Corrections().keeps({ed02}, {{8, 0, 5, 0, 3, 0}}); });
    }
    void B02_stops_at_zero() {
        row([] { Corrections().keeps({ed05}, {{-150, -100, 0, 0, 0, -50}}); });
    }
    void B03_becomes_debt() {
        row([] { Corrections().keeps({ed06}, {{-150, -100, 0, 50, 0, 0}}); });
    }
    void B04_signed_minimum() { // ED08 from 1/0.
        row([] {
            using Range = std::numeric_limits<qint64>;
            Corrections().keeps(
                {ed06.with("requested_ms=-9223372036854775808 main_ms_before=1 "
                           "debt_ms_before=0 debt_ms_after=9223372036854775807 "
                           "main_adjustment_ms=-1 debt_added_ms=9223372036854775807")},
                {{Range::min(), -1, 0, Range::max(), 0, 0}});
        });
    }
    void B05_largest_values_and_no_effect() {
        row([] {
            // Every byte value in turn, `size` in all, from `first` on.
            const auto bytes = [](int size, int first) {
                QByteArray all(size, 0);
                std::iota(all.begin(), all.end(), char(first));
                return "X'" + QString::fromLatin1(all.toHex().toUpper()) + "'";
            };
            // 4096 observation batches and the editorial one, each with four transitions.
            const auto largest = ed02.with(
                "installation_ref=" + bytes(4096, 0) + " timer_ref=" + bytes(4096, 1) +
                " actor_ref=" + bytes(256, 2) + " operation_ref=" + bytes(256, 3) +
                " revision_before=" + bytes(256, 4) + " revision_after=" + bytes(256, 5) +
                " reason=" + bytes(256, 6) + " transitions=X'" +
                QString("0400010205").repeated(4097) +
                "' permission_revision=X'FFFFFFFFFFFFFFFF' observed_utc_ms=-1 requested_ms=-1 "
                "negative_policy=2 cap_ms=9223372036854775807 debt_ms_before=0 main_ms_after=99 "
                "main_adjustment_ms=-1 debt_repaid_ms=0 cap_limited_ms=0");
            const auto zero = ed02.with(
                "root_revision=2 operation_ref=X'32' reason=X'' requested_ms=0 cap_ms=NULL "
                "debt_ms_before=0 debt_repaid_ms=0 cap_limited_ms=0");
            const auto held =
                ed02.with("root_revision=3 operation_ref=X'33' main_ms_before=60 debt_ms_before=0 "
                          "main_ms_after=60 debt_repaid_ms=0 cap_limited_ms=8");
            Corrections c;
            c.root(2);
            c.root(3);
            c.keeps({largest, zero, held},
                    {{-1, -1, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {8, 0, 0, 0, 8, 0}});
            require(c.select("typeof(reason)") == SqlRows{{"blob"}, {"blob"}, {"null"}},
                    "An empty reason is not an absent one");
        });
    }
    void B06_each_constraint() {
        row([] {
            Corrections c;
            const auto refuse = [&](const Correction &sound, const QString &changes,
                                    const QString &constraint) {
                for (const auto &change : changes.split(' ')) {
                    c.db->refused(sound.with(change).insert(),
                                  QString(constraint).replace("%1", change.section('=', 0, 0)));
                    c.holds({});
                }
            };
            const QString check = "CHECK constraint failed: ";
            refuse(ed02,
                   "installation_ref=X'' installation_ref=zeroblob(4097) timer_ref=X'' "
                   "timer_ref=zeroblob(4097) actor_ref=X'' actor_ref=zeroblob(257) actor_ref='A' "
                   "operation_ref=X'' operation_ref=zeroblob(257) revision_before=X'' "
                   "revision_before=zeroblob(257) revision_after=X'' revision_after=zeroblob(257) "
                   "permission_revision=zeroblob(8) permission_revision=X'01' root_revision=0 "
                   "root_ordinal=1 phase_before=2 waiting_before=2 lifecycle_before=0 "
                   "lifecycle_before=2 phase_after=2 waiting_after=2 lifecycle_after=0 "
                   "lifecycle_after=3 main_ms_before=-1 grace_ms_before=-1 debt_ms_before=-1 "
                   "main_ms_after=-1 grace_ms_after=-1 debt_ms_after=-1 debt_repaid_ms=-1 "
                   "debt_added_ms=-1 cap_limited_ms=-1 observed_utc_ms=0.5 requested_ms=0.5 "
                   "main_adjustment_ms=0.5 debt_repaid_ms=0.5 unapplied_ms=0.5 transitions=X'00' "
                   "transitions=zeroblob(20486)",
                   check + "typeof(%1)=");
            refuse(ed02, "reason=zeroblob(257) reason='text' cap_ms=-1 cap_ms=0.5",
                   check + "%1 IS NULL OR (typeof(%1)=");
            const auto policy = check + "(requested_ms<0 AND typeof(negative_policy)=";
            refuse(ed02, "negative_policy=0 requested_ms=-8", policy); // Extra and missing.
            refuse(ed06, "negative_policy=3 negative_policy=-1", policy);
            refuse(ed02, "revision_after=X'7231'", check + "revision_after<>revision_before");
            refuse(ed02, "root_revision=9", "FOREIGN KEY constraint failed");
            for (const auto &name : ed02.names) // A missing root_revision gets a new number.
                if (!QString("root_revision reason negative_policy cap_ms").contains(name))
                    refuse(ed02, name + "=NULL",
                           "NOT NULL constraint failed: subathon_timer_adjustments.%1");
            c.db->run(ed02.insert());
            c.holds({ed02});
        });
    }
    void B07_a_stored_correction_stays() {
        row([] {
            Corrections c;
            c.root(2);
            c.db->run(ed06.insert());
            const auto same_operation = ed02.with("root_revision=2"),
                       same_root = ed02.with("operation_ref=X'32'");
            for (const auto &[sql, reason] : QList<std::pair<QString, QString>>{
                     {same_operation.insert(), "exists"},
                     {same_root.insert(), "exists"},
                     {same_operation.insert("INSERT OR REPLACE"), "exists"},
                     {same_root.insert("INSERT OR REPLACE"), "exists"},
                     {"UPDATE subathon_timer_adjustments SET reason=X'01'", "update"},
                     {"DELETE FROM subathon_timer_adjustments", "delete"}}) {
                c.db->refused(sql, "timer adjustment " + reason);
                c.holds({ed06});
            }
            const auto sound = same_root.with("root_revision=2");
            c.db->run(sound.insert());
            c.holds({ed06, sound});
        });
    }
    void B08_lookup_and_newest() {
        row([] {
            Corrections c;
            c.root(2);
            c.root(3, "X'55'");
            // The same operation of two accounts, the later correction with the earlier time.
            const auto first = ed02.with("observed_utc_ms=900"),
                       second = ed06.with("root_revision=2 actor_ref=X'42' observed_utc_ms=100"),
                       other = ed02.with("root_revision=3 timer_ref=X'55'");
            for (const auto &one : {first, second, other})
                c.db->run(one.insert());
            const QString timer = "installation_ref=X'49' AND timer_ref=X'54'",
                          key = timer + " AND operation_ref=X'4F' AND actor_ref=",
                          all = "SELECT * FROM subathon_timer_adjustments WHERE ",
                          newest = all + timer + " ORDER BY root_revision DESC LIMIT 1",
                          plan = "EXPLAIN QUERY PLAN ",
                          used = "SEARCH subathon_timer_adjustments USING INDEX %1 "
                                 "(installation_ref=? AND timer_ref=?%2)";
            c.holds({first}, key + "X'41'");
            c.holds({second}, key + "X'42'");
            require(c.db->run(newest)[0][0] == 2, "The greatest root is the newest correction");
            const auto lookup = c.db->run(plan + all + key + "X'41'"),
                       latest = c.db->run(plan + newest);
            require(lookup.size() == 1 && latest.size() == 1, "One step, so no temporary sort");
            QCOMPARE(lookup[0].last(), used.arg("sqlite_autoindex_subathon_timer_adjustments_1",
                                                " AND actor_ref=? AND operation_ref=?"));
            QCOMPARE(latest[0].last(), used.arg("subathon_timer_adjustments_latest", ""));
        });
    }

    // #445. The greatest ordinal of a scene is live, and a restore adds a new row.
    void P2_first_selection() {
        row([] {
            Publications p;
            p.store({first});
            p.reopen();
            p.holds({first});
            require(p.live() == QStringList{"PA"} && p.result("X'55'", 1) == QStringList{"PA"},
                    "Only P with A is live, and the operation finds it");
        });
    }
    void P3_restore_appends() {
        row([] {
            Publications p;
            p.store({first, second, third});
            p.reopen();
            p.holds({first, second, third});
            require(p.live() == QStringList{"RA"}, "The restore is live");
            require(p.before(4) == QStringList{"RA", "QB", "PA"} &&
                        p.before(2) == QStringList{"PA"},
                    "The history keeps every entry");
            require(p.result("X'55'", 1) == QStringList{"PA"} &&
                        p.result("X'55'", 2) == QStringList{"RA"},
                    "The route is part of the operation");
            require(p.db->run("SELECT hex(head_id) FROM subathon_scene_drafts") == SqlRows{{"42"}},
                    "The draft stays at B");
        });
    }
    void P4_each_constraint() {
        row([] {
            Publications p;
            p.store({first});
            const auto refuse = [&](const Correction &sound, const QString &changes,
                                    const QString &constraint) {
                for (const auto &change : changes.split(' ')) {
                    p.db->refused(sound.with(QString(change).replace('&', ' ')).insert(),
                                  QString(constraint).replace("%1", change.section('=', 0, 0)));
                    p.holds({first});
                }
            };
            const QString check = "CHECK constraint failed: ";
            for (const QString name : {"installation_ref", "scene_id", "publication_id",
                                       "revision_id", "actor_ref", "operation_ref"}) {
                const auto most = name == "installation_ref" ? 4097 : 257;
                refuse(second, QString("%1=X'' %1=zeroblob(%2) %1='A'").arg(name).arg(most),
                       check + "typeof(%1)=");
            }
            refuse(second,
                   "ordinal=0 ordinal=-1 route=0 route=3 route='x' permission_revision=zeroblob(8) "
                   "permission_revision=X'01' permission_revision=1 utc_ms=0.5 utc_ms='now' "
                   "projections=-1 projections=8 projections=0.5 byte_length=2 byte_length=4 "
                   "byte_length='x' sha256=zeroblob(31) sha256=zeroblob(33) "
                   "sha256=hex(zeroblob(16)) frozen='abc' frozen=X''&byte_length=0 "
                   "frozen=zeroblob(8388609)&byte_length=8388609",
                   check + "typeof(%1)=");
            const auto restore = third.with("ordinal=2 expected_id=X'50' operation_ref=X'59'");
            // Empty, too long, no BLOB, or the publication itself.
            const QString optional = "%1=X'' %1=zeroblob(257) %1='A'";
            refuse(second, QString(optional).replace("%1", "draft_id"), check + "%1 IS NULL OR (");
            refuse(second, QString(optional + " %1=X'51'").replace("%1", "expected_id"),
                   check + "%1 IS NULL OR (");
            refuse(restore, QString(optional + " %1=X'52'").replace("%1", "source_id"),
                   check + "%1 IS NULL OR (");
            const QString route = check + "(route=1 AND draft_id IS NOT NULL";
            refuse(second, "draft_id=NULL source_id=X'50' route=2", route);
            refuse(restore, "source_id=NULL draft_id=X'44' expected_id=NULL route=1", route);
            for (const auto &name : first.names) // A missing ordinal gets a new number.
                if (!QString("ordinal draft_id source_id expected_id").contains(name))
                    refuse(second, name + "=NULL",
                           "NOT NULL constraint failed: subathon_scene_publications.%1");
            p.store(
                {second.with("frozen=X'61' byte_length=1"),
                 second.with("ordinal=3 publication_id=zeroblob(256) expected_id=X'51' "
                             "actor_ref=zeroblob(256) operation_ref=zeroblob(256) projections=7 "
                             "frozen=zeroblob(8388608) byte_length=8388608")});
            require(p.db->run("SELECT length(frozen),byte_length FROM subathon_scene_publications "
                              "ORDER BY ordinal") == SqlRows{{3, 3}, {1, 1}, {8388608, 8388608}},
                    "The shortest and the longest text are accepted");
        });
    }
    void P5_a_stored_publication_stays() {
        row([] {
            Publications p;
            p.draft("X'53'", "X'45'", "X'43'"); // Draft E of the same scene, at revision C.
            p.draft("X'54'", "X'44'", "X'41'"); // The scene T with its own D and A.
            const auto other = first.with("ordinal=2 scene_id=X'54' publication_id=X'4F' "
                                          "operation_ref=X'5A'");
            p.store({first, other});
            const auto sound = second.with("ordinal=3");
            const auto refuse = [&](const QString &sql, const QString &reason) {
                p.db->refused(sql, reason);
                p.holds({first, other});
            };
            for (const auto &row :
                 {sound.with("revision_id=X'5A'"), sound.with("revision_id=X'43'"),
                  sound.with("expected_id=X'4F'"),
                  third.with("expected_id=X'50' revision_id=X'42'")})
                refuse(row.insert(), "FOREIGN KEY constraint failed");
            refuse("UPDATE subathon_scene_publications SET utc_ms=0", "scene publication update");
            refuse("DELETE FROM subathon_scene_publications", "scene publication delete");
            for (const auto &row :
                 {sound.with("ordinal=1"), sound.with("publication_id=X'50' expected_id=NULL"),
                  sound.with("operation_ref=X'58'")})
                for (const QString verb : {"INSERT", "INSERT OR REPLACE"}) {
                    refuse(row.insert(verb), "scene publication exists");
                    refuse(row.insert(verb).replace("(ordinal,", "(rowid,"),
                           "scene publication exists");
                }
            p.store({sound});
            p.holds({first, other, sound});
        });
    }
    void P6_lookup_and_order() {
        row([] {
            Publications p;
            p.draft("X'54'", "X'44'", "X'41'");
            // One operation of two accounts around another scene, with falling UTC times.
            p.store({first.with("utc_ms=900"),
                     first.with("ordinal=2 scene_id=X'54' publication_id=X'4F' operation_ref=X'59' "
                                "utc_ms=500"),
                     second.with("ordinal=3 actor_ref=X'56' operation_ref=X'58' utc_ms=100")});
            const auto unchanged = [&] {
                return p.live() == QStringList{"QB"} && p.live("X'54'") == QStringList{"OA"} &&
                       p.before(3) == QStringList{"PA"} &&
                       p.db->run("SELECT count(*) FROM subathon_scene_publications")[0][0] == 3;
            };
            require(p.result("X'55'", 1) == QStringList{"PA"} &&
                        p.result("X'56'", 1) == QStringList{"QB"},
                    "Each account finds its own result");
            require(unchanged(), "The ordinal orders one scene, not the time");
            p.db->run("BEGIN");
            p.store({third.with("ordinal=4")});
            require(p.live() == QStringList{"RA"}, "The new row is live before the commit");
            p.db->run("ROLLBACK");
            require(unchanged(), "The earlier publication is live again");
            const QString scene = "installation_ref=X'49' AND scene_id=X'53'",
                          last = " ORDER BY ordinal DESC LIMIT 1";
            const auto plan = [&](const QString &where, int index, const QString &terms) {
                const auto steps = p.db->run(
                    "EXPLAIN QUERY PLAN SELECT * FROM subathon_scene_publications WHERE " + where);
                require(steps.size() == 1, "One step, so no temporary sort");
                QCOMPARE(steps[0].last(), QString("SEARCH subathon_scene_publications USING INDEX "
                                                  "sqlite_autoindex_subathon_scene_publications_%1 "
                                                  "(installation_ref=? AND %2)")
                                              .arg(index)
                                              .arg(terms));
            };
            plan("installation_ref=X'49' AND actor_ref=X'55' AND route=1 AND operation_ref=X'58'",
                 4, "actor_ref=? AND route=? AND operation_ref=?");
            plan(scene + last, 1, "scene_id=?");
            plan(scene + " AND ordinal<3" + last, 1, "scene_id=? AND ordinal<?");
        });
    }

    void x01_new_path() {
        row([this] {
            Store s;
            require(!QFile::exists(s.path()), "No file at the path");
            expect_x01(s);
        });
    }

    void x02_zero_length_file() {
        row([this] {
            Store s;
            s.file.create_blank();
            require(QFileInfo(s.path()).size() == 0, "An existing zero-length file");
            expect_x01(s);
        });
    }

    void x03_reopen_after_fresh_store() {
        row([this] {
            Store s;
            expect_x01(s);
            require(s.writer.open(s.path(), s3::setup_profile) == StorageError::none,
                    "open() returns none");
            require(head(s.writer) == head_n && routed(s.writer), "Head 1, governing and routed");
            in_session(s.writer, [](const auto &session) {
                require(!sd::CatalogWriterAccess::verified_v22(session) &&
                            !sd::CatalogWriterAccess::verified_v23(session),
                        "verified_v22 and verified_v23 are false");
                require(sd::CatalogWriterAccess::verified_release(session) &&
                            !sd::CatalogWriterAccess::verified_v38(session),
                        "Release 1 has its own witness and not that of v38");
            });
            expect_w1(stage_initial(s.writer), SqliteBundleInitialDisposition::inserted,
                      "W1 initial staging at the fresh head");
            expect_w1_rows(w1_rows(s.writer), initial_w1_rows(), "Fresh head after W1");
            (void)s3::owner_pragmas(s.writer, probe_batch); // a governed batch commits
        });
    }

    void x04_no_hold_wal_and_foreign_keys() {
        row([] {
            // The production entry takes no Ops02UpdateHold and no V23StoppedWriterLease.
            static_assert(
                std::is_same_v<decltype(&sd::enqueue_fresh_store),
                               MigrationAdmission (*)(SqliteWriter &, sd::V23Cancellation,
                                                      SqliteMigrationRunner::Completion)>);
            Store s;
            s.open();
            const auto log = std::make_shared<QList<MigrationProgress>>();
            s3::expect_current(fresh(s.writer, recording(log)), head_n, head_n);
            // The runner's checkpoints, not the v23 job's: before_begin first, before_commit last,
            // and one before_statement per compiled statement of release 1.
            const auto order = checkpoints(*log);
            qsizetype statements = 0;
            qint32 version = 0;
            for (const auto &p : *log)
                if (p.checkpoint == MigrationCheckpoint::before_statement) {
                    require(p.version >= version, "Statements run in version order");
                    version = p.version;
                    ++statements;
                }
            require(!order.isEmpty() && order.front() == MigrationCheckpoint::before_begin &&
                        order.back() == MigrationCheckpoint::before_commit && statements == 195 &&
                        version == head_n,
                    "Runner checkpoints: before_begin, 195 statements of release 1, before_commit");
            require(s3::cancelled_main_bytes(s.path()).size() >= 100,
                    "The stopped main file's header says WAL (read and write versions 2)");
            s.open();
            const auto rows = s3::owner_pragmas(
                s.writer, WriteBatch{{"PRAGMA journal_mode", {}}, {"PRAGMA foreign_keys", {}}});
            s3::expect_rows(rows[0], {{QString("wal")}}, "journal_mode is wal");
            s3::expect_rows(rows[1], {{s3::integer(1)}}, "foreign_keys is 1");
        });
    }

    void x05_meter_reading() {
        row([] {
            Store s;
            s.open();
            std::optional<sd::SuccessorMeterReading> reading;
            s3::expect_current(fresh_hooked(s.writer, [&reading](auto r) { reading = r; }), head_n,
                               head_n);
            const auto derived = derived_schedule();
            require(derived.statements == 209 && derived.rows == 414 && derived.values == 470'699 &&
                        derived.bindings == 45 && derived.width == 8'804 && derived.width <= 65'536,
                    "FS6 at release 1 equals the 609.16 empty-store values");
            require(reading.has_value(), "at_before_commit ran");
            require(reading->statements == 0 && reading->rows == 0 && reading->values == 0 &&
                        reading->bindings == 0,
                    QString("Remaining statements, rows, values and bindings are 0 (got %1, %2, "
                            "%3, %4)")
                        .arg(reading->statements)
                        .arg(reading->rows)
                        .arg(reading->values)
                        .arg(reading->bindings));
            require(reading->statement_utf8_bytes == derived.width,
                    "The reading's width equals the sealed 8,804");
        });
    }

    void x06_fresh_allowance_gate() {
        row([] {
            const auto derived = derived_schedule();
            const sd::SuccessorAllowance expected{derived.statements, derived.width, derived.rows,
                                                  derived.values};
            require(production().fresh.has_value() && same(*production().fresh, expected),
                    "The production list carries the fresh seal {209, 8,804, 414, 470,699}");
            for (const auto &outcome :
                 {sd::compile_successor_catalog(production()), sd::compiled_successor_catalog()}) {
                const auto *compiled = std::get_if<sd::CompiledSuccessorCatalog>(&outcome);
                require(compiled != nullptr, "The production list compiles");
                require(compiled->fresh.has_value() && same(*compiled->fresh, expected),
                        "The computed fresh allowance equals its seal and the derived values");
                const auto &a = *compiled->fresh;
                require(a.statements <= 256 && a.statement_utf8_bytes <= 65536 &&
                            a.result_rows <= 4096 && a.result_value_bytes <= 4'194'304,
                        "The fresh allowance is within the 943.1 caps");
            }
        });
    }

    void x07_verify_only_at_head_n() {
        row([this] {
            Store s;
            expect_x01(s);
            s.open();
            const auto before = file_state(s.path());
            s3::expect_current(fresh(s.writer), head_n, 0);
            require(file_state(s.path()) == before, "Main file and WAL unchanged");
            require(head(s.writer) == head_n, "The writer stays open at head 1");
        });
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
    void x08_populated_heads_refuse() {
        row([this] {
            const MigrationAdmission refused{StorageError::invalid_options,
                                             MigrationReason::feature_not_implemented};
            Store v22, v23, v24;
            empty_v22_.copy_to(v22.file);
            empty_v23_.copy_to(v23.file);
            empty_v23_.copy_to(v24.file);
            rates_015::build_v24(v24.file);
            for (auto *s : {&v22, &v23, &v24}) {
                s->open();
                const auto at = head(s->writer);
                require(at == (s == &v22   ? 22
                               : s == &v23 ? 23
                                           : 24),
                        QString("The store is recognized at head %1").arg(at));
                refuse(s->path(), refused,
                       [&](auto done) { return sd::enqueue_fresh_store(s->writer, {}, done); });
            }
        });
    }

    void x09_v21_store_refuses_in_transaction() {
        row([] {
            Store s;
            {
                auto manifest = s3::compiled_successor();
                manifest.steps.removeLast();
                manifest.supported_starting_versions.removeLast();
                SqliteWriter writer;
                require(writer.open(s.path(), s3::setup_profile) == StorageError::none,
                        "Open a new store");
                s3::expect_current(
                    s3::migrate(writer, s3::request(MigrationMode::advance, manifest)), 21, 21);
                s3::shutdown_writer(writer);
            }
            s.open();
            require(head(s.writer) == 0, "A 21-row store is recognized at head 0");
            const auto before = contents(s.path());
            const auto log = std::make_shared<QList<MigrationProgress>>();
            s3::expect_migration_rollback(fresh(s.writer, recording(log)),
                                          MigrationReason::feature_not_implemented);
            require(checkpoints(*log) == QList{MigrationCheckpoint::before_begin},
                    "Probe log {before_begin}");
            require(contents(s.path()) == before, "The file is unchanged");
            require_closed_unstopped(s.writer);
            s.open();
            require(head(s.writer) == 0, "The reopen gives head 0");
        });
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private:
#else
  private slots:
#endif
    void x10_foreign_file_refuses() {
        row([] {
            Store s;
            {
                Raw raw(s.path());
                raw.run("CREATE TABLE foreign_owner(id INTEGER PRIMARY KEY, label TEXT)");
                raw.run("INSERT INTO foreign_owner(id,label) VALUES (1,'kept')");
            }
            s.open();
            const auto before = contents(s.path());
            const auto log = std::make_shared<QList<MigrationProgress>>();
            refuse(
                s.path(), {StorageError::invalid_options, MigrationReason::foreign_store},
                [&](auto done) { return sd::enqueue_fresh_store(s.writer, recording(log), done); });
            require(log->isEmpty() && contents(s.path()) == before,
                    "No probe ran and the file is unchanged");
        });
    }

    void x11_table_created_after_open_refuses() {
        row([] {
            Store s;
            s.file.create_blank();
            s.open();
            Raw(s.path()).run("CREATE TABLE foreign_late(id INTEGER PRIMARY KEY)");
            const auto log = std::make_shared<QList<MigrationProgress>>();
            s3::expect_migration_rollback(fresh(s.writer, recording(log)),
                                          MigrationReason::foreign_store);
            require(checkpoints(*log) == QList{MigrationCheckpoint::before_begin},
                    "Probe log {before_begin}");
            require_closed_unstopped(s.writer);
            require(stored_schema(s.path()) ==
                        std::vector{SchemaRow{QString("table"), QString("foreign_late"),
                                              QString("foreign_late"),
                                              QString("CREATE TABLE foreign_late(id INTEGER "
                                                      "PRIMARY KEY)")}},
                    "Only the foreign table exists: no bootstrap");
        });
    }

    void x12_admission_refusals_data() {
        QTest::addColumn<int>("refusal");
        QTest::newRow("wrong_thread") << 0;
        QTest::newRow("busy") << 1;
        QTest::newRow("shutting_down") << 2;
        QTest::newRow("not_open") << 3;
        QTest::newRow("invalid_work") << 4;
        QTest::newRow("catalog_mismatch") << 5;
    }
    void x12_admission_refusals() {
        QFETCH(int, refusal);
        row([this, refusal] {
            Store s;
            s.file.create_blank();
            s.open();
            const auto admit = [&](auto done) {
                return sd::enqueue_fresh_store(s.writer, {}, done);
            };
            switch (refusal) {
            case 0:
                refuse(s.path(), {StorageError::wrong_thread, MigrationReason::none},
                       [&](auto done) {
                           MigrationAdmission seen;
                           std::thread([&] { seen = admit(done); }).join();
                           return seen;
                       });
                break;
            case 1: {
                // Queued WriteBatch.
                const auto delivered = std::make_shared<bool>(false);
                require(s.writer.enqueue(probe_batch, [delivered](auto) { *delivered = true; }) ==
                            StorageError::none,
                        "A WriteBatch is queued");
                refuse(s.path(), busy, admit);
                require(QTest::qWaitFor([delivered] { return *delivered; }, 10000),
                        "The queued batch still runs");
                // Active work.
                std::optional<MigrationAdmission> inside;
                const auto calls = std::make_shared<int>(0);
                in_session(s.writer,
                           [&](const auto &) { inside = admit([calls](auto) { ++*calls; }); });
                QCoreApplication::processEvents();
                require(inside && *calls == 0, "Admission ran inside active work; no completion");
                expect_admission(*inside, busy);
                // Review active.
                require(sd::ContributionReviewWriterAccess::acquire(s.writer), "Review is active");
                refuse(s.path(), busy, admit);
                sd::ContributionReviewWriterAccess::release(s.writer);
                // Live v23 reservation.
                {
                    const auto lease = sd::V23RebuildAccess::acquire(s.writer);
                    require(s.writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                                StorageError::busy,
                            "The v23 reservation is live");
                    refuse(s.path(), busy, admit);
                }
                // Live successor fence: a second request in the admitting owner turn.
                const auto first = std::make_shared<std::optional<MigrationResult>>();
                expect_admission(admit([first](MigrationResult r) { *first = std::move(r); }), {});
                require(s.writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                            StorageError::busy,
                        "Ordinary work is busy under the live fresh fence");
                const auto calls_second = std::make_shared<int>(0);
                expect_admission(admit([calls_second](auto) { ++*calls_second; }), busy);
                require(QTest::qWaitFor([first] { return first->has_value(); }, 10000),
                        "The first fresh store delivers");
                require(*calls_second == 0, "The fenced request calls no completion");
                s3::expect_current(**first, head_n, head_n);
                break;
            }
            case 2: {
                const auto stopped = std::make_shared<bool>(false);
                require(s.writer.shutdown([stopped] { *stopped = true; }) == StorageError::none,
                        "Shutdown is requested");
                // refuse() inlined (1304.2): the bytes are compared as soon as the admission
                // returns, because processEvents() lets the shutdown close the writer, and the
                // close's own checkpoint changes the main file and WAL.
                const auto before = file_state(s.path());
                const auto calls = std::make_shared<int>(0);
                expect_admission(admit([calls](MigrationResult) { ++*calls; }),
                                 {StorageError::shutting_down, MigrationReason::none});
                require(file_state(s.path()) == before,
                        "An admission refusal leaves the main file and WAL unchanged");
                QCoreApplication::processEvents();
                require(*calls == 0, "An admission refusal calls no completion");
                require(QTest::qWaitFor([stopped] { return *stopped; }, 10000),
                        "The shutdown completes");
                break;
            }
            case 3: {
                SqliteWriter closed; // never opened: the open store is the file witness
                refuse(s.path(), {StorageError::not_open, MigrationReason::none},
                       [&](auto done) { return sd::enqueue_fresh_store(closed, {}, done); });
                break;
            }
            case 4: {
                const auto before = file_state(s.path());
                expect_admission(sd::enqueue_fresh_store(s.writer, {}, {}),
                                 {StorageError::invalid_work, MigrationReason::none});
                QCoreApplication::processEvents();
                require(file_state(s.path()) == before,
                        "A null completion refuses; main file and WAL unchanged");
                break;
            }
            default: {
                Store forged;
                forged.open();
                s3::expect_commit(fresh(forged.writer).work);
                Raw(forged.path())
                    .run("UPDATE subathon_migration_history SET content_sha256=zeroblob(32) WHERE "
                         "version=1");
                forged.open();
                refuse(forged.path(),
                       {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                       [&](auto done) { return sd::enqueue_fresh_store(forged.writer, {}, done); });
            }
            }
        });
    }

    void x13_cancelled_then_retried() {
        row([] {
            Store s;
            s.open();
            s3::expect_migration_rollback(fresh(s.writer,
                                                [](const MigrationProgress &p) {
                                                    return p.checkpoint ==
                                                           MigrationCheckpoint::before_commit;
                                                }),
                                          MigrationReason::cancelled);
            require(Raw(s.path()).run("SELECT count(*) FROM main.sqlite_schema") ==
                        SqlRows{{s3::integer(0)}},
                    "sqlite_schema is empty");
            // A clean retry gives X01.
            s3::expect_current(fresh(s.writer), head_n, head_n);
            require_closed_unstopped(s.writer);
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 39), sealed_history(),
                            "The retry writes the history once");
            require(stored_schema(s.path()) == sealed_projection(),
                    "The retry's schema equals the sealed projection");
        });
    }

    void x14_lost_commit_acknowledgement() {
        row([] {
            Store s;
            s.open();
            using subathon::server::testing::SqliteWriterWorkAccess;
            require(
                SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    s.writer, subathon::server::testing::WorkControlFault::lose_next_commit_ack) ==
                    StorageError::none,
                "Arm one lost commit acknowledgement");
            const auto result = fresh(s.writer);
            require(result.work.transaction == TransactionOutcome::outcome_unknown &&
                        result.reason == MigrationReason::uncertain_outcome,
                    "outcome_unknown / uncertain_outcome");
            require_stopped_closed(s.writer, s.path());
            // The uncertain outcome latches the path in this process; the restarted program
            // opens a complete copy of the stopped store (restart_store_copy.hpp).
            s.file.restart();
            SqliteWriter next;
            require(next.open(s.path(), s3::setup_profile) == StorageError::none &&
                        head(next) == head_n,
                    "A new writer opens the new head");
            s3::expect_current(fresh(next), head_n, 0); // verify-only
            s3::shutdown_writer(next);
        });
    }

    void x15_after_commit_throws() {
        row([] {
            Store s;
            s.open();
            const auto result =
                fresh_hooked(s.writer, {}, [] { throw std::runtime_error("after_commit"); });
            require(result.work.transaction == TransactionOutcome::committed &&
                        result.work.error == WorkError::work_exception &&
                        result.reason == MigrationReason::sql_failure && !result.report,
                    "committed / work_exception, reason sql_failure, no report");
            require_stopped_closed(s.writer, s.path());
            SqliteWriter next;
            require(next.open(s.path(), s3::setup_profile) == StorageError::none &&
                        head(next) == head_n,
                    "A new writer opens the new head");
            s3::expect_rows(history(next), sealed_history(), "The history persisted");
            s3::shutdown_writer(next);
        });
    }
};

// suite_tests.cpp's main runs this class after Storage035SuiteTests.
int run_fresh_store_tests(int argc, char **argv) {
    Storage035FreshStoreTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "fresh_store_tests.moc"
