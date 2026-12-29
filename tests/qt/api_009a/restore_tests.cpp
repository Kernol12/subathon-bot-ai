// SPDX-License-Identifier: GPL-3.0-or-later
// A restored copy (#1875, docs/contracts/storage-007-restore-v1.md). Each copy comes from a real
// backup, opened with a synthetic recovery key and checked. These rows model only the folder steps
// of #326. Every refusal runs twice through the production entry and twice through the built
// program. Only damage is written by hand into subathon_restores.
#include "../support/credential_key_fixture.hpp"
#include "credential_repository_internal.hpp"
#include "fixture.hpp"
#include "program/backup_inside.hpp"
#include "program/backup_read.hpp"
#include "program/restore.hpp"
#include "program/writer_profile.hpp"
#include "sqlite_milestone_edit_detail.hpp"
#include "start_seed.hpp"

#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <sodium.h>
#include <subathon/server/sqlite_receipts.hpp>

using namespace api_009a;
namespace keys = credential_test_support;
using subathon::server::testing::SqliteWriterWorkAccess;
using subathon::server::testing::WorkControlFault;

// From backup_make_tests.cpp.
std::array<QByteArray, 4> real_backup(bool started, const std::function<void(Rig &)> &before = {});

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
        std::array<unsigned char, 32> seed, open, secret;
        seed.fill(1);
        require(crypto_box_seed_keypair(open.data(), secret.data(), seed.data()) == 0, "The pair");
        const auto archive = QFile::encodeName(r.dir.filePath("archive"));
        const auto key = QFile::encodeName(r.dir.filePath("recovery"));
        keys::KeyFixture::write(archive, made[0]);
        keys::KeyFixture::write(key, "SBKR\1" + keys::blob(open) + keys::blob(secret));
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
    // The schema and every row of every table.
    [[nodiscard]] QMap<QString, SqlRows> everything() const {
        const auto schema = rows("SELECT * FROM sqlite_schema");
        QMap<QString, SqlRows> all{{"sqlite_schema", schema}};
        for (const auto &table : schema)
            if (const auto name = table[1].toString(); table[0] == "table")
                all[name] = rows("SELECT * FROM " + name);
        return all;
    }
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
// R11: no activation, so no listener, provider, delivery or backup. No clock and no wake.
void refused(Rig &r, const QString &db, const QByteArray &line, bool before_the_lock = false) {
    const auto old = entries(r, !before_the_lock);
    for (int time = 0; time < 2; ++time) {
        const auto seen = serve(r, db);
        require(seen.result.status == Status::store_refused && seen.activated == 0,
                "The start is refused before the activation");
        require(seen.result.operator_reason == line.toStdString(),
                "The start gives its reason, not: " +
                    QString::fromStdString(seen.result.operator_reason));
        require(!r.wake && r.reads == 0 && r.delay == -1, "The clock never runs");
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

class RestoreTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> outer_;
    std::optional<QByteArray> tmpdir_;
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

    void R01_ordinary_stores() {
        row([] {
            Rig r;
            for (const int applied : {head, 0}) {
                const auto seen = serve(r, r.db);
                require(seen.result.status == Status::ready && seen.activated == 1 &&
                            seen.result.report && seen.result.report->version == 36 &&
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
                sql::corrupt(db, {"DROP TABLE subathon_restores",
                                  "DELETE FROM subathon_migration_history WHERE version=36"});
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
            if (kind == 17) { // The first start may change the journal mode, but no content.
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
} // namespace

// For backup_make_tests.cpp: the transaction on the stopped store at `db`.
void restored_in_place(const QString &db) {
    require(marked(db, facts_of(db), mark_of('a')), "PREREQUISITE: the restore is committed");
}

int run_restore_tests(int argc, char **argv) {
    RestoreTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "restore_tests.moc"
