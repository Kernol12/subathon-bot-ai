// SPDX-License-Identifier: GPL-3.0-or-later
// #1304 STORAGE fresh store (advisor 1304.1): rows X01-X15 of
// docs/contracts/sqlite-successor-catalog-v1.md §10 for the fresh-store entry of §8a, on the
// production list (N = 36). Expected values come from the contract, the examples table and the
// independent sealed literals (STORAGE-003's v1-v22 digests, the 609.9 v23 literals, RATES-015's
// v24, RULES-007's v25, ACCT-012's v26, ACCESS-001a's v27, API-882's v28, #963's v29 and #1875's
// v36 test literals), never from the implementation. X05 and X06 evaluate FS6's formulas over the
// shipped statements and projections after checking that every step hashes to its independent
// digest, and pin the 609.16 empty-store values at N = 36: statements 239, rows 435, value bytes
// 456,602, bound values 45 B, width 8,804 (<= 65,536).
#include "../access_001a/v27_entry.hpp"
#include "../acct_012/v26_entry.hpp"
#include "../api_882/v28_entry.hpp"
#include "../storage_035/v36_entry.hpp"
#include "contribution_review_writer_access.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QUuid>
#include <map>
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

constexpr qint32 head_n = 36;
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
    require(production().entries.size() == 13, "The production list ends at its last entry, v36");
    return projection_of(production().entries[12]);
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
// {1, 1, store identity}; each version adds its statements and one append; the final
// inspection is 6 statements and P_N + N + 3 rows.
struct FreshSchedule {
    qsizetype statements, width, rows, values, bindings;
};
FreshSchedule derived_schedule() {
    auto manifest = s3::compiled_successor(); // v1-v22, checked against STORAGE-003's digests
    manifest.steps.append(to_step(sd::sqlite_v23_step_data()));
    for (const auto &entry : production().entries)
        manifest.steps.append(to_step(entry));
    require(manifest.steps.size() == head_n, "The production list is v1-v36");
    const QByteArray digests[]{
        QByteArray(s3::v23_digest), literal(rates_015::digest), literal(v25::digest),
        literal(v26::digest),       literal(v27::digest),       literal(v28::digest),
        literal(v29::digest),       literal(v30::digest),       literal(v31::digest),
        literal(v32::digest),       literal(v33::digest),       literal(v34::digest),
        literal(v35::digest),       literal(v36::digest)};
    for (qsizetype i = 22; i < head_n; ++i)
        require(migration_content_sha256(manifest.steps[i]).toHex() == digests[i - 22],
                QString("Step %1 hashes to its independent digest").arg(i + 1));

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
        s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 37), v36::history36(),
                        "History rows 1-36 carry the sealed version, ID and digest");
        require(stored_schema(s.path()) == sealed_projection(),
                "The schema equals the sealed v36 projection");
    }

#ifdef SUBATHON_SNAPSHOT_CASES
    static void snapshotRows(std::initializer_list<const char *> names) {
        QTest::addColumn<QString>("kind");
        for (const auto *name : names)
            QTest::newRow(name) << QString::fromLatin1(name);
    }
#endif

  private slots:
    void initTestCase() {
        row([this] {
            build_empty_v22(empty_v22_);
            empty_v22_.copy_to(empty_v23_);
            rebuild_v23(empty_v23_);
        });
    }

#ifdef SUBATHON_SNAPSHOT_CASES
    void snapshotA() { row(snapshots::committed_cut); }
    void snapshotB() {
        row([] { snapshots::installed(nullptr); });
    }
    void snapshotB_upgraded() {
        row([this] { snapshots::installed(&empty_v23_); });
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
        row([this] {
            s3::DisposableFile file;
            empty_v23_.copy_to(file);
            Raw db(file.path());
            db.run("PRAGMA foreign_keys=ON");
            db.run("BEGIN IMMEDIATE");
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
            require(head(s.writer) == head_n, "Head 36, governing");
            in_session(s.writer, [](const auto &session) {
                require(!sd::CatalogWriterAccess::verified_v22(session) &&
                            !sd::CatalogWriterAccess::verified_v23(session),
                        "verified_v22 and verified_v23 are false");
            });
            expect_w1(stage_initial(s.writer), SqliteBundleInitialDisposition::inserted,
                      "W1 initial staging at the fresh head 36");
            expect_w1_rows(w1_rows(s.writer), initial_w1_rows(), "Fresh head 36 after W1");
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
            // and one before_statement per compiled statement of v1-v36 in version order.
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
                        order.back() == MigrationCheckpoint::before_commit && statements == 190 &&
                        version == head_n,
                    "Runner checkpoints: before_begin, 190 statements of v1-v36, before_commit");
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
            const auto derived = derived_schedule();
            require(derived.statements == 239 && derived.rows == 435 && derived.values == 456'602 &&
                        derived.bindings == 45 && derived.width == 8'804 && derived.width <= 65'536,
                    "FS6 at N = 36 equals the 609.16 empty-store values");
            Store s;
            s.open();
            std::optional<sd::SuccessorMeterReading> reading;
            s3::expect_current(fresh_hooked(s.writer, [&reading](auto r) { reading = r; }), head_n,
                               head_n);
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
                    "The production list carries the fresh seal {237, 8,804, 432, 453,951}");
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
            require(head(s.writer) == head_n, "The writer stays open at head 36");
        });
    }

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
            s3::expect_migration_rollback(fresh(s.writer, recording(log)),
                                          MigrationReason::foreign_store);
            require(checkpoints(*log) == QList{MigrationCheckpoint::before_begin},
                    "Probe log {before_begin}");
            require(contents(s.path()) == before, "The file is unchanged");
            require_closed_unstopped(s.writer);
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
                empty_v23_.copy_to(forged.file);
                Raw(forged.path())
                    .run("INSERT INTO main.subathon_migration_history(version,migration_id,"
                         "content_sha256) VALUES (24,?,?)",
                         {rates_015::qtext(rates_015::id), QByteArray(32, '\0')});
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
            s3::expect_rows(s3::read_stopped(s.file, s3::select_history, 37), v36::history36(),
                            "The retry writes history rows 1-36 once");
            require(stored_schema(s.path()) == sealed_projection(),
                    "The retry's schema equals the sealed v36 projection");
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
                    "A new writer opens head 36");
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
                    "A new writer opens head 36");
            s3::expect_rows(history(next), v36::history36(), "History rows 1-36 persisted");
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
