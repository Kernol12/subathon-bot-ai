// SPDX-License-Identifier: GPL-3.0-or-later
// A restored copy (#1875, docs/contracts/storage-007-restore-v1.md). Each copy comes from a real
// backup, opened with a synthetic recovery key and checked. R01 to R11 model only the folder steps
// of #326, and R12 to R21 run its operation (program/restore_operation.hpp). U01 to U11 (#328,
// docs/contracts/storage-008-upgrade-v1.md) start other versions and advance an unfinished copy.
// Every refusal of a restored copy runs twice through the production entry and twice through the
// built program. U01, U02, U03, U05 and each part of U11 run once through each, on separate
// copies. Only damage is written by hand into subathon_restores.
#include "../storage_035/format2/domain_checks.hpp"
#include "../storage_035/v37_sql.hpp"
#include "../storage_035/v38_sql.hpp"
#include "../support/credential_key_fixture.hpp"
#include "credential_repository_internal.hpp"
#include "fixture.hpp"
#include "old_stores.hpp"
#include "program/backup_inside.hpp"
#include "program/backup_read.hpp"
#include "program/restore_operation.hpp"
#include "program/unfinished_copy.hpp"
#include "program/writer_profile.hpp"
#include "sqlite_milestone_edit_detail.hpp"
#include "start_seed.hpp"

#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <cerrno>
#include <sodium.h>
#include <subathon/server/sqlite_receipts.hpp>

using namespace api_009a;
namespace keys = credential_test_support;
namespace adjustments = timer_adjustments_v37;
namespace scenes = scene_publications_v38;
namespace domain = storage_035_domain;
using subathon::server::testing::SqliteWriterWorkAccess;
using subathon::server::testing::WorkControlFault;

// From backup_make_tests.cpp.
std::array<QByteArray, 4> real_backup(bool started, const std::function<void(Rig &)> &before = {});
// From backup_check_tests.cpp.
QByteArray changed_backup(int row, const std::function<void(Rig &)> &before);
void restored_in_place(const QString &db); // Below.

// The only caller of the private step.
namespace subathon::server::program::testing {
class UnfinishedCopyFixture {
  public:
    using End = UnfinishedCopy::End;
    using Setup = UnfinishedCopy::Setup;
    using Outcome = UnfinishedCopy::Outcome;
    static Outcome run(const QString &db, int from, const Setup &setup) {
        return UnfinishedCopy::run(db, from, setup);
    }
};
} // namespace subathon::server::program::testing

namespace {
constexpr qint64 now = 1'798'761'600'000;
const auto every = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System;

QByteArray content(const QString &path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "A file of the row opens");
    return file.readAll();
}
void folder(const QString &path) { require(QDir().mkdir(path), "A folder of the row"); }

// One committed read on a writer of its own.
template <class Body> void read(const QString &db, Body body) {
    SqliteWriter writer;
    require(writer.open(db, production_profile.writer) == StorageError::none, "The copy opens");
    sql::run(writer, [&](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        body(session);
        session.commit();
        return 1;
    });
}
RestoreFacts facts_of(const QString &db) {
    std::optional<RestoreFacts> facts;
    read(db, [&](const auto &session) { facts = restore_facts(session, "I"); });
    require(facts.has_value(), "PREREQUISITE: the restore transaction can read this copy");
    return *facts;
}
QByteArray ref_of(char id) { return QByteArray(32, id); }
// The recovery file of the synthetic pair 1 or 2.
QByteArray recovery(unsigned char pair) {
    std::array<unsigned char, 32> seed, open, secret;
    seed.fill(pair);
    require(crypto_box_seed_keypair(open.data(), secret.data(), seed.data()) == 0, "The pair");
    return "SBKR\1" + keys::blob(open) + keys::blob(secret);
}
RestoreMark mark_of(char id) {
    return {ref_of(id), "epoch-" + std::string(1, id), "revision-" + std::string(1, id), now};
}
bool marked(const QString &db, const RestoreFacts &expected, const RestoreMark &mark,
            bool lose_answer = false) {
    SqliteWriter writer;
    require(writer.open(db, production_profile.writer) == StorageError::none, "The copy opens");
    if (lose_answer)
        require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    writer, WorkControlFault::lose_next_commit_ack) == StorageError::none,
                "The answer of the next commit gets lost");
    return mark_restored(writer, expected, mark);
}

struct Started {
    Startup result;
    int activated = 0;
};
QStringList arguments(const Rig &r, const QString &db) {
    return {"--configuration", r.file, "--database",          db,
            "--installation",  "I",    "--runtime-directory", r.dir.path()};
}
// The production entry. The program does nothing before it calls the activation.
Started serve(Rig &r, const QString &db) {
    Started seen;
    bool ended = false;
    r.program = std::make_unique<Program>(r, r, r);
    start_production(
        *r.program, arguments(r, db), production_writer_profile(),
        [&](const auto &, auto, auto proceed) {
            ++seen.activated;
            proceed(true);
        },
        [&](Startup result) {
            seen.result = std::move(result);
            ended = true;
        });
    require(QTest::qWaitFor([&] { return ended; }, 10000), "The start ends");
    r.stop();
    return seen;
}

// The schema and every row of every table of a stopped store.
QMap<QString, SqlRows> everything(const QString &db) {
    sql::Observer store(db);
    const auto schema = store.rows("SELECT * FROM sqlite_schema");
    QMap<QString, SqlRows> all{{"sqlite_schema", schema}};
    for (const auto &table : schema)
        if (const auto name = table[1].toString(); table[0] == "table")
            all[name] = store.rows("SELECT * FROM " + name);
    return all;
}

// A store in a new unfinished folder. `ordinary` comes from a normal start and has never been in a
// backup. The two others are the image of a backup before and after the first Start.
struct Copy {
    enum Source { fresh, started, ordinary };
    Rig r;
    char id = 'a';
    QString at = named("restore-unfinished-");
    explicit Copy(Source source = fresh) {
        folder(at);
        if (source == ordinary) {
            require(serve(r, r.db).activated == 1 && QFile::rename(r.db, db()), "Ordinary store");
            r.reads = 0;
            r.delay = -1;
            return;
        }
        static const std::array made{real_backup(false), real_backup(true)};
        Rig::write(db(), checked(made[source]));
    }
    explicit Copy(const std::array<QByteArray, 4> &made) {
        folder(at);
        Rig::write(db(), checked(made));
    }
    [[nodiscard]] QString named(const char *start) const {
        return r.dir.filePath(start + QString::fromLatin1(ref_of(id).toHex()));
    }
    [[nodiscard]] QString db() const { return at + "/store"; }
    // The recovery key opens the archive, and the database inside passes every check.
    QByteArray checked(const std::array<QByteArray, 4> &made) const {
        const auto archive = QFile::encodeName(r.dir.filePath("archive"));
        const auto key = QFile::encodeName(r.dir.filePath("recovery"));
        keys::KeyFixture::write(archive, made[0]);
        keys::KeyFixture::write(key, recovery(1));
        std::array<QByteArray, 3> parts;
        const auto status =
            read_backup(archive.constData(), key.constData(), [&](auto name, auto part) {
                parts[std::size_t(name)] += keys::blob(part);
                return true;
            }).status;
        require(status == BackupReadStatus::opened, "The archive is complete");
        const auto image = r.dir.filePath("image");
        Rig::write(image, parts[2]);
        const auto inside =
            check_inside({image, parts[2].size(), parts[0], credential_detail::byte_view(parts[1]),
                          [] { return true; }});
        require(inside.reason == Why::none && !inside.waits_for_review, "The image is sound");
        return parts[2];
    }
    void mark() const {
        require(marked(db(), facts_of(db()), mark_of(id)),
                "PREREQUISITE: the restore is committed");
    }
    void move(const QString &to) {
        require(QDir().rename(at, to), "The folder gets its other name");
        at = to;
    }
    void publish() { move(named("restored-")); }
    [[nodiscard]] SqlRows rows(const QString &query) const {
        return sql::Observer(db()).rows(query);
    }
    // Every row of every table except those that a restore changes.
    [[nodiscard]] QMap<QString, SqlRows> others() const {
        QMap<QString, SqlRows> all;
        for (const auto &table : rows("SELECT name FROM sqlite_schema WHERE type='table'"))
            if (const auto name = table[0].toString();
                !QStringList{"subathon_account_installation", "subathon_restore_markers",
                             "subathon_restores"}
                     .contains(name))
                all[name] = rows("SELECT * FROM " + name);
        return all;
    }
    [[nodiscard]] QMap<QString, SqlRows> everything() const { return ::everything(db()); }
};

struct Ended {
    int code;
    QByteArray out, err;
};
Ended command(const Rig &r, const QString &db) {
    QProcess process;
    process.start(SUBATHON_SERVER_PROGRAM, arguments(r, db), QIODevice::ReadOnly);
    require(process.waitForFinished(20000) && process.exitStatus() == QProcess::NormalExit,
            "The program ends");
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}
// Without the side files of SQLite and, once the store is locked, without the lock file.
QMap<QString, QByteArray> entries(const Rig &r, bool locked) {
    QMap<QString, QByteArray> all;
    QDirIterator found(r.dir.path(), every, QDirIterator::Subdirectories);
    while (found.hasNext()) {
        const auto path = found.next();
        if (path.endsWith("-wal") || path.endsWith("-shm") || (locked && path.endsWith(".lock")))
            continue;
        all[path] = found.fileInfo().isFile() ? content(path) : "other";
    }
    return all;
}
// R11: no activation, so no listener, provider, delivery or backup. No wake and no random value.
void refused(Rig &r, const QString &db, const QByteArray &line, bool before_the_lock = false) {
    const auto old = entries(r, !before_the_lock);
    for (int time = 0; time < 2; ++time) {
        const auto seen = serve(r, db);
        require(seen.result.status == Status::store_refused && seen.activated == 0,
                "The start is refused before the activation");
        require(seen.result.operator_reason == line.toStdString(),
                "The start gives its reason, not: " +
                    QString::fromStdString(seen.result.operator_reason));
        require(!r.wake && r.reads == 0 && r.delay == -1, "No wake and no random value");
        const auto [code, out, err] = command(r, db);
        require(code == 1 && out.isEmpty() &&
                    ('\n' + err).endsWith('\n' + line + "\nstore.refused\n") &&
                    !err.contains(QFile::encodeName(r.dir.path())),
                "The program names the reason and no path, not: " + QString::fromLatin1(err));
    }
    require(entries(r, !before_the_lock) == old, "A refused start changes nothing");
}
void served(Rig &r, const QString &db) {
    const auto seen = serve(r, db);
    require(seen.result.status == Status::ready && seen.activated == 1, "The service starts");
    require(command(r, db).err.endsWith("\nhost.unavailable\n"), "This build only lacks the Host");
}

const QString newest = "SELECT ordinal,hex(restore_ref),restored_utc_ms,highest_receipt,"
                       "highest_group,decision_ref,actor_ref,decided_utc_ms FROM subathon_restores "
                       "ORDER BY ordinal";
const QString identity = "SELECT CAST(session_epoch_ref AS TEXT),CAST(revision_ref AS TEXT) FROM "
                         "subathon_account_installation";
const QString decide = "UPDATE subathon_restores SET decision_ref=X'44',actor_ref=X'41',"
                       "decided_utc_ms=1798761600001";
const QString clear = "INSERT INTO subathon_rule_chain_clearances SELECT marker_ref,X'44' FROM "
                      "subathon_restore_markers";

// #1959: one save of the backup settings on a stopped store.
void set_backups(const Rig &r, int revision, const QByteArray &document) {
    api009a_seed::commit(r.db, [&](const SqliteWorkSession &session) {
        (void)session.execute({"INSERT INTO subathon_setup_sections "
                               "VALUES(X'49','backups',?,CAST(? AS TEXT),X'41',500)",
                               {revision, document}});
    });
}
const QString settings = "SELECT CAST(installation_ref AS TEXT),section,revision,document,"
                         "CAST(account_ref AS TEXT),saved_utc_ms FROM subathon_setup_sections";
const QByteArray pair = R"({"interval_hours":"6","keep":"2"})";

// #328. The main file and the WAL of a stopped store. An absent one stays absent.
using Files = std::array<std::optional<QByteArray>, 2>;
// From version 38 to 37, and further to 36 and 35.
const QStringList to_37{"DROP TABLE subathon_scene_publications",
                        "DELETE FROM subathon_migration_history WHERE version=38"};
#ifdef SUBATHON_OLD_STORE_CASES
const QStringList to_36 =
    to_37 + QStringList{"DROP TABLE subathon_timer_adjustments",
                        "DELETE FROM subathon_migration_history WHERE version=37"};
const QStringList to_35 =
    to_36 + QStringList{"DROP TABLE subathon_restores",
                        "DELETE FROM subathon_migration_history WHERE version=36"};
#endif /* SUBATHON_OLD_STORE_CASES */
// From version 3 of the domain list to 2, and further to 1.
const QStringList to_2{"DROP TABLE fixture_domain_c", "DROP TABLE fixture_domain_b",
                       "DELETE FROM subathon_migration_history WHERE version=3"};
const QStringList to_1 =
    to_2 + QStringList{"DROP TABLE fixture_domain_a",
                       "DELETE FROM subathon_migration_history WHERE version=2"};
const QString version = "SELECT max(version) FROM subathon_migration_history";
const QByteArray older = "This database needs its matching older server.";
const QByteArray newer = "This database needs a newer server.";

Files files_of(const QString &db) {
    Files files;
    if (QFileInfo::exists(db))
        files[0] = content(db);
    if (QFileInfo::exists(db + "-wal"))
        files[1] = content(db + "-wal");
    return files;
}
void lay(const Files &files, const QString &db) {
    Rig::write(db, files[0].value());
    if (files[1])
        Rig::write(db + "-wal", *files[1]);
}
// What a reader finds in a copy of its own.
SqlRows read_copy(const Files &files, const QString &query) {
    const QTemporaryDir own;
    lay(files, own.filePath("store"));
    return sql::Observer(own.filePath("store")).rows(query);
}
// A started store with `changes`, which no server has opened.
Files started_with(const QStringList &changes) {
    const Copy c(Copy::started);
    sql::corrupt(c.db(), changes);
    return files_of(c.db());
}
// The store at `db` with `changes` only in the frames of its WAL.
Files in_wal(const QString &db, const QStringList &changes) {
    sql::Observer donor(db); // It stays open, because closing it would empty the WAL.
    const QStringList first{"PRAGMA journal_mode=WAL", "PRAGMA wal_autocheckpoint=0",
                            "PRAGMA wal_checkpoint(TRUNCATE)", "BEGIN IMMEDIATE"};
    for (const auto &sql : first + changes + QStringList{"COMMIT"})
        (void)donor.rows(sql);
    const auto files = files_of(db);
    require(files[1] && files[1]->size() > 32, "PREREQUISITE: the WAL has frames");
    return files;
}
// The same files twice in the folder `name`, for the production entry and for the built program.
// Without a WAL, `mode` is the journal mode in the header: 1 if no server has opened the store, 2
// as a server leaves it.
void other_version(const Files &files, const QString &name, int found, Why reason,
                   const QByteArray &line, char mode = 1) {
    require(read_copy(files, version) == SqlRows{{found}}, "PREREQUISITE: the version of the row");
    require(files[1] || files[0]->sliced(18, 2) == QByteArray(2, mode),
            "PREREQUISITE: the journal mode of the row");
    QStringList missing;
    for (const bool built : {false, true}) {
        const auto check = [&](bool passed, const char *what) {
            if (!passed)
                missing << QString(built ? "program: " : "entry: ") + what;
        };
        Rig r;
        folder(r.dir.filePath(name));
        const auto db = r.dir.filePath(name + "/store");
        lay(files, db);
        if (built) {
            const auto [code, out, err] = command(r, db);
            check(code == 1 && out.isEmpty(), "exit 1 without output");
            check(('\n' + err).endsWith('\n' + line + "\nstore.refused\n"), "its line");
        } else {
            const auto seen = serve(r, db);
            const auto &result = seen.result;
            check(result.status == Status::store_refused && !result.report && seen.activated == 0 &&
                      !r.wake && r.reads == 0 && r.delay == -1,
                  "a refusal without a report, an activation, a wake or a random value");
            check(result.operator_reason == line.toStdString() && result.message_id.empty(),
                  "its line");
            check(result.reason == reason, "its reason");
            check(result.transaction == Tx::rolled_back, "a real rollback");
        }
        const auto left = files_of(db);
        check(left == files, "the exact database and WAL");
        // On another copy, as the matching server would find it.
        check(left[0] && read_copy(left, version) == SqlRows{{found}}, "its version afterwards");
    }
    require(missing.isEmpty(), "Missing: " + missing.join("; "));
}

QMap<QString, QByteArray> tree(const QString &path); // Below.
// U06, U07 and U09: a started store of version `from`, and beside it its private unfinished copy.
using Step = subathon::server::program::testing::UnfinishedCopyFixture;
struct Advance {
    int from;
    Copy donor{Copy::started};
    QString into = donor.r.dir.filePath("into"), name = QFileInfo(donor.at).fileName(),
            db = into + '/' + name + "/store";
    Step::Setup setup;
    int opens = 0;
    bool lose_answer = false;
    StorageError armed = StorageError::not_open;

    explicit Advance(int start) : from(start) {
#ifndef SUBATHON_OLD_STORE_CASES
        sql::corrupt(donor.db(), from == 1 ? to_1 : to_2);
#else /* SUBATHON_OLD_STORE_CASES */
        sql::corrupt(donor.db(), from == 35 ? to_35 : from == 36 ? to_36 : to_37);
#endif /* SUBATHON_OLD_STORE_CASES */
        donor.move(donor.r.dir.filePath("plain"));
        folder(into);
        require(
            QDir().mkdir(into + '/' + name, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner),
            "The unfinished folder");
        keys::KeyFixture::write(QFile::encodeName(db), content(donor.db()));
        require(donor.rows("SELECT main_ms,grace_ms,(SELECT count(*) FROM "
                           "subathon_provider_credentials) FROM subathon_clock_checkpoint") ==
                        SqlRows{{3600000, 120000, 2}} &&
#ifndef SUBATHON_OLD_STORE_CASES
                    donor.rows("SELECT * FROM subathon_migration_history") ==
                        domain::history(from) &&
                    donor.rows(domain::schema) == domain::whole_schema(from),
#else /* SUBATHON_OLD_STORE_CASES */
                    donor.rows(version) == SqlRows{{from}},
#endif /* SUBATHON_OLD_STORE_CASES */
                "PREREQUISITE: a started store of the older version with two credentials");
        setup.opened = [this](SqliteWriter &writer) {
            if (++opens == 1 && lose_answer)
                armed = SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    writer, WorkControlFault::lose_next_commit_ack);
        };
    }
    Step::Outcome run() {
        const auto before = tree(donor.at);
        require(tree(into).value(name) == "40700 " &&
                    tree(into).value(name + "/store").startsWith("100600 "),
                "PREREQUISITE: a private copy");
        const auto out = Step::run(db, from, setup);
        require(tree(donor.at) == before && QDir(into).entryList(every) == QStringList{name},
                "The donor stays, and only the unfinished name exists");
        return out;
    }
};
#ifdef SUBATHON_OLD_STORE_CASES
// Version 36, restated from tests/qt/storage_035/v36_entry.hpp, which needs that suite's headers.
const SqlRow history_36{36, "restore-review-v1",
                        QByteArray::fromHex("4ad6add516325518ea47012a59927e4cdcfefda342d4ab7655cb8c"
                                            "e1fe29be7b")};
const QString table_36 = R"sql(CREATE TABLE subathon_restores(
 ordinal INTEGER PRIMARY KEY CHECK(typeof(ordinal)='integer' AND ordinal>0),
 restore_ref BLOB NOT NULL CHECK(typeof(restore_ref)='blob' AND length(restore_ref)=32),
 restored_utc_ms INTEGER NOT NULL CHECK(typeof(restored_utc_ms)='integer'),
 highest_receipt BLOB CHECK(highest_receipt IS NULL OR (typeof(highest_receipt)='blob' AND length(highest_receipt)=8 AND highest_receipt<>zeroblob(8))),
 highest_group INTEGER NOT NULL CHECK(typeof(highest_group)='integer' AND highest_group>=0),
 decision_ref BLOB CHECK(decision_ref IS NULL OR (typeof(decision_ref)='blob' AND length(decision_ref) BETWEEN 1 AND 4096)),
 actor_ref BLOB CHECK(actor_ref IS NULL OR (typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND 256)),
 decided_utc_ms INTEGER CHECK(decided_utc_ms IS NULL OR typeof(decided_utc_ms)='integer'),
 UNIQUE(restore_ref),
 CHECK((decision_ref IS NULL)=(actor_ref IS NULL) AND (decision_ref IS NULL)=(decided_utc_ms IS NULL)),
 FOREIGN KEY(restore_ref) REFERENCES subathon_restore_markers(marker_ref)))sql";
#endif /* SUBATHON_OLD_STORE_CASES */
QString text(std::string_view sql) { return QString::fromUtf8(sql.data(), qsizetype(sql.size())); }
#ifndef SUBATHON_OLD_STORE_CASES
const QString corrections = text(adjustments::table);
#else /* SUBATHON_OLD_STORE_CASES */
const QString corrections = text(adjustments::table), publications = text(scenes::table);
const SqlRow history_37{37, text(adjustments::id),
                        QByteArray::fromHex(QByteArray(adjustments::digest.data(), 64))};
const SqlRow history_38{38, text(scenes::id),
                        QByteArray::fromHex(QByteArray(scenes::digest.data(), 64))};
const QString added = "SELECT type,name,coalesce(sql,0),sql IS NULL FROM sqlite_schema WHERE "
                      "tbl_name='%1' ORDER BY type DESC,name";
#endif /* SUBATHON_OLD_STORE_CASES */
// Every column of one accepted correction (ED06) after its root and its timer, as quote() spells
// it.
const QString ed06 = "X'41',X'4F00FF',X'7231',X'7232',X'0000000000000001',500,X'00FF',-150,1,NULL,"
                     "100,73,7,0,0,1,0,73,57,0,0,2,X'00020005',-100,0,50,0,0";

#ifndef SUBATHON_OLD_STORE_CASES
// The exact release at version `at`: a started store of the newest version with `changes`.
void identity_at(int at, const QStringList &changes) {
    Rig r;
    (void)r.started();
    sql::corrupt(r.db, changes);
    require(r.inspect(domain::schema) == domain::whole_schema(at), "PREREQUISITE: the schema");
    const auto before = everything(r.db);
    domain::require_release(r.db, at, at == head);
    require(everything(r.db) == before, "The schema and all rows stay");
}
#endif

class RestoreTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> outer_;
    std::optional<QByteArray> tmpdir_;
    static void versions() {
        QTest::addColumn<int>("from");
#ifndef SUBATHON_OLD_STORE_CASES
        QTest::newRow("H1") << 1;
        QTest::newRow("H2") << 2;
#else /* SUBATHON_OLD_STORE_CASES */
        QTest::newRow("v35") << 35;
        QTest::newRow("v36") << 36;
        QTest::newRow("v37") << 37;
#endif /* SUBATHON_OLD_STORE_CASES */
    }

  private slots:
    // make-backup needs a store below safe folders, which /tmp is not.
    void initTestCase() {
        row([this] {
            if (qEnvironmentVariableIsSet("TMPDIR"))
                tmpdir_ = qgetenv("TMPDIR");
            const auto base =
                tmpdir_.value_or("").isEmpty() ? keys::protected_home() : QDir::tempPath();
            outer_ = std::make_unique<QTemporaryDir>(base + "/.restore-XXXXXX");
            require(outer_->isValid() && qputenv("TMPDIR", QFile::encodeName(outer_->path())),
                    "A private folder for all rows");
        });
    }
    void cleanupTestCase() {
        QVERIFY(tmpdir_ ? qputenv("TMPDIR", *tmpdir_) : qunsetenv("TMPDIR"));
        outer_.reset();
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // #738: the list of this program, and on it one stopped started store of each version, which
    // the real writer and the real rule host open without a change.
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    void domain_identity() {
        row([] {
            const auto &linked = sd::sqlite_successor_catalog();
            require(!linked.entries.empty(), "The program has a first version");
            const domain::Domain expected(linked.entries.front());
            const auto list = expected.list();
            domain::require_entries(list, 3);
            require(sd::check_successor_literals(list),
                    "The literal check takes release 1 and two reserved versions");
            domain::require_entries(linked, 3);
            require(std::holds_alternative<sd::CompiledSuccessorCatalog>(
                        sd::compile_successor_catalog(list)) &&
                        std::holds_alternative<sd::CompiledSuccessorCatalog>(
                            sd::compiled_successor_catalog()),
                    "Every seal is the computed one");
            for (const int at : {1, 2, 3})
                identity_at(at, at == 1 ? to_1 : at == 2 ? to_2 : QStringList{});
        });
    }
#elif !defined(SUBATHON_OLD_STORE_CASES)
    void release_identity() {
        row([] {
            domain::require_entries(sd::sqlite_successor_catalog(), 1);
            identity_at(1, {});
        });
    }
#endif

#if defined(SUBATHON_OLD_STORE_CASES) || defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
  private:
#endif
    void U01_older_store() {
        row([] {
            // Every version of format 1, the last one first, and the genuine 37 without its table.
            for (int at = 38; at > 0; --at)
                other_version(started_with(to_format_1(at)), "plain", at,
                              Why::feature_not_implemented, older);
            other_version(started_with(to_format_1_v37()), "plain", 37,
                          Why::feature_not_implemented, older);
        });
    }
    // Nothing is said about a history of format 1 that is not proved, whatever its number.
    void U01_unproved_older_store_data() {
        QTest::addColumn<QString>("change");
        const QString history = "UPDATE subathon_migration_history SET ";
        QTest::newRow("identity") << "UPDATE subathon_catalog SET store_identity='synthetic.other'";
        QTest::newRow("digest") << history + "content_sha256=zeroblob(32) WHERE version=20";
        QTest::newRow("name") << history + "migration_id='synthetic-v1' WHERE version=37";
        QTest::newRow("gap") << "DELETE FROM subathon_migration_history WHERE version=12";
    }
    void U01_unproved_older_store() {
        QFETCH(QString, change);
        row([&] {
            const auto files = started_with(to_format_1() + QStringList{change});
            Rig r;
            lay(files, r.db);
            const auto seen = serve(r, r.db);
            require(seen.result.status == Status::store_refused && seen.activated == 0 &&
                        seen.result.operator_reason.empty() && !r.wake && r.reads == 0,
                    "The general refusal names no version");
            const auto [code, out, err] = command(r, r.db);
            require(code == 1 && out.isEmpty() && err.endsWith("store.refused\n") &&
                        !err.contains(older) && !err.contains(newer),
                    "Neither does the program");
            const QString catalog = "SELECT * FROM subathon_catalog,subathon_migration_history";
            require(r.inspect(catalog) == read_copy(files, catalog), "The catalog stays");
        });
    }
    void U02_newer_store() {
        row([] {
            const auto files = started_with(
                {QString("INSERT INTO subathon_migration_history VALUES(%1,'future',X'%2')")
                     .arg(head + 1)
                     .arg(QString::fromLatin1(QByteArray(32, 7).toHex()))});
            other_version(files, "plain", head + 1, Why::unsupported_version, newer);
        });
    }
    void U03_older_store_in_the_wal() {
        row([] {
            Copy c(Copy::started);
            sql::corrupt(c.db(), to_format_1());
            const auto files = in_wal(c.db(), to_37);
            require(read_copy({files[0], {}}, version) == SqlRows{{38}},
                    "PREREQUISITE: the main file alone has version 38");
            other_version(files, "plain", 37, Why::feature_not_implemented, older);
        });
    }
    void U04_installation_in_the_wal() {
        row([] {
            Rig donor, r;
            donor.migrate();
            const auto files = in_wal(donor.db, {"INSERT INTO subathon_account_installation "
                                                 "VALUES(1,X'49',X'69',X'6a')"});
            const SqlRows saved{{"i", "j"}};
            require(read_copy({files[0], {}}, identity).isEmpty() &&
                        read_copy(files, identity) == saved,
                    "PREREQUISITE: only the WAL has the installation");
            lay(files, r.db);
            const auto seen = serve(r, r.db);
            const auto &report = seen.result.report;
            require(seen.result.status == Status::ready && seen.activated == 1, "It starts");
            require(report && report->state == CatalogState::current && report->version == head &&
                        report->target_version == head && report->applied == 0,
                    "The current version, and nothing is applied");
            require(r.inspect(identity) == saved, "The same installation");
        });
    }
    void U05_older_restored_copy() {
        row([] {
            other_version(started_with(to_format_1_v37()),
                          "restored-" + QString::fromLatin1(ref_of('a').toHex()), 37,
                          Why::feature_not_implemented, restore_wrong_folder);
        });
    }
#if defined(SUBATHON_OLD_STORE_CASES) || defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
  private slots:
#else
  private:
#endif
    void U06_no_supported_version_data() { versions(); }
    void U06_no_supported_version() {
        QFETCH(int, from);
        row([from] {
            Advance s(from);
            const auto out = s.run();
            require(out.end == Step::End::refused && !out.advance && !out.verification &&
                        s.opens == 0,
                    "Refused before the store is opened");
            const auto files = files_of(s.db);
            require(files == files_of(s.donor.db()) &&
                        read_copy(files, "SELECT count(*),min(version),max(version),(SELECT "
                                         "count(*) FROM sqlite_schema WHERE tbl_name="
#ifndef SUBATHON_OLD_STORE_CASES
                                         "'fixture_domain_a'),(SELECT count(*) FROM sqlite_schema "
                                         "WHERE tbl_name='fixture_domain_b'),(SELECT count(*) "
                                         "FROM sqlite_schema WHERE tbl_name="
                                         "'fixture_domain_c') FROM subathon_migration_history") ==
                            SqlRows{{from, 1, from, from == 1 ? 0 : 2, 0, 0}},
#else /* SUBATHON_OLD_STORE_CASES */
                                         "'subathon_restores'),(SELECT count(*) FROM sqlite_schema "
                                         "WHERE tbl_name='subathon_timer_adjustments'),(SELECT "
                                         "count(*) FROM sqlite_schema WHERE tbl_name="
                                         "'subathon_scene_publications') FROM "
                                         "subathon_migration_history") ==
                            SqlRows{{from, 1, from, from == 35 ? 0 : 2, from == 37 ? 6 : 0, 0}},
#endif /* SUBATHON_OLD_STORE_CASES */
                    "The versions up to the older one and no newer table");
        });
    }
    void U07_advanced_copy_data() { versions(); }
    void U07_advanced_copy() {
        QFETCH(int, from);
        row([from] {
            Advance s(from);
            s.setup.supported = from;
            const auto before = s.donor.everything();
            const auto out = s.run();
            require(out.end == Step::End::verified && s.opens == 2, "Verified by a second open");
            for (const auto &[run, applied] :
#ifndef SUBATHON_OLD_STORE_CASES
                 {std::pair{out.advance, 3 - from}, {out.verification, 0}})
#else /* SUBATHON_OLD_STORE_CASES */
                 {std::pair{out.advance, 38 - from}, {out.verification, 0}})
#endif /* SUBATHON_OLD_STORE_CASES */
                require(run && run->work.transaction == Tx::committed &&
                            run->work.error == WorkError::none && run->reason == Why::none &&
                            run->report && run->report->state == CatalogState::current &&
#ifndef SUBATHON_OLD_STORE_CASES
                            run->report->version == 3 && run->report->target_version == 3 &&
#else /* SUBATHON_OLD_STORE_CASES */
                            run->report->version == 38 && run->report->target_version == 38 &&
#endif /* SUBATHON_OLD_STORE_CASES */
                            run->report->applied == applied,
#ifndef SUBATHON_OLD_STORE_CASES
                        "An acknowledged commit of version 3");
#else /* SUBATHON_OLD_STORE_CASES */
                        "An acknowledged commit of version 38");
#endif /* SUBATHON_OLD_STORE_CASES */
            s.donor.at = QFileInfo(s.db).path(); // From here on the rows of the copy.
            require(QDir(s.donor.at).entryList(every) == QStringList{"store"}, "One file");
            auto after = s.donor.everything();
#ifdef SUBATHON_OLD_STORE_CASES
            require(after.contains(publications) && after.take(publications).isEmpty(),
                    "No publication");
#endif /* SUBATHON_OLD_STORE_CASES */
            auto &history = after["subathon_migration_history"];
#ifndef SUBATHON_OLD_STORE_CASES
            require(history == domain::history(3), "Each version has its one history row");
            history.resize(from);
            QStringList fresh;
            for (const auto table : {domain::a, domain::b, domain::c}) {
                const auto name = text(table);
                require(s.donor.rows(domain::schema_of.arg(name)) == domain::added(table),
                        name + " has exactly its indexes and triggers");
                if (from == 2 && table == domain::a)
                    continue;
                fresh << name;
                require(after.contains(name) && after.take(name).isEmpty(), name + " is empty");
#else /* SUBATHON_OLD_STORE_CASES */
            require(history.size() == 38 && history.takeLast() == history_38, "One history row");
            require(
                s.donor.rows(added.arg(publications)) ==
                    SqlRows{
                        {"trigger", publications + "_no_delete", text(scenes::statements[2]), 0},
                        {"trigger", publications + "_no_replace", text(scenes::statements[3]), 0},
                        {"trigger", publications + "_no_update", text(scenes::statements[1]), 0},
                        {"table", publications, text(scenes::statements[0]), 0},
                        {"index", "sqlite_autoindex_" + publications + "_1", 0, 1},
                        {"index", "sqlite_autoindex_" + publications + "_2", 0, 1},
                        {"index", "sqlite_autoindex_" + publications + "_3", 0, 1},
                        {"index", "sqlite_autoindex_" + publications + "_4", 0, 1}},
                "The table of publications, its four indexes and its three triggers");
            const auto sql = [](int i) { return text(adjustments::statements[i]); };
            require(s.donor.rows(added.arg(corrections)) ==
                        SqlRows{{"trigger", corrections + "_no_delete", sql(3), 0},
                                {"trigger", corrections + "_no_replace", sql(4), 0},
                                {"trigger", corrections + "_no_update", sql(2), 0},
                                {"table", corrections, sql(0), 0},
                                {"index", "sqlite_autoindex_" + corrections + "_1", 0, 1},
                                {"index", corrections + "_latest", sql(1), 0}},
                    "The table, its two indexes and its three triggers");
            require(s.donor.rows(added.arg("subathon_restores")) ==
                        SqlRows{{"table", "subathon_restores", table_36, 0},
                                {"index", "sqlite_autoindex_subathon_restores_1", 0, 1}},
                    "The table of restores and its index");
            QStringList fresh{publications};
            if (from < 37) {
                fresh << corrections;
                require(after.contains(corrections) && after.take(corrections).isEmpty(),
                        "No correction");
                require(history.takeLast() == history_37, "The history row of version 37");
            }
            if (from == 35) {
                fresh << "subathon_restores";
                require(after.contains("subathon_restores") &&
                            after.take("subathon_restores").isEmpty(),
                        "No restore");
                require(history.takeLast() == history_36, "The history row of version 36");
#endif /* SUBATHON_OLD_STORE_CASES */
            }
            after["sqlite_schema"].removeIf(
                [&](const auto &object) { return fresh.contains(object[2].toString()); });
            require(after == before, "Every earlier table, row and version stays");
        });
    }
    void U09_lost_answer_of_the_advance_data() { versions(); }
    void U09_lost_answer_of_the_advance() {
        QFETCH(int, from);
        row([from] {
            Advance s(from);
            s.setup.supported = from;
            s.lose_answer = true;
            const auto out = s.run(); // Nothing opens this path again.
            require(out.end == Step::End::unknown && out.advance &&
                        out.advance->work.transaction == Tx::outcome_unknown &&
                        out.advance->reason == Why::uncertain_outcome && !out.advance->report,
                    "Nobody knows whether the commit landed");
            require(s.armed == StorageError::none, "The answer of the commit gets lost");
            require(!out.verification && s.opens == 1, "No second open");
        });
    }
#if defined(SUBATHON_OLD_STORE_CASES) || defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
  private:
#else
  private slots:
#endif
    // As its old server leaves a store: in WAL mode and without side files.
    void U11_stopped_older_store() {
        row([] {
            Copy c(Copy::started);
            read(c.db(), [](const auto &) {});
            sql::corrupt(c.db(), to_format_1_v37());
            require(QDir(c.at).entryList(every) == QStringList{"store"},
                    "PREREQUISITE: the store has no side files");
            const auto files = files_of(c.db());
            other_version(files, "plain", 37, Why::feature_not_implemented, older, 2);

            // With any journal beside it the version is not read, and the ordinary start refuses.
            QStringList wrong;
            for (const bool built : {false, true}) {
                Rig r;
                folder(r.dir.filePath("plain"));
                const auto db = r.dir.filePath("plain/store");
                lay(files, db);
                Rig::write(db + "-journal", {});
                QByteArray said;
                bool refused = false;
                if (built) {
                    const auto [code, out, err] = command(r, db);
                    said = err;
                    refused =
                        code == 1 && out.isEmpty() && ('\n' + err).endsWith("\nstore.refused\n");
                } else {
                    const auto seen = serve(r, db);
                    said = QByteArray::fromStdString(seen.result.operator_reason);
                    refused = seen.result.status == Status::store_refused && seen.activated == 0;
                }
                const QString entry = built ? "program: " : "entry: ";
                if (!refused)
                    wrong << entry + "not refused";
                for (const auto &line : {older, newer})
                    if (said.contains(line))
                        wrong << entry + "says " + QString::fromLatin1(line);
            }
            require(wrong.isEmpty(),
                    "Part (a) passed. (b) with an empty journal: " + wrong.join("; "));
        });
    }

    void R01_ordinary_stores() {
        row([] {
            Rig r;
            for (const int applied : {head, 0}) {
                const auto seen = serve(r, r.db);
                require(seen.result.status == Status::ready && seen.activated == 1 &&
                            seen.result.report && seen.result.report->version == head &&
                            seen.result.report->applied == applied,
                        "The ordinary start");
            }
            const auto before = r.inspect(identity);
            require(r.inspect("SELECT * FROM subathon_restores").isEmpty(), "No restore");
            served(r, r.db);
            require(r.inspect(identity) == before, "The sign-ins stay");
        });
    }
    // A name that only looks like one of the two is an ordinary folder.
    void R01_similar_names() {
        row([] {
            const auto hex = QString::fromLatin1(ref_of('a').toHex());
            for (const auto &name : {"restored-" + hex.chopped(1), "restored-" + hex + '0',
                                     "restored-" + hex.chopped(1) + 'G', "Restored-" + hex}) {
                Rig r;
                folder(r.dir.filePath(name));
                served(r, r.dir.filePath(name + "/store"));
            }
        });
    }
    void R03_unfinished_folder_data() {
        QTest::addColumn<int>("kind");
        for (int kind = 0; const auto *name : {"absent", "no-folder", "ordinary", "other", "match"})
            QTest::newRow(name) << kind++;
    }
    void R03_unfinished_folder() {
        QFETCH(int, kind);
        row([kind] {
            Copy c(kind < 3 ? Copy::ordinary : Copy::fresh);
            if (kind == 3)
                require(marked(c.db(), facts_of(c.db()), mark_of('b')), "PREREQUISITE: another R");
            if (kind == 4)
                c.mark();
            if (kind < 2)
                require(QDir(c.at).removeRecursively(), "The folder of the row goes");
            if (kind == 0)
                folder(c.at);
            refused(c.r, c.db(), restore_unfinished, true);
        });
    }
    void R04_final_folder_data() {
        QTest::addColumn<int>("kind");
        for (int kind = 0;
             const auto *name :
             {"missing", "no-folder", "empty", "folder", "ordinary", "damaged", "older",
              "dead-link", "other", "match", "decided", "cleared", "moved", "alias", "moved-alias",
              "installation", "decided-cleared", "older-unopened"})
            QTest::newRow(name) << kind++;
    }
    void R04_final_folder() {
        QFETCH(int, kind);
        row([kind] {
            Copy c(kind < 6 || kind == 7 ? Copy::ordinary : Copy::fresh);
            auto db = c.db();
            if (kind == 8)
                require(marked(db, facts_of(db), mark_of('b')), "PREREQUISITE: another R");
            else if (kind > 8 && kind < 17)
                c.mark();
            if (kind == 6) // A server has used it before, like every store of an older version.
                read(db, [](const auto &) {});
            if (kind == 6 || kind == 17)
                sql::corrupt(db, to_format_1_v37());
            if (kind == 10 || kind == 16) // 16 as after a real decision (#1877).
                sql::corrupt(db, {decide});
            if (kind == 11 || kind == 16) // 11: undecided and cleared contradicts itself.
                sql::corrupt(db, {clear});
            if (kind == 15)
                sql::corrupt(db,
                             {"UPDATE subathon_account_installation SET installation_ref=X'4A'"});
            kind == 12 || kind == 14 ? c.move(c.r.dir.filePath("plain")) : c.publish();
            db = c.db();
            if (kind < 4 || kind == 7)
                require(QFile::remove(db), "The store of the row goes");
            if (kind == 1)
                require(QDir(c.at).removeRecursively(), "The folder of the row goes");
            if (kind == 2)
                Rig::write(db, {});
            if (kind == 3)
                folder(db);
            if (kind == 5)
                Rig::write(db, QByteArray(8192, 'x'));
            if (kind == 7)
                require(QFile::link(c.r.dir.filePath("nothing"), db), "A link to no file");
            if (kind == 13) { // The real folder counts, whatever the path says.
                require(QFile::link(c.at, c.r.dir.filePath("alias")), "Another name of the folder");
                db = c.r.dir.filePath("alias/store");
            }
            if (kind == 14) {
                folder(c.named("restored-"));
                db = c.named("restored-") + "/store";
                require(QFile::link(c.db(), db), "A link to the moved store");
            }
            if (kind == 17) { // The version check refuses it before any change (U05).
                require(content(db).sliced(18, 2) == QByteArray(2, 1), "No server has opened it");
                const auto before = c.everything();
                const auto seen = serve(c.r, db);
                require(seen.result.status == Status::store_refused && seen.activated == 0 &&
                            seen.result.operator_reason == restore_wrong_folder,
                        "The first start is refused");
                require(c.everything() == before, "The schema and all rows stay");
            }
            const bool waits = kind == 9 || kind == 10 || kind == 13 || kind == 16;
            refused(c.r, db, waits ? restore_waiting : restore_wrong_folder, kind < 4 || kind == 7);
        });
    }
    // The next step after the new epoch fails, because this R has been used before.
    void R05_stopped_before_the_commit() {
        row([] {
            Copy c(Copy::started);
            const auto facts = facts_of(c.db());
            sql::corrupt(c.db(), {"INSERT INTO subathon_restore_markers VALUES(X'" +
                                  QString::fromLatin1(ref_of('a').toHex()) + "')"});
            const auto before = c.rows(identity);
            require(!marked(c.db(), facts, mark_of('a')), "No handover");
            require(c.rows(identity) == before && c.rows(newest).isEmpty(), "Nothing survives");
            refused(c.r, c.db(), restore_unfinished, true);
        });
    }
    void R05_lost_answer() {
        row([] {
            Copy c(Copy::started);
            require(!marked(c.db(), facts_of(c.db()), mark_of('a'), true),
                    "Without an answer there is no handover");
            require(c.rows(newest).size() == 1, "The commit landed");
            refused(c.r, c.db(), restore_unfinished, true);
        });
    }
    void R05_rename() {
        row([] {
            Copy c(Copy::started);
            c.mark();
            refused(c.r, c.db(), restore_unfinished, true);
            c.publish();
            refused(c.r, c.db(), restore_waiting);
            const int parent = ::open(QFile::encodeName(c.r.dir.path()).constData(), O_RDONLY);
            require(parent >= 0 && ::fsync(parent) == 0 && ::close(parent) == 0, "Parent synced");
            refused(c.r, c.db(), restore_waiting);
            require(c.rows(identity) == SqlRows{{"epoch-a", "revision-a"}} &&
                        c.rows(newest).size() == 1,
                    "One new epoch for all starts");
        });
    }
    // R7 and R10: three sign-ins at the epoch "i" of fixture.hpp, an earlier one that is revoked,
    // an overlay link at generation 7 and an unused setup code.
    void R07_R10_sessions_and_links() {
        row([] {
            Copy c(Copy::started);
            QStringList seeds{
                "INSERT INTO subathon_accounts VALUES(X'49',X'41',1,X'65',X'72')",
                "INSERT INTO subathon_overlay_grants VALUES(X'49',1,7,zeroblob(32))",
                "INSERT INTO subathon_overlay_grant_audit VALUES(X'49',1,7,'local-console',"
                "'replace',5)",
                "INSERT INTO subathon_identity_enrollment_control VALUES(X'49',X'72',0,"
                "zeroblob(32),5,6)"};
            for (int n = 1; n <= 4; ++n)
                seeds << QString("INSERT INTO subathon_account_sessions VALUES(X'49',X'41',X'0%1',"
                                 "%2,X'65',X'72',1,X'%3',%4,%5,1,1,1000)")
                             .arg(n)
                             .arg(n == 4 ? "X'6F6C64'" : "X'69'")
                             .arg(QString::fromLatin1(QByteArray(32, char(n)).toHex()))
                             .arg(int(n == 4))
                             .arg(int(n == 2 || n == 3));
            sql::corrupt(c.db(), seeds);
            struct Clock final : CurrentSessionClock {
                SessionClockResolution sample_current() override { return SessionClockSample{10}; }
            };
            const auto resolved = [&](int n) {
                SqliteReader reader;
                require(reader.open(c.db()) == StorageError::none, "The sign-ins can be read");
                SqliteReaderAccountSessionSource source(reader, {});
                Clock clock;
                AccountSessionDigest digest;
                digest.fill(std::uint8_t(n));
                return resolve_current_account_session({"I", digest}, false, source, clock);
            };
            for (int n = 1; n <= 3; ++n)
                require(std::holds_alternative<ResolvedAccountSession>(resolved(n)), "Signed in");
            const auto facts = facts_of(c.db());
            const auto before = c.others();
            const auto unchanged = [&](const RestoreFacts &expected, const RestoreMark &mark) {
                require(!marked(c.db(), expected, mark) && c.rows(newest).isEmpty() &&
                            c.rows("SELECT * FROM subathon_restore_markers").isEmpty() &&
                            c.rows(identity) == SqlRows{{"i", "j"}} && c.others() == before,
                        "A refused restore changes nothing");
            };
            for (const auto *used : {"i", "old", ""}) {
                auto mark = mark_of('a');
                mark.epoch = used;
                unchanged(facts, mark);
            }
            for (const int wrong : {0, 1, 2}) {
                auto mark = mark_of('a');
                wrong == 0   ? void(mark.revision = "j")
                : wrong == 1 ? mark.utc_ms.reset()
                             : void(mark.restore_ref.chop(1));
                unchanged(facts, mark);
            }
            for (const int stale : {0, 1, 2, 3, 4}) {
                auto expected = facts;
                stale == 0   ? void(expected.installation.current.session_epoch_ref = "old")
                : stale == 1 ? void(expected.installation.revision_ref = "old")
                : stale == 2
                    ? void(expected.newest = RestoreRow{1, ref_of('b'), 1, {}, 0, false, true})
                : stale == 3 ? void(expected.highest_receipt = QByteArray(8, 1))
                             : void(expected.highest_group = 1);
                unchanged(expected, mark_of('a'));
            }
            c.mark();
            for (int n = 1; n <= 3; ++n) {
                const auto answer = resolved(n);
                const auto *failure = std::get_if<SessionFailure>(&answer);
                require(failure && *failure == SessionFailure::revoked, "Nobody is signed in");
            }
            require(c.others() == before, "The link, its generation and the setup code stay");
            c.publish();
            refused(c.r, c.db(), restore_waiting);
            require(c.others() == before, "Also after a start");
        });
    }
    void R08_highest_numbers_data() {
        QTest::addColumn<int>("support");
        QTest::addColumn<int>("edit");
        QTest::addColumn<qint64>("highest");
        QTest::newRow("edit") << 5 << 6 << qint64(6);
        QTest::newRow("support") << 9 << 6 << qint64(9);
    }
    void R08_highest_numbers() {
        QFETCH(int, support);
        QFETCH(int, edit);
        QFETCH(qint64, highest);
        row([=] {
            Copy c(Copy::started);
            // The receipts of the shipped owner, 1 to 3.
            const auto receive = [&](const std::string &name) {
                SqliteWriter writer;
                require(writer.open(c.db(), sql::limits()) == StorageError::none, "Copy opens");
                quint64 id = 0;
                sql::run(writer, [&](SqliteWorkContext context) -> QVariant {
                    SqliteReceiptRepository receipts(context);
                    auto unit = receipts.begin();
                    const core::ReceiptFacts facts{"support", 1, 45, {}, {}, {}, {}, {}};
                    const core::ReceiptArrival arrival{50, "connection", "cfg", "ctx"};
                    const auto receipt =
                        unit->create({{"P", "A"}, "delivery", name}, facts, arrival);
                    unit->append_attempt(receipt,
                                         {arrival, facts, core::ReceiptDisposition::created});
                    id = receipt.value;
                    unit->commit();
                    return 1;
                });
                return id;
            };
            read(c.db(), [](const auto &session) {
                SqliteRetainedContextStore retained(session);
                (void)retained.retain({{RetainedKind::configuration, "cfg"}, "configuration", {}});
                (void)retained.retain({{RetainedKind::arrival_context, "ctx"},
                                       "arrival",
                                       ConfigurationReference{"cfg"}});
            });
            for (const quint64 id : {1, 2, 3})
                require(receive("P" + std::to_string(id)) == id, "The receipts before the restore");
            // One group from support and one from an edit, each with the rows that it refers to.
            const QString one = "X'0000000000000001'", rest = "X'4D',X'44',1,1,X'43',NULL,NULL,0)";
            sql::corrupt(
                c.db(),
                {"INSERT INTO subathon_plan_headers VALUES(X'50',X'45',NULL,X'45'," + one +
                     ",NULL," + one + ')',
                 "INSERT INTO subathon_plan_revisions(plan_ref,revision,payment_evidence,monetary,"
                 "missing_rate,review,evidence_policy,policy_ref,application,reversal,settlement,"
                 "valuation_state) VALUES(X'50'," +
                     one + ",0,0,0,0,0,X'50',0,0,0,0)",
                 "CREATE TEMP TABLE state AS SELECT * FROM main.subathon_app_states LIMIT 1",
                 "UPDATE temp.state SET token=X'4E'",
                 "INSERT INTO subathon_app_states SELECT * FROM temp.state",
                 "INSERT INTO subathon_app_operations SELECT X'41',X'42',0,1," + one +
                     ",NULL,X'50'," + one +
                     ",token,token,X'4E',X'',X'46',X'',NULL FROM "
                     "subathon_app_head",
                 QString("INSERT INTO subathon_milestone_groups VALUES(X'01',X'41',X'42',%1,%2")
                     .arg(support)
                     .arg(rest),
                 "INSERT INTO subathon_milestone_definition_versions VALUES"
                 "(X'49',X'54',X'44',X'43',NULL),(X'49',X'54',X'45',X'43',X'44')",
                 "INSERT INTO subathon_milestone_edit_operations VALUES(X'49',X'54',X'45',X'44',"
                 "X'45',X'41',X'42',X'43',0,X'',X'')",
                 QString("INSERT INTO subathon_milestone_edit_occurrences VALUES(X'02',X'49',"
                         "X'54',X'45',1,%1,%2")
                     .arg(edit)
                     .arg(rest)});
            c.mark();
            const auto found = c.rows(newest);
            require(found.size() == 1 && found[0].size() == 8 &&
                        found[0].first(5) ==
                            SqlRow{1, QString::fromLatin1(ref_of('a').toHex().toUpper()), now,
                                   QByteArray::fromHex("0000000000000003"), highest} &&
                        found[0][5].isNull() && found[0][6].isNull() && found[0][7].isNull(),
                    "The highest receipt and the highest position");
            require(receive("P4") == 4, "The next receipt is above it");
            read(c.db(), [&](const auto &session) {
                require(milestone_edit_sql::queue_tail(session) + 1 == highest + 1,
                        "The next position is above it");
            });
        });
    }
    void R08_nothing_received() {
        row([] {
            Copy c;
            c.mark();
            const auto found = c.rows(newest);
            require(found.size() == 1 && found[0][3].isNull() && found[0][4] == 0, "NULL and 0");
        });
    }
    void R08_allocator_disagrees() {
        row([] {
            Copy c;
            const auto facts = facts_of(c.db());
            sql::corrupt(c.db(), {"UPDATE subathon_receipt_allocator SET last_allocated="
                                  "X'0000000000000007'"});
            require(!marked(c.db(), facts, mark_of('a')) && c.rows(newest).isEmpty(),
                    "No restore on damaged receipts");
        });
    }
    void R09_restored_again() {
        row([] {
            Copy c(Copy::started);
            c.mark();
            const auto first = facts_of(c.db());
            require(first.newest && first.newest->restore_ref == ref_of('a') &&
                        first.newest->open && !first.newest->decided,
                    "The first restore waits");
            require(!marked(c.db(), first, mark_of('a')), "The same R again is refused");
            c.id = 'b';
            c.move(c.named("restore-unfinished-"));
            c.mark();
            const auto rows = c.rows(newest);
            require(rows.size() == 2 && rows[0][0] == 1 && rows[1][0] == 2 &&
                        rows[1].sliced(3) == rows[0].sliced(3) &&
                        c.rows(identity) == SqlRows{{"epoch-b", "revision-b"}} &&
                        c.rows("SELECT * FROM subathon_restore_markers").size() == 2 &&
                        c.rows("SELECT * FROM subathon_rule_chain_clearances").isEmpty(),
                    "Both rows and both open markers with a second epoch");
            c.publish();
            refused(c.r, c.db(), restore_waiting);
            c.id = 'a';
            c.publish();
            refused(c.r, c.db(), restore_wrong_folder);
        });
    }
    // The caller has read the damage itself, so its facts agree with the store.
    void R09_cleared_without_a_decision() {
        row([] {
            Copy c(Copy::started);
            c.mark();
            sql::corrupt(c.db(), {clear});
            const auto facts = facts_of(c.db());
            require(facts.newest && !facts.newest->open && !facts.newest->decided,
                    "PREREQUISITE: the facts describe the damaged row");
            const auto before = c.everything();
            require(!marked(c.db(), facts, mark_of('b')), "No restore on a contradiction");
            require(c.everything() == before, "A refused restore changes nothing");
            sql::corrupt(c.db(), {decide});
            require(marked(c.db(), facts_of(c.db()), mark_of('b')), "Decided and cleared is sound");
            sql::corrupt(c.db(), {decide + " WHERE ordinal=2",
                                  "UPDATE subathon_restores SET decision_ref=NULL,actor_ref=NULL,"
                                  "decided_utc_ms=NULL WHERE ordinal=1"});
            require(marked(c.db(), facts_of(c.db()), mark_of('c')),
                    "Below a decided row with an open marker an older row may be in any state");
        });
    }
    // #1959: the backup settings stay in a backup and in the restored copy, before and after Start.
    void E12_backup_settings() {
        row([] { // A sound older row does not help.
            const auto made = real_backup(false, [](Rig &r) {
                set_backups(r, 1, pair);
                set_backups(r, 2, R"({"interval_hours":"0","keep":"2"})");
            });
            Rig r;
            const auto image = r.dir.filePath("image");
            Rig::write(image, made[3]);
            const auto inside =
                check_inside({image, made[3].size(), made[1], {}, [] { return true; }});
            require(inside.reason != Why::none, "The image is refused");
            Rig::write(r.db, made[3]);
            require(r.launch().status == Status::store_refused, "The start is refused");
        });
        for (const bool started : {false, true})
            row([started] {
                Copy c(real_backup(started, [](Rig &r) { set_backups(r, 1, pair); }));
                c.mark();
                require(c.rows(settings) == SqlRows{{"I", "backups", 1, QString(pair), "A", 500}},
                        "The same row after the restore");
                c.publish();
                refused(c.r, c.db(), restore_waiting);
            });
    }
    // #1588: a stored correction keeps every byte in a backup and in the restored copy.
    void B09_corrections() {
        row([] {
            QString columns;
            QStringList seen;
            const auto keeps = [&](const SqlRows &rows) {
                require(rows.size() == 1, "One correction");
                seen << rows[0][0].toString();
                require(seen.first().endsWith("X'6D61696E'," + ed06) && seen.last() == seen.first(),
                        "Every type and byte stays");
            };
            Copy c(real_backup(true, [&](Rig &r) {
                for (const auto &row :
                     r.inspect("SELECT name FROM pragma_table_info('" + corrections + "')"))
                    columns +=
                        (columns.isEmpty() ? "quote(" : "||','||quote(") + row[0].toString() + ')';
                require(!columns.isEmpty(), "The store has the table of corrections");
                sql::Observer store(r.db);
                (void)store.rows("PRAGMA foreign_keys=ON");
                (void)store.rows("INSERT INTO " + corrections +
                                 " SELECT revision,ordinal,installation_ref,timer_ref," + ed06 +
                                 " FROM subathon_clock_evidence WHERE kind=0 ORDER BY revision "
                                 "DESC LIMIT 1");
                columns = "SELECT " + columns + " FROM " + corrections;
                keeps(store.rows(columns));
            }));
            keeps(c.rows(columns));
            c.mark();
            keeps(c.rows(columns));
            require(c.rows(identity) == SqlRows{{"epoch-a", "revision-a"}} &&
                        c.rows(newest).size() == 1,
                    "A new epoch and one restore that waits");
            c.publish();
            refused(c.r, c.db(), restore_waiting);
            keeps(c.rows(columns));
        });
    }
    // #445: a stored publication keeps every byte in a backup and in the restored copy.
    void P7_publications() {
        row([] {
            const QString table = "subathon_scene_publications",
                          one = "1,X'49',X'53',X'50',X'41',1,X'44',NULL,NULL,X'55',X'58',"
                                "X'0000000000000001',-1,0,3,X'" +
                                QString(64, u'0') + "',X'616263'";
            QStringList names;
            const auto keeps = [&](const SqlRows &rows) {
                require(rows == SqlRows{{one}}, "One publication, every type and byte");
            };
            const auto columns = [&] {
                return "SELECT quote(" + names.join(")||','||quote(") + ") FROM " + table;
            };
            Copy c(real_backup(true, [&](Rig &r) {
                require(
                    r.inspect("SELECT count(*) FROM sqlite_schema WHERE type='table' AND name='" +
                              table + "'") == SqlRows{{1}},
                    "The store has the table of publications");
                for (const auto &name :
                     r.inspect("SELECT name FROM pragma_table_info('" + table + "')"))
                    names << name[0].toString();
                sql::Observer store(r.db);
                for (const QString &sql :
                     {QString("PRAGMA foreign_keys=ON"), QString("BEGIN"),
                      QString("INSERT INTO subathon_scene_revisions "
                              "VALUES(X'49',X'53',X'41',X'44',NULL,X'01')"),
                      QString("INSERT INTO subathon_scene_drafts "
                              "VALUES(X'49',X'53',X'44',X'41',NULL)"),
                      QString("COMMIT"), "INSERT INTO " + table + " VALUES(" + one + ')'})
                    (void)store.rows(sql);
                keeps(store.rows(columns()));
            }));
            keeps(c.rows(columns()));
            c.mark();
            keeps(c.rows(columns()));
            require(c.rows(identity) == SqlRows{{"epoch-a", "revision-a"}} &&
                        c.rows(newest).size() == 1,
                    "A new epoch and one restore that waits");
            c.publish();
            refused(c.r, c.db(), restore_waiting);
            keeps(c.rows(columns()));
        });
    }
    void R11_the_controls_start() {
        row([] {
            for (const auto source : {Copy::fresh, Copy::started}) {
                Copy c(source);
                c.move(c.r.dir.filePath("plain"));
                served(c.r, c.db());
            }
        });
    }
};

// #326 part A, the operation. R12 to R21 have an entry of their own (api-009a-restore).
namespace steps = subathon::server::program::testing;
using steps::RestoreCall, steps::RestoreFault;
using End = RestoreEnd;
using Left = RestoreLeft;
using Parts = std::array<QByteArray, 4>; // Archive, configuration file, credential key and image.
// Every call for a started copy in the order of the task: a step, then its writes, flushes and so
// on. After 12 the operation returns.
const auto whole =
    QByteArray("1|2|2 sync parent|3|3 write store.sqlite|4|4 sync store.sqlite|4 sync folder|5|6|"
               "6 write server.json|6 sync server.json|6 write credential.key|"
               "6 sync credential.key|6 sync folder|7|7 mark|8|9|9 sync store.sqlite|"
               "9 sync server.json|9 sync credential.key|9 sync folder|10|10 rename|11|"
               "11 sync parent|12")
        .split('|');
// Every restore: its ordinal, R and time, no receipts, no groups and no decision. Then the number
// of markers and of cleared ones.
const QString waits =
    "SELECT ordinal,lower(hex(restore_ref)),restored_utc_ms,highest_receipt IS NULL,highest_group,"
    "coalesce(decision_ref,actor_ref,decided_utc_ms) IS NULL,(SELECT count(*) FROM "
    "subathon_restore_markers),(SELECT count(*) FROM subathon_rule_chain_clearances) FROM "
    "subathon_restores ORDER BY ordinal";

// The account A of R07 as the owner of I.
void with_owner(Rig &r) {
    sql::corrupt(r.db, {"INSERT INTO subathon_accounts VALUES(X'49',X'41',1,X'65',X'72')",
                        "INSERT INTO subathon_permission_head VALUES(X'49',X'0000000000000001',"
                        "X'41',X'01')"});
    require(r.inspect("PRAGMA foreign_key_check").isEmpty() &&
                r.inspect("SELECT CAST(owner_ref AS TEXT) FROM subathon_permission_head WHERE "
                          "installation_ref=X'49'") == SqlRows{{"A"}},
            "PREREQUISITE: the installation has its owner");
}
const Parts &owned(bool started) {
    static const std::array made{real_backup(false, with_owner), real_backup(true, with_owner)};
    return made[started];
}
// Every entry below `path` with its mode, and the bytes of a file or the target of a link.
QMap<QString, QByteArray> tree(const QString &path) {
    QMap<QString, QByteArray> all;
    QDirIterator found(path, every, QDirIterator::Subdirectories);
    while (found.hasNext()) {
        const auto name = found.next();
        struct stat info{};
        require(::lstat(QFile::encodeName(name).constData(), &info) == 0, "An entry of the row");
        all[name.sliced(path.size() + 1)] =
            QByteArray::number(info.st_mode, 8) + ' ' +
            (S_ISREG(info.st_mode) ? content(name) : QFile::encodeName(QFile::symLinkTarget(name)));
    }
    return all;
}

// One restore into the empty folder `into`, beside an old site that has the backup.
struct Restoration {
    Rig r;
    Parts parts;
    QString old = r.dir.filePath("old"), into = r.dir.filePath("into"), parent = into;
    QByteArray archive = QFile::encodeName(old + "/backup"), key = archive + "-recovery.key";
    QString hex = QString::fromLatin1(ref_of('a').toHex()); // R in both names.
    steps::RestoreSetup setup;
    QByteArrayList calls = whole, seen;
    std::function<int(const QByteArray &)> at; // Before each call. It gives the errno.
    RestoreOutcome out;

    explicit Restoration(const Parts &made, unsigned char pair = 1) : parts(made) {
        folder(into);
        folder(old);
        const std::pair<QByteArray, QByteArray> files[]{
            {archive, parts[0]},          {key, recovery(pair)},     {"store", parts[3]},
            {"credential.key", parts[2]}, {"request-record", "one"}, {"backup-public.key", "text"}};
        for (const auto &[name, bytes] : files)
            keys::KeyFixture::write(
                name.startsWith('/') ? name : QFile::encodeName(old) + '/' + name, bytes);
        setup.values = mark_of('a');
        setup.marking = [this](SqliteWriter &) { seen << "7 mark"; };
        setup.before = [this](int step, RestoreCall call, const char *name) {
            constexpr const char *names[]{"", " write ", " sync ", " rename"};
            const auto next = QByteArray::number(step) + names[int(call)] + name;
            if (seen.isEmpty() || seen.last() != next)
                seen << next;
            return RestoreFault{at ? at(next) : 0};
        };
    }
    [[nodiscard]] QString unfinished() const { return "restore-unfinished-" + hex; }
    [[nodiscard]] QString restored() const { return "restored-" + hex; }
    [[nodiscard]] QString db(const QString &name) const {
        return into + '/' + name + "/store.sqlite";
    }
    // `last` is the last call that the operation makes.
    void run(End end, Left left, const QByteArray &last) {
        const auto site = tree(old), before = tree(into);
        out = restore_backup(archive.constData(), key.constData(),
                             QFile::encodeName(parent).constData(), setup);
        require(out.end == end && out.left == left,
                QString("Expected end %1, got end %2 with %3 left")
                    .arg(int(end))
                    .arg(int(out.end))
                    .arg(int(out.left)));
        require(seen == calls.first(calls.indexOf(last) + 1),
                "Exactly these calls, not up to " + QString::fromLatin1(seen.last()));
        require(tree(old) == site, "The old site and both inputs stay");
        const bool published = end == End::published;
        require(published || left != Left::nothing || tree(into) == before, "Nothing is left");
        require(published != out.folder.isEmpty() && published != out.installation.isEmpty() &&
                    (published || !out.credential_key),
                "Only a published copy has a path");
    }
    // `into` has only the folder `name` with the first `count` files. An empty image is not
    // compared.
    void holds(const QString &name, qsizetype count, const QByteArray &image) const {
        auto found = tree(into);
        require(found.take(name) == "40700 ", "A private folder");
        const std::pair<const char *, QByteArray> files[]{
            {"/store.sqlite", image}, {"/server.json", r.bytes}, {"/credential.key", parts[2]}};
        for (const auto &[file, bytes] : std::span(files).first(count)) {
            const auto entry = found.take(name + file);
            require(entry.startsWith("100600 ") && (bytes.isEmpty() || entry.sliced(7) == bytes),
                    "A private file with its exact bytes");
        }
        require(found.isEmpty(), "Nothing else is there");
    }
    // The copy as it is before `step`. From 11 on it has its final name.
    void stopped_before(int step, const QByteArray &image) {
        const auto name = step < 11 ? unfinished() : restored();
        holds(name, step < 4 ? 0 : step < 7 ? 1 : 3, step < 8 ? image : QByteArray());
        if (step > 7)
            require(sql::Observer(db(name)).rows(waits) == SqlRows{{1, hex, now, 1, 0, 1, 1, 0}},
                    "One committed wait");
        if (step < 11)
            refused(r, db(restored()), restore_wrong_folder, true);
        refused(r, db(name), step < 11 ? restore_unfinished : restore_waiting, step < 11);
    }
};

// R14 to R16. The last value is the row of backup_check_tests.cpp whose change the image has.
struct Refusal {
    const char *name;
    End end;
    const char *last;
    BackupReadStatus status = BackupReadStatus::opened;
    int changed = 0;
};
constexpr auto unread = BackupReadStatus::stopped;
constexpr Refusal refusals[]{
    {"R14-other-key", End::archive, "3", BackupReadStatus::other_recipient},
    {"R14-damaged-end", End::archive, "3 write store.sqlite", BackupReadStatus::damaged},
    {"R14-no-file", End::incomplete, "4"},
    {"R14-no-key", End::incomplete, "4", BackupReadStatus::opened, 64},
    {"R15-no-owner", End::no_owner, "5"},
    {"R15-older", End::version, "5", BackupReadStatus::opened, 67},
    {"R15-no-key", End::contents, "5", BackupReadStatus::opened, 63},
    {"R15-broken-check", End::contents, "5", BackupReadStatus::opened, 52},
    {"R15-wal", End::contents, "5", BackupReadStatus::opened, 84},
    {"R15-allocator", End::contents, "5", BackupReadStatus::opened, 85},
    {"R16-group", End::unsafe, "2", unread},
    {"R16-link", End::unsafe, "2", unread},
    {"R16-unfinished", End::occupied, "2", unread},
    {"R16-restored", End::occupied, "2", unread},
    {"R15-last-older", End::version, "5", BackupReadStatus::opened, 38},
    {"R15-newer", End::version, "5", BackupReadStatus::opened, 68}};

class RestoreOperationTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> outer_;

    static void kinds(std::initializer_list<const char *> names) {
        QTest::addColumn<int>("kind");
        for (int kind = 0; const auto *name : names)
            QTest::newRow(name) << kind++;
    }
  private slots:
    void initTestCase() { // As in RestoreTests, but this is the last class of its process.
        row([this] {
            const auto base =
                qEnvironmentVariableIsEmpty("TMPDIR") ? keys::protected_home() : QDir::tempPath();
            outer_ = std::make_unique<QTemporaryDir>(base + "/.restore-XXXXXX");
            require(outer_->isValid() && qputenv("TMPDIR", QFile::encodeName(outer_->path())),
                    "A private folder for all rows");
        });
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void R12_published_data() { kinds({"before-start", "started"}); }
    void R12_published() {
        QFETCH(int, kind);
        row([kind] {
            Restoration s(owned(kind == 1));
            require(s.parts[2] == (kind ? "SKP1" + QByteArray(16, 'A') + QByteArray(32, 'k') : ""),
                    "PREREQUISITE: only the started backup has the key");
            if (kind == 0)
                s.calls.removeIf([](const auto &call) { return call.endsWith("credential.key"); });
            s.setup.values.reset(); // Real random values and the real time.
            const auto from = QDateTime::currentMSecsSinceEpoch();
            s.run(End::published, Left::nothing, "12");
            const auto to = QDateTime::currentMSecsSinceEpoch();
            s.hex = QString::fromLatin1(s.out.folder.last(64));
            s.holds(s.restored(), 2 + kind, {});
            refused(s.r, s.db(s.restored()), restore_waiting);
            require(s.out.folder == QFile::encodeName(s.into + '/' + s.restored()) &&
                        s.out.installation == "I" && s.out.credential_key == (kind == 1),
                    "The path, the installation and the key");
            sql::Observer copy(s.db(s.restored())), site(s.old + "/store");
            const auto rows = copy.rows(waits);
            const auto utc = rows.value(0).value(2).toLongLong();
            require(rows == SqlRows{{1, s.hex, utc, 1, 0, 1, 1, 0}} && utc >= from && utc <= to,
                    "The first waiting row with R of the name and the present time");
            const QString refs =
                "SELECT session_epoch_ref,revision_ref FROM subathon_account_installation";
            const auto fresh = copy.rows(refs)[0], stale = site.rows(refs)[0];
            require(fresh[0].toByteArray().size() == 32 && fresh[1].toByteArray().size() == 32 &&
                        fresh[0] != fresh[1] && fresh[0] != stale[0] && fresh[1] != stale[1],
                    "A new epoch and a new revision");
            const QString stored = "SELECT * FROM subathon_provider_credentials ORDER BY scope";
            require(copy.rows(stored) == site.rows(stored) && copy.rows(stored).size() == 2 * kind,
                    "The stored credentials stay");
        });
    }
    void R13_waiting_backup() {
        row([] {
            Restoration s(real_backup(true, [](Rig &r) {
                with_owner(r);
                restored_in_place(r.db);
            }));
            const auto first = std::exchange(s.hex, QString::fromLatin1(ref_of('b').toHex()));
            s.setup.values = mark_of('b');
            s.run(End::published, Left::nothing, "12");
            s.holds(s.restored(), 3, {});
            refused(s.r, s.db(s.restored()), restore_waiting);
            sql::Observer copy(s.db(s.restored()));
            require(copy.rows(waits) == SqlRows{{1, first, now, 1, 0, 1, 2, 0},
                                                {2, s.hex, now, 1, 0, 1, 2, 0}} &&
                        copy.rows(identity) == SqlRows{{"epoch-b", "revision-b"}},
                    "Both rows, both open markers and another epoch");
        });
    }
    // Refused before the mark, and nothing is left.
    void R14_R15_R16_refused_data() {
        QTest::addColumn<int>("kind");
        for (int kind = 0; const auto &refusal : refusals)
            QTest::newRow(refusal.name) << kind++;
    }
    void R14_R15_R16_refused() {
        QFETCH(int, kind);
        row([kind] {
            const auto &[name, end, last, status, changed] = refusals[kind];
            auto parts = owned(true);
            if (kind == 1)
                parts[0].back() = char(parts[0].back() ^ 1);
            else if (kind == 2)
                parts = real_backup(false, [](Rig &r) {
                    with_owner(r);
                    require(QFile::remove(r.file), "The configuration file is gone");
                });
            else if (kind == 4)
                parts = real_backup(false);
            else if (changed != 0)
                parts[0] = changed_backup(changed, with_owner);
            Restoration s(parts, kind == 0 ? 2 : 1);
            if (kind == 10)
                require(::chmod(QFile::encodeName(s.into).constData(), 0770) == 0, "For a group");
            if (kind == 11)
                s.parent = s.r.dir.filePath("link");
            if (kind > 10 && changed == 0)
                require(QFile::link(kind == 11 ? s.into : "nothing",
                                    kind == 11   ? s.parent
                                    : kind == 12 ? s.into + '/' + s.unfinished()
                                                 : s.into + '/' + s.restored()),
                        "The link of the row");
            s.run(end, Left::nothing, last);
            const auto &read = s.out.read;
            require(read.status == status && read.inputs_known == (kind < 10 || changed != 0) &&
                        read.configuration_missing == (kind == 2) &&
                        read.unopened == quint64(kind == 3),
                    "What the reader says");
        });
    }
    // The first write to each file, every flush and the rename.
    void R17_failed_call_data() {
        QTest::addColumn<QByteArray>("call");
        for (const auto &call : whole)
            if (call.contains(' ') && call != "7 mark")
                QTest::newRow(call.constData()) << call;
    }
    void R17_failed_call() {
        QFETCH(QByteArray, call);
        row([&] {
            Restoration s(owned(true));
            const bool write = call.contains("write");
            s.at = [&](const QByteArray &next) { return next != call ? 0 : write ? ENOSPC : EIO; };
            const int step = call.first(call.indexOf(' ')).toInt();
            s.run(write ? End::space : End::io,
                  step < 7    ? Left::nothing
                  : step < 11 ? Left::unfinished
                              : Left::uncertain,
                  call);
            if (step > 7)
                s.stopped_before(step, {});
        });
    }
    // Somebody changes the parent during the restore. All of it stays.
    void R18_R20_disturbed_data() {
        kinds({"R18-foreign-file", "R20-time", "R20-side-file", "R20-occupied"});
    }
    void R18_R20_disturbed() {
        QFETCH(int, kind);
        row([kind] {
            Restoration s(owned(true));
            const auto db = s.db(s.unfinished()), aside = db + "-journal";
            const QByteArray last = kind == 0  ? "4 sync store.sqlite"
                                    : kind < 3 ? "8"
                                               : "10 rename";
            QMap<QString, QByteArray> kept;
            s.at = [&](const QByteArray &next) {
                if (next != last)
                    return 0;
                if (kind == 0)
                    require(QFile::rename(db, aside), "The file of the copy moves");
                if (kind == 1)
                    sql::corrupt(db, {"UPDATE subathon_restores SET restored_utc_ms="
                                      "restored_utc_ms+1"});
                else if (kind == 3)
                    folder(s.into + '/' + s.restored());
                else
                    keys::KeyFixture::write(QFile::encodeName(kind == 0 ? db : aside), "foreign");
                kept = tree(s.into);
                return kind == 0 ? EIO : 0;
            };
            s.run(kind == 0  ? End::io
                  : kind < 3 ? End::contents
                             : End::occupied,
                  Left::unfinished, last);
            require(tree(s.into) == kept && kept.size() == std::array{3, 4, 5, 5}[kind],
                    "The copy and the foreign entry stay");
            refused(s.r, db, restore_unfinished, true);
        });
    }
    void R19_lost_answer() {
        row([] {
            Restoration s(owned(true));
            auto armed = StorageError::not_open;
            s.setup.marking = [&](SqliteWriter &writer) {
                s.seen << "7 mark";
                armed = SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    writer, WorkControlFault::lose_next_commit_ack);
            };
            s.run(End::mark, Left::unfinished, "7 mark");
            require(armed == StorageError::none, "The answer of the commit gets lost");
            s.stopped_before(8, {});
        });
    }
    // A child process ends itself before each step, after the last flush and after one byte.
    void R21_ended_process_data() {
        kinds({"1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "synced", "one-byte"});
    }
    void R21_ended_process() {
        QFETCH(int, kind);
        row([step = kind + 1] {
            Restoration s(owned(true));
            const auto site = tree(s.old);
            const auto code =
                QProcess::execute(QCoreApplication::applicationFilePath(),
                                  {"restore-child", QString::number(step),
                                   QFile::decodeName(s.archive), QFile::decodeName(s.key), s.into});
            require(code == 100 + step, QString("The child ends with %1").arg(code));
            require(tree(s.old) == site, "The old site and both inputs stay");
            if (step > 2)
                return step == 13 ? s.stopped_before(4, s.parts[3].first(1))
                                  : s.stopped_before(step, s.parts[3]);
            require(tree(s.into).isEmpty(), "Nothing exists yet");
            refused(s.r, s.db(s.restored()), restore_wrong_folder, true);
        });
    }
};
} // namespace

// The child of R21. 13 is the second write, after one byte of the database. Exit 99: the operation
// came back.
int run_restore_child(char **argv) {
    const int cut = QByteArray(argv[2]).toInt();
    int writes = 0;
    steps::RestoreSetup setup;
    setup.values = mark_of('a');
    setup.before = [&](int step, RestoreCall call, const char *) {
        if (cut == 13 ? call == RestoreCall::write && ++writes == 2
                      : call == RestoreCall::step && step == cut)
            _exit(100 + cut);
        return cut == 13 ? RestoreFault{0, 1} : RestoreFault{};
    };
    (void)restore_backup(argv[3], argv[4], argv[5], setup);
    return 99;
}
int run_restore_operation_tests(int argc, char **argv) {
    RestoreOperationTests suite;
    return QTest::qExec(&suite, argc, argv);
}

// For backup_make_tests.cpp and R13: the transaction on the stopped store at `db`.
void restored_in_place(const QString &db) {
    require(marked(db, facts_of(db), mark_of('a')), "PREREQUISITE: the restore is committed");
}

int run_restore_tests(int argc, char **argv) {
    RestoreTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "restore_tests.moc"
