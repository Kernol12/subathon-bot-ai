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
#include "../support/credential_key_fixture.hpp"
#include "credential_repository_internal.hpp"
#include "fixture.hpp"
#include "live_rules_fixture.hpp"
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
#include <csignal>
#include <sodium.h>
#include <subathon/server/sqlite_receipts.hpp>
#include <sys/mman.h>
#include <sys/resource.h>

using namespace api_009a;
namespace keys = credential_test_support;
namespace adjustments = timer_adjustments_v37;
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

#ifdef RESTORE_LOOKUP_FAULT // H1: the first look at this name fails.
static QByteArray unseen;
static int looks = 0;
extern "C" int __real_fstatat(int, const char *, struct stat *, int);
extern "C" int __wrap_fstatat(int in, const char *path, struct stat *info, int flags) {
    if (unseen.isEmpty() || unseen != path || ++looks > 1)
        return __real_fstatat(in, path, info, flags);
    errno = EIO;
    return -1;
}
#endif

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
// From version 38 to 37.
const QStringList to_37{"DROP TABLE subathon_scene_publications",
                        "DELETE FROM subathon_migration_history WHERE version=38"};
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
        sql::corrupt(donor.db(), from == 1 ? to_1 : to_2);
        donor.move(donor.r.dir.filePath("plain"));
        folder(into);
        require(
            QDir().mkdir(into + '/' + name, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner),
            "The unfinished folder");
        keys::KeyFixture::write(QFile::encodeName(db), content(donor.db()));
        require(donor.rows("SELECT main_ms,grace_ms,(SELECT count(*) FROM "
                           "subathon_provider_credentials) FROM subathon_clock_checkpoint") ==
                        SqlRows{{3600000, 120000, 2}} &&
                    donor.rows("SELECT * FROM subathon_migration_history") ==
                        domain::history(from) &&
                    donor.rows(domain::schema) == domain::whole_schema(from),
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
QString text(std::string_view sql) { return QString::fromUtf8(sql.data(), qsizetype(sql.size())); }
const QString corrections = text(adjustments::table);
// Every column of one accepted correction (ED06) after its root and its timer, as quote() spells
// it.
const QString ed06 = "X'41',X'4F00FF',X'7231',X'7232',X'0000000000000001',500,X'00FF',-150,1,NULL,"
                     "100,73,7,0,0,1,0,73,57,0,0,2,X'00020005',-100,0,50,0,0";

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

class RestoreTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> outer_;
    std::optional<QByteArray> tmpdir_;
    static void versions() {
        QTest::addColumn<int>("from");
        QTest::newRow("H1") << 1;
        QTest::newRow("H2") << 2;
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
#else
    void release_identity() {
        row([] {
            domain::require_entries(sd::sqlite_successor_catalog(), 1);
            identity_at(1, {});
        });
    }
#endif

#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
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
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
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
                                         "'fixture_domain_a'),(SELECT count(*) FROM sqlite_schema "
                                         "WHERE tbl_name='fixture_domain_b'),(SELECT count(*) "
                                         "FROM sqlite_schema WHERE tbl_name="
                                         "'fixture_domain_c') FROM subathon_migration_history") ==
                            SqlRows{{from, 1, from, from == 1 ? 0 : 2, 0, 0}},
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
                 {std::pair{out.advance, 3 - from}, {out.verification, 0}})
                require(run && run->work.transaction == Tx::committed &&
                            run->work.error == WorkError::none && run->reason == Why::none &&
                            run->report && run->report->state == CatalogState::current &&
                            run->report->version == 3 && run->report->target_version == 3 &&
                            run->report->applied == applied,
                        "An acknowledged commit of version 3");
            s.donor.at = QFileInfo(s.db).path(); // From here on the rows of the copy.
            require(QDir(s.donor.at).entryList(every) == QStringList{"store"}, "One file");
            auto after = s.donor.everything();
            auto &history = after["subathon_migration_history"];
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
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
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

// #326, in an entry of their own (api-009a-restore): R12 to R21 and H1 to H3 run the operation, C01
// to C29 its command.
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
// The same started backup with one save of the rules while the event ran (#1944).
Parts with_live_rules(const live_rules::Live &x) {
    return real_backup(true, [&](Rig &r) {
        with_owner(r);
        live_rules::store(r.db, x);
    });
}
MigrationReason inside(const Parts &made) {
    Rig r;
    const auto image = r.dir.filePath("image");
    Rig::write(image, made[3]);
    return check_inside({image, made[3].size(), made[1], credential_detail::byte_view(made[2]),
                         [] { return true; }})
        .reason;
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
            if (call != RestoreCall::write || seen.isEmpty() || seen.last() != next)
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

// The command. No check shows a stream, because a wrong one can hold a secret.
void ends_as(const Ended &ran, const Ended &expected) {
    require(ran.code == expected.code,
            QString("Expected exit %1, got exit %2").arg(expected.code).arg(ran.code));
    require(ran.err == expected.err, "Standard error has exactly the agreed text");
    require(ran.out == expected.out, "Standard output has exactly the agreed text");
}
QByteArray restored_text(const QString &name, const char *installation, const char *key) {
    return "Restored folder: " + name.toLatin1() + "\nInstallation: " + installation +
           "\nCredential key: " + key +
           "\nEverything after the backup is missing. "
           "Keep the old server stopped. Start the server with the new folder. "
           "Sign in as the owner and review the restored event.\n";
}
// The built program in the old site. `out` and `err` name files there in place of the pipes.
Ended console(const Restoration &s, const QStringList &words, const char *out = "",
              const char *err = "", const std::function<void()> &child = {}) {
    QProcess process;
    process.setWorkingDirectory(s.old);
    process.setStandardOutputFile(*out ? s.old + '/' + out : QString(), QIODevice::Append);
    process.setStandardErrorFile(*err ? s.old + '/' + err : QString(), QIODevice::Append);
    process.setChildProcessModifier(child);
    process.start(SUBATHON_SERVER_PROGRAM, words, QIODevice::ReadOnly);
    require(process.waitForFinished(60000) && process.exitStatus() == QProcess::NormalExit,
            "The command ends");
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}
int messages = 0; // Of Qt, which the command let through.
// The same command in this process, with other users or another operation.
Ended in_process(const Restoration &s, uid_t real, uid_t effective,
                 const decltype(steps::RestoreCommandSetup::restore) &operation) {
    int out[2], err[2];
    struct sigaction pipe{}, size{};
    require(::pipe2(out, O_CLOEXEC) == 0 && ::pipe2(err, O_CLOEXEC) == 0 &&
                ::sigaction(SIGPIPE, nullptr, &pipe) == 0 &&
                ::sigaction(SIGXFSZ, nullptr, &size) == 0,
            "The state of this process");
    auto into = QFile::encodeName(s.into), archive = s.archive, key = s.key;
    char name[] = "subathon-server", verb[] = "restore", first[] = "--recovery-key",
         second[] = "--into";
    char *argv[]{name, verb, archive.data(), first, key.data(), second, into.data(), nullptr};
    messages = 0;
    const auto handler = qInstallMessageHandler(
        [](QtMsgType, const QMessageLogContext &, const QString &) { ++messages; });
    const int code = steps::run_restore(7, argv, {real, effective, out[1], err[1], operation});
    qInstallMessageHandler(handler);
    ::sigaction(SIGPIPE, &pipe, nullptr);
    ::sigaction(SIGXFSZ, &size, nullptr);
    const auto text = [](const int (&ends)[2]) {
        ::close(ends[1]);
        QFile read;
        require(read.open(ends[0], QIODevice::ReadOnly, QFileDevice::AutoCloseHandle), "A pipe");
        return read.readAll();
    };
    return {code, text(out), text(err)};
}
struct Line {
    const char *tag, *err;
    int changed = 0;       // As in Refusal.
    const char *call = ""; // The one that fails.
};
constexpr auto usage =
    "Run subathon-server restore ARCHIVE --recovery-key FILE --into FOLDER.\n"
    "Stop the server and workers first.\n"
    "Ctrl+C can leave an unfinished folder with readable data and the credential key.\n";
constexpr auto other_program = "This program cannot check this database version. Keep the backup. "
                               "Use the program version that made it.\n";
constexpr Line refused_calls[]{
    {"C06", "Check the backup file and its permissions.\n"},
    {"C07", "Check the recovery key file. Only your account may have access to it (chmod 600).\n"},
    {"C08", "This backup may need another recovery key.\n"},
    {"C09", "Unsupported backup version.\n"},
    {"C10", "The backup is too large.\n"},
    {"C11", "The backup is damaged or the key is wrong.\n"},
    {"C12", "This backup is incomplete.\nThe configuration file is missing or not valid.\n"},
    {"C13", "This backup is incomplete.\nSaved credentials that do not open: 1.\n", 64},
    {"C14", "Could not use the encryption library or protected memory.\n"},
    {"C15", other_program, 67},
    {"C16", other_program, 38},
    {"C17", other_program, 68},
    {"C18", "The database or its saved settings could not be verified.\n", 52},
    {"C19", "This backup has no owner account. Nobody could finish the review.\n"},
    {"C20", "Use the full path of a private folder you own. "
            "Check the folders above it and avoid links.\n"},
    {"C27", ""}};
constexpr Line refused_operations[]{
    {"C04", "Run restore as the user of the service, not as root.\n"},
    {"C05", "Run restore as the user of the service, not as root.\n"},
    {"C28", "This backup is incomplete.\nThe configuration file is missing or not valid.\n"
            "Saved credentials that do not open: 2.\n"},
    {"C21", "The folder already exists. Nothing was replaced.\n"},
    {"C22", "The disk is full or the storage limit was reached. Free some space and try again.\n",
     0, "3 write store.sqlite"},
    {"C23", "Could not finish the restore.\n", 0, "4 sync store.sqlite"},
    {"C24", "Could not confirm that the copy was saved for review.\n"
            "An unfinished folder may remain. Keep it private. Start again from the backup.\n"},
    {"C25",
     "Could not finish the restore.\nThe restored folder may not survive a power failure. "
     "Do not use it. Start again from the backup.\n",
     0, "11 sync parent"}};

class RestoreOperationTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> outer_;

    static void kinds(std::initializer_list<const char *> names) {
        QTest::addColumn<int>("kind");
        for (int kind = 0; const auto *name : names)
            QTest::newRow(name) << kind++;
    }
    static void lines(std::span<const Line> all) {
        QTest::addColumn<Line>("line");
        for (const auto &line : all)
            QTest::newRow(line.tag) << line;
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
    // #1944 part 1: a backup of an event whose rules were saved while it ran, with the saved row
    // and its three values in place of the program's own save. L22 lacks one of them.
    void L21_live_rules_restored() {
        row([] {
            const auto start = Rig().bytes;
            const auto x = live_rules::live(start);
            const auto made = with_live_rules(x);
            const auto stored = live_rules::stored_image(made[3]);
            require(stored.rows.size() == 1 && stored.configurations.value(x.ref) == x.rcf1 &&
                        stored.configurations.value(x.file_key) == x.file &&
                        stored.configurations.value(live_rules::version_of(start) + "/file") ==
                            start &&
                        stored.contexts == decltype(stored.contexts){{x.context, {x.text, x.link}}},
                    "PREREQUISITE: the image holds the Start and the live save");
            require(inside(made) == Why::none, "The image is sound");
            Restoration s(made);
            s.run(End::published, Left::nothing, "12");
            s.holds(s.restored(), 3, {});
            refused(s.r, s.db(s.restored()), restore_waiting);
            require(live_rules::records(s.db(s.restored())) == stored, "Every byte stays");
            sql::Observer copy(s.db(s.restored()));
            require(copy.rows(identity) == SqlRows{{"epoch-a", "revision-a"}} &&
                        copy.rows(waits) == SqlRows{{1, s.hex, now, 1, 0, 1, 1, 0}},
                    "A new epoch and one restore that waits");
        });
    }
    void L22_live_rules_incomplete() {
        row([] {
            auto x = live_rules::live(Rig().bytes);
            x.file_key.clear();
            const auto made = with_live_rules(x);
            const auto stored = live_rules::stored_image(made[3]);
            require(stored.rows.size() == 1 && stored.configurations.contains(x.ref) &&
                        !stored.configurations.contains(x.ref + "/file") &&
                        stored.contexts.size() == 1,
                    "PREREQUISITE: only the file of the live save is missing");
            require(inside(made) != Why::none, "The image is refused");
            Restoration s(made);
            s.run(End::contents, Left::nothing, "5");
        });
    }
    // The refused image differs from each sound one only in one thing: a live save needs an event
    // that has started.
    void L24_ready_with_live_rules() {
        row([] {
            const auto x = live_rules::live(Rig().bytes);
            const auto made = [&x](bool saved, bool begun) {
                return real_backup(true, [&](Rig &r) {
                    with_owner(r);
                    if (saved)
                        live_rules::store(r.db, x);
                    if (!begun)
                        live_rules::make_ready(r.db);
                });
            };
            require(inside(made(true, true)) == Why::none, "Active with a live save");
            require(inside(made(false, false)) == Why::none, "Ready without one");
            require(inside(made(true, false)) != Why::none, "Ready with a live save is refused");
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

    // C26 writes its output into the key.
    void C01_C02_C26_restored_data() { kinds({"C01", "C02", "C26"}); }
    void C01_C02_C26_restored() {
        QFETCH(int, kind);
        row([kind] {
            Restoration s(owned(kind > 0));
            const auto site = tree(s.old);
            const QString key = "backup-recovery.key";
            const auto ran =
                console(s, {"restore", "backup", "--recovery-key", key, "--into", s.into},
                        kind == 2 ? "backup-recovery.key" : "");
            const auto names = QDir(s.into).entryList(every);
            Ended expected{0, restored_text(names.value(0), "I", kind ? "yes" : "no"), {}};
            if (kind == 2)
                expected = {1,
                            {},
                            "Could not show the result. Do not use the new folder. "
                            "Start again from the backup.\n"};
            ends_as(ran, expected);
            static const QRegularExpression form("\\Arestored-[0-9a-f]{64}\\z");
            require(names.size() == 1 && form.match(names[0]).hasMatch(), "One restored folder");
            require(tree(s.old) == site, "The old site and both inputs stay");
            s.hex = names[0].last(64);
            s.holds(names[0], kind ? 3 : 2, {});
            refused(s.r, s.db(names[0]), restore_waiting);
            const auto rows = sql::Observer(s.db(names[0])).rows(waits);
            require(rows == SqlRows{{1, s.hex, rows.value(0).value(2), 1, 0, 1, 1, 0}},
                    "One wait with R of the name");
        });
    }
    void C03_to_C27_refused_data() {
        lines(refused_calls);
        for (const auto *tag : {"C03a", "C03b", "C03c", "C03d", "C03e", "C03f", "C03g", "C03h"})
            QTest::newRow(tag) << Line{tag, usage};
    }
    void C03_to_C27_refused() {
        QFETCH(Line, line);
        row([&] {
            const auto is = [&](const char *tag) { return qstrcmp(line.tag, tag) == 0; };
            auto parts = owned(true);
            auto &archive = parts[0];
            if (is("C09"))
                archive.replace(4, 2, QByteArray::fromHex("0002")); // Row 15 of check-backup.
            if (is("C10"))
                archive.replace(38, 8, QByteArray::fromHex("0000010000000001")); // Its row 17.
            if (is("C11"))
                archive.back() = char(archive.back() ^ 1);
            if (is("C12"))
                parts = real_backup(false, [](Rig &r) {
                    with_owner(r);
                    require(QFile::remove(r.file), "The configuration file is gone");
                });
            if (is("C19"))
                parts = real_backup(false);
            if (line.changed != 0)
                archive = changed_backup(line.changed, with_owner);
            const Restoration s(parts, is("C08") || is("C27") ? 2 : 1);
            const QString key = "backup-recovery.key";
            QStringList words{"restore", is("C06") ? "none" : "backup", "--recovery-key", key,
                              "--into",  is("C20") ? "../into" : s.into};
            for (const auto &[tag, at] : {std::pair{"C03b", 1}, {"C03c", 3}, {"C03d", 5}})
                if (is(tag))
                    words[at].clear();
            if (is("C03a"))
                words.removeLast();
            if (is("C03e"))
                words = {"restore", "backup", "--into", s.into, "--recovery-key", key};
            if (is("C03f"))
                words << "--database" << s.old + "/store";
            if (is("C03g") || is("C03h"))
                words << (is("C03g") ? "--no-source" : "-qmljsdebugger=port:1");
            if (is("C07"))
                require(::chmod(s.key.constData(), 0644) == 0, "Others may read the key");
            std::function<void()> child;
            if (is("C14"))
                child = [] {
                    const rlimit none{0, 0};
                    if (setrlimit(RLIMIT_MEMLOCK, &none) != 0 || mlock(&none, sizeof none) == 0)
                        _exit(126); // This process may lock memory without a limit.
                };
            const auto before = tree(s.r.dir.path());
            ends_as(console(s, words, "", is("C27") ? "backup" : "", child), {1, {}, line.err});
            require(tree(s.r.dir.path()) == before, "No copy, and both inputs stay");
        });
    }
    void C04_to_C28_refused_data() { lines(refused_operations); }
    void C04_to_C28_refused() {
        QFETCH(Line, line);
        row([&] {
            const auto is = [&](const char *tag) { return qstrcmp(line.tag, tag) == 0; };
            Restoration s(owned(true));
            if (is("C21"))
                require(QFile::link("nothing", s.into + '/' + s.restored()), "The name is taken");
            s.at = [&](const auto &call) {
                return call != line.call ? 0 : is("C22") ? ENOSPC : EIO;
            };
            if (is("C24"))
                s.setup.marking = [](SqliteWriter &writer) {
                    (void)SqliteWriterWorkAccess::inject_next_control_ack_loss(
                        writer, WorkControlFault::lose_next_commit_ack);
                };
            const uid_t user = is("C04") ? 0 : is("C05") ? 1000 : ::getuid();
            const auto site = tree(s.old), before = tree(s.into);
            QList<QByteArrayList> calls;
            const auto ran =
                in_process(s, user, is("C05") ? 1001 : user,
                           [&](const char *archive, const char *key, const char *into) {
                               calls << QByteArrayList{archive, key, into};
                               if (is("C23"))
                                   qWarning("QSqlQuery: a synthetic warning");
                               if (is("C28")) // No real backup has both facts.
                                   return RestoreOutcome(End::incomplete, Left::nothing,
                                                         {BackupReadStatus::opened, true, 2});
                               return restore_backup(archive, key, into, s.setup);
                           });
            ends_as(ran, {1, {}, line.err});
            QList<QByteArrayList> expected;
            if (!is("C04") && !is("C05"))
                expected << QByteArrayList{s.archive, s.key, QFile::encodeName(s.into)};
            require(calls == expected, "One operation with the exact paths, or none");
            require(messages == 0, "No message of Qt gets out");
            require(tree(s.old) == site, "The old site and both inputs stay");
            if (is("C24") || is("C25"))
                return s.stopped_before(is("C24") ? 8 : 11, {});
            require(tree(s.into) == before, "Nothing is new");
        });
    }
    void C29_only_the_name_and_a_safe_installation() {
        row([] {
            const auto name = "restored-" + QString(64, u'b');
            const RestoreOutcome out(End::published, Left::nothing, {BackupReadStatus::opened},
                                     "/synthetic/" + name.toLatin1(), "A\n\x1b\u202e\x42", true);
            const Restoration s(owned(true));
            ends_as(in_process(s, ::getuid(), ::geteuid(), [&](auto...) { return out; }),
                    {0, restored_text(name, "A???B", "yes"), {}});
        });
    }

    // #1996.
#ifdef RESTORE_LOOKUP_FAULT
    void H1_failed_look_at_the_final_name() {
        row([] {
            Restoration s(owned(true));
            unseen = s.restored().toLatin1();
            s.run(End::io, Left::nothing, "2");
            require(looks == 1, "One failed look");
        });
    }
#endif
    void H2_failed_allocation() {
        row([] {
            Restoration s(owned(true));
            const QByteArray first = "3 write store.sqlite";
            s.at = [&](const auto &call) { return call == first ? throw std::bad_alloc() : 0; };
            s.run(End::io, Left::nothing, first);
        });
    }
    void H3_recorder_keeps_repeated_calls() {
        row([] {
            const Restoration s(owned(true));
            for (const auto call : {RestoreCall::step, RestoreCall::sync, RestoreCall::write})
                for (int time = 0; time < 2; ++time)
                    (void)s.setup.before(3, call, call == RestoreCall::step ? "" : "store.sqlite");
            (void)s.setup.before(3, RestoreCall::write, "server.json");
            require(s.seen == QByteArrayList{"3", "3", "3 sync store.sqlite", "3 sync store.sqlite",
                                             "3 write store.sqlite", "3 write server.json"},
                    "Only the parts of one write are one call");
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
