// SPDX-License-Identifier: GPL-3.0-or-later
// The console command check-backup (#1850, #1881, #1871). Every row runs the built program, except
// 45 and 46, which call the reader directly, 48, which calls the check of the key file, and 69 and
// 77, which run the command in this process. 49 and 64 to 66 do that too. The archives of 02 to 47
// are built here from the contracts in backup_make.hpp and backup_envelope.hpp and sealed with
// #1593 for synthetic pairs. 01, 32, 38 and 49 to 85 use real backups of make-backup, and the
// damaged ones are sealed again after one change inside. No row prints a path, a key or stored
// bytes.
#include "../support/credential_key_fixture.hpp"
#include "backup_envelope.hpp"
#include "fixture.hpp"
#include "live_clock_store.hpp"
#include "old_stores.hpp"
#include "program/backup_read.hpp"
#include "start_seed.hpp"

#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <QScopeGuard>
#include <QtEndian>
#include <csignal>
#include <sodium.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>

using namespace api_009a;
namespace backup = subathon::server::detail::backup;
namespace keys = credential_test_support;
using Step = subathon::server::program::testing::BackupCheckStep;

// From backup_make_tests.cpp.
std::array<QByteArray, 4> real_backup(bool started, const std::function<void(Rig &)> &before = {});

namespace {
QByteArray content(const QString &path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "A file of the row opens");
    return file.readAll();
}
mode_t mode_of(const QString &path) {
    struct stat info{};
    require(lstat(QFile::encodeName(path).constData(), &info) == 0, "An entry of the row exists");
    return info.st_mode;
}
void set_mode(const QString &path, mode_t mode) {
    require(::chmod(QFile::encodeName(path).constData(), mode) == 0, "The mode is set");
}
// Every entry of all rows' folder with its mode and bytes. It does not follow a link.
QMap<QString, QByteArray> state() {
    QMap<QString, QByteArray> all;
    QDirIterator entries(QDir::tempPath(),
                         QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                         QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        const auto path = entries.next();
        const auto mode = mode_of(path);
        all[path] = QByteArray::number(mode, 8) + ' ' +
                    (S_ISREG(mode)   ? content(path)
                     : S_ISLNK(mode) ? QFile::encodeName(QFile::symLinkTarget(path))
                                     : QByteArray());
    }
    return all;
}

struct Run {
    int code = -1; // -1: it did not start, end in time or exit normally.
    QByteArray out, err;
};
struct How {
    std::function<void()> child{}; // Runs in the new process just before the program starts.
    QString append_to{};           // A file in place of the pipe for standard output.
    QString errors_to{};           // The same for standard error.
    QString temporary{};           // TMPDIR of the new process.
    std::function<void()> after{}; // Runs here when the program has ended.
    // Runs the command in this process instead and gets its steps.
    std::function<void(Step, const std::string &)> at{};
};
// The command in this process, with its output in memory. What it changes for its own process is
// restored.
Run observed(const QStringList &arguments, const How &how) {
    const std::array<int, 2> files{::memfd_create("out", MFD_CLOEXEC),
                                   ::memfd_create("err", MFD_CLOEXEC)};
    struct sigaction pipe{}, size{};
    require(files[0] >= 0 && files[1] >= 0 && ::sigaction(SIGPIPE, nullptr, &pipe) == 0 &&
                ::sigaction(SIGXFSZ, nullptr, &size) == 0,
            "The state of this process");
    const auto messages = qInstallMessageHandler(nullptr);
    qInstallMessageHandler(messages);
    const auto restore = qScopeGuard([&] {
        qInstallMessageHandler(messages);
        ::sigaction(SIGPIPE, &pipe, nullptr);
        ::sigaction(SIGXFSZ, &size, nullptr);
        ::close(files[0]);
        ::close(files[1]);
    });
    QByteArrayList words{"subathon-server"};
    for (const auto &argument : arguments)
        words << QFile::encodeName(argument);
    std::vector<char *> argv;
    for (auto &word : words)
        argv.push_back(word.data());
    argv.push_back(nullptr);
    Run ran;
    ran.code = subathon::server::program::testing::run_check_backup(int(words.size()), argv.data(),
                                                                    {files[0], files[1], how.at});
    const auto text = [](int fd) {
        QByteArray bytes(4096, '\0');
        bytes.resize(std::max<ssize_t>(0, ::pread(fd, bytes.data(), bytes.size(), 0)));
        return bytes;
    };
    ran.out = text(files[0]);
    ran.err = text(files[1]);
    return ran;
}
Run run(const QStringList &arguments, const QString &working, const How &how = {}) {
    if (how.at)
        return observed(arguments, how);
    QProcess process;
    process.setWorkingDirectory(working);
    if (how.child)
        process.setChildProcessModifier(how.child);
    if (!how.append_to.isEmpty())
        process.setStandardOutputFile(how.append_to, QIODevice::Append);
    if (!how.errors_to.isEmpty())
        process.setStandardErrorFile(how.errors_to, QIODevice::Append);
    if (!how.temporary.isEmpty()) {
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("TMPDIR", how.temporary);
        process.setProcessEnvironment(environment);
    }
    process.start(SUBATHON_SERVER_PROGRAM, arguments, QIODevice::ReadOnly);
    const bool ended = process.waitForFinished(60000);
    if (how.after)
        how.after();
    if (!ended || process.exitStatus() != QProcess::NormalExit)
        return {};
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}

struct Expected {
    int code = 0;
    QByteArray out, err;
};
const QByteArray opens =
    "Your recovery key opens this backup file. The database inside was not checked.\n";
const QByteArray incomplete = opens + "This backup is incomplete.\n";
const QByteArray no_configuration = "The configuration file is missing or not valid.\n";
const QByteArray one_credential = "Saved credentials that do not open: 1.\n";
const Expected complete{
    0, "Your recovery key opens this backup file. This backup can be read again.\n", {}};
Expected refused(const QByteArray &line) { return {1, {}, line + '\n'}; }
const auto usage = refused("Run subathon-server check-backup ARCHIVE --recovery-key FILE.");
const auto bad_key = refused("Check the recovery key file. Only your account may have access to "
                             "it (chmod 600).");
const auto bad_archive = refused("Check the backup file and its permissions.");
const auto no_crypto = refused("Could not use the encryption library or protected memory.");
const auto other_key = refused("This backup may need another recovery key.");
const auto unsupported = refused("Unsupported backup version.");
const auto too_large = refused("The backup is too large.");
const auto damaged = refused("The backup is damaged or the key is wrong.");
const auto not_shown = refused("Could not show the result.");
const auto contents = refused("The database or its saved settings could not be verified.");
const auto version = refused("This program cannot check this database version.");
const auto no_copy =
    refused("Could not make the temporary copy of the database. It needs a private "
            "folder with enough free space. TMPDIR chooses the folder.");
const auto interrupted = refused("The backup check was interrupted.");
const auto copy_remains =
    refused("A temporary database may remain. Keep the temporary folder private.");

struct Pair {
    std::array<unsigned char, 32> open, secret;
};
Pair pair_from(unsigned char first) {
    Pair pair;
    std::array<unsigned char, 32> seed;
    seed.fill(first);
    require(sodium_init() >= 0 &&
                crypto_box_seed_keypair(pair.open.data(), pair.secret.data(), seed.data()) == 0,
            "A synthetic pair");
    return pair;
}
// The file of make-backup-key.
QByteArray key_file(const Pair &open, const Pair &secret) {
    return "SBKR\1" + keys::blob(open.open) + keys::blob(secret.secret);
}
QByteArray key_file() { return key_file(pair_from(1), pair_from(1)); }

template <class Number> QByteArray big(Number number) {
    const auto bytes = qToBigEndian(number);
    return {reinterpret_cast<const char *>(&bytes), sizeof bytes};
}
QByteArray with(QByteArray bytes, qsizetype at, const QByteArray &changed) {
    return bytes.replace(at, changed.size(), changed);
}
// SBKP version 1 with F, K, B and U as declared and with exactly the bytes they declare.
QByteArray inner(char mode, quint32 f, quint32 k, quint64 b, quint64 unopened = 0) {
    const auto key = "SKP1" + QByteArray(16, 'A') + QByteArray(32, 'k');
    return "SBKP\1" + QByteArray(1, mode) + big(f) + big(k) + big(unopened) + big(b) +
           QByteArray(f, 'c') + key.repeated(k) + QByteArray(qsizetype(b), 'd');
}

struct Reading final : backup::Source {
    QByteArray bytes;
    qsizetype at = 0;
    backup::ReadResult read(std::span<unsigned char> into) noexcept override {
        const auto count = std::min(qsizetype(into.size()), bytes.size() - at);
        std::copy_n(bytes.constData() + at, count, into.begin());
        at += count;
        return {count ? backup::ReadStatus::data : backup::ReadStatus::end, std::size_t(count)};
    }
};
struct Sealed final : backup::Sink {
    QByteArray bytes;
    backup::WriteResult write(std::span<const unsigned char> part) noexcept override {
        bytes += keys::blob(part);
        return backup::WriteResult::ok;
    }
};
// `size` is the size of the file in the examples table.
QByteArray seal(const QByteArray &bytes, qsizetype size = 0) {
    Reading source;
    source.bytes = bytes;
    Sealed file;
    const auto pair = pair_from(1);
    require(backup::seal(source, quint64(bytes.size()), {pair.open}, file, backup::max_content_size,
                         std::atomic_bool{false}) == backup::Result::ok,
            "The archive of the row is sealed");
    const auto frames = (bytes.size() + 65535) / 65536 + 1;
    require(file.bytes.size() == 150 + bytes.size() + 17 * frames &&
                (size == 0 || file.bytes.size() == size),
            "The archive has the size of the examples table");
    return file.bytes;
}
QByteArray inner_b() { return inner(1, 22, 0, 65484); }
QByteArray archive_b() { return seal(inner_b(), 65720); }

struct Given {
    QByteArray archive, key = key_file();
    mode_t key_mode = 0600, archive_mode = 0600;
};
// The two files in a folder of their own.
struct Files {
    QTemporaryDir dir;
    Given given;
    QString archive, key = dir.filePath("backup-recovery.key");
    // The name says the opposite of the result, because it counts for nothing.
    explicit Files(Given files, const Expected &expected = complete)
        : given(std::move(files)),
          archive(dir.filePath(expected.code == 0 ? "backup-20261227T000000Z-incomplete.sbke"
                                                  : "backup-20261227T000000Z.sbke")) {
        require(dir.isValid(), "A folder for the row");
        keys::KeyFixture::write(QFile::encodeName(archive), given.archive);
        keys::KeyFixture::write(QFile::encodeName(key), given.key);
    }
    void check(const Expected &expected, const QStringList &arguments, const How &how = {}) const {
        const auto before = state();
        const std::pair<QString, mode_t> modes[]{{archive, given.archive_mode},
                                                 {key, given.key_mode}};
        for (const auto &[path, mode] : modes)
            set_mode(path, mode);
        const auto ran = run(QStringList{"check-backup"} + arguments, dir.path(), how);
        for (const auto &[path, mode] : modes) {
            require((mode_of(path) & 07777) == mode, "The rights of both files stay");
            set_mode(path, 0600); // So that the row can read the file again.
        }
        require(state() == before, "Both files stay as they were and no file is new");
        require(ran.code == expected.code,
                QString("Expected exit %1, got exit %2").arg(expected.code).arg(ran.code));
        require(ran.out == expected.out, "Standard output has exactly the agreed text");
        require(ran.err == expected.err, "Standard error has exactly the agreed text");
    }
    void check(const Expected &expected, const How &how = {}) const {
        check(expected, {archive, "--recovery-key", key}, how);
    }
};

// The reader opens both files and gives exactly the three sections, and an absent one not at all.
void gives(const Files &files, const QByteArrayList &sections) {
    set_mode(files.archive, files.given.archive_mode);
    set_mode(files.key, files.given.key_mode);
    QByteArrayList got(3);
    bool absent = false;
    const auto read = read_backup(QFile::encodeName(files.archive).constData(),
                                  QFile::encodeName(files.key).constData(),
                                  [&](BackupSection name, std::span<const unsigned char> part) {
                                      got[int(name)] += keys::blob(part);
                                      absent = absent || sections[int(name)].isEmpty();
                                      return true;
                                  });
    require(read.status == BackupReadStatus::opened && !read.configuration_missing &&
                read.unopened == 0,
            "The reader opens it and it names no missing part");
    require(got == sections && !absent, "Exactly the three sections");
}

// #1871: a real backup, taken apart. `fresh` has not started and includes the configuration file.
// `started` has the configuration in the database and two credentials. Both are made once.
struct Real {
    QByteArray archive, file, key, image;
    char mode = 0;
    [[nodiscard]] QByteArray sealed(quint64 unopened = 0) const {
        return seal("SBKP\1" + QByteArray(1, mode) + big(quint32(file.size())) +
                    big(quint32(key.size() / 52)) + big(unopened) + big(quint64(image.size())) +
                    file + key + image);
    }
};
Real real(bool started, const std::function<void(Rig &)> &before = {}) {
    const auto [archive, file, key, image] = real_backup(started, before);
    return {archive, file, key, image, char(file.isEmpty() ? 0 : 1)};
}
const Real &fresh() {
    static const auto made = real(false);
    return made;
}
const Real &started() {
    static const auto made = real(true);
    return made;
}
SqlRows rows(const QByteArray &image, const QString &query) {
    const QTemporaryDir folder;
    Rig::write(folder.filePath("image"), image);
    return sql::Observer(folder.filePath("image")).rows(query);
}
// Makes one change in a copy of the image. `shown` is a condition that only the change makes true.
// Both checks of SQLite then find nothing, or only what `broken` and `orphans` say.
void change(Real &backup, const QStringList &updates, const QString &shown,
            const QString &broken = "ok", const SqlRows &orphans = {}) {
    const QTemporaryDir folder;
    const auto path = folder.filePath("image");
    Rig::write(path, backup.image);
    const auto look = [&](const QString &query) { return sql::Observer(path).rows(query); };
    require(look("SELECT " + shown) == SqlRows{{0}}, "The image before the change");
    sql::corrupt(path, updates);
    require(look("SELECT " + shown) == SqlRows{{1}}, "The image has the change");
    require(look("PRAGMA integrity_check") == SqlRows{{broken}} &&
                look("PRAGMA foreign_key_check") == orphans,
            "Both checks of SQLite find only what the row says");
    require(QDir(folder.path()).entryList(QDir::Files | QDir::Hidden) == QStringList{"image"},
            "No journal and no WAL");
    backup.image = content(path);
}
// As in R08_allocator_disagrees (restore_tests.cpp): there are no receipts.
void allocator_disagrees(Real &backup) {
    change(backup, {"UPDATE subathon_receipt_allocator SET last_allocated=X'0000000000000007'"},
           "(SELECT last_allocated IS X'0000000000000007' AND NOT EXISTS(SELECT 1 FROM "
           "subathon_receipts) FROM subathon_receipt_allocator)");
}
// The image as a server of format 1 left it at version 38 or 37, and one version beyond ours.
void older(Real &backup, int at) {
    const QTemporaryDir folder;
    const auto path = folder.filePath("image");
    // The header, the history and whether any object of the publications exists.
    const QString state = "SELECT catalog_format,count(*),max(version),EXISTS(SELECT 1 FROM "
                          "sqlite_schema WHERE tbl_name='subathon_scene_publications') FROM "
                          "subathon_catalog,subathon_migration_history";
    Rig::write(path, backup.image);
    require(sql::Observer(path).rows(state) == SqlRows{{2, 1, 1, 1}}, "The image of release 1");
    sql::corrupt(path, at == 37 ? to_format_1_v37() : to_format_1());
    {
        sql::Observer image(path);
        sql::healthy(image);
        require(image.rows(state) == SqlRows{{1, at, at, int(at == 38)}},
                "The header, the history and the objects of format 1");
    }
    require(QDir(folder.path()).entryList(QDir::Files | QDir::Hidden) == QStringList{"image"},
            "No journal and no WAL");
    backup.image = content(path);
}
void newer(Real &backup) {
    change(backup,
           {QString("INSERT INTO subathon_migration_history VALUES(%1,'next-test',zeroblob(32))")
                .arg(head + 1)},
           QString("(SELECT max(version)=%1 FROM subathon_migration_history)").arg(head + 1));
}
// The reader opens the changed backup, but the command refuses what is inside.
void refused_inside(const Real &backup, const Expected &expected = contents) {
    const Files files({backup.sealed()});
    gives(files, {backup.file, backup.key, backup.image});
    files.check(expected);
}
// The valid saved timer of start_tests.cpp:23-25 as the newest section, and its row.
const QString newest_timer =
    R"(INSERT INTO main.subathon_setup_sections VALUES(X'49','timer',1,)"
    R"('{"timer_ref":"main","initial_main_ms":1000,"maximum_main_ms":1500,"end_mode":"grace",)"
    R"("grace_duration_ms":7000,"grace_reuse":"shared","hard_end_utc_ms":2000}',X'41',500))";
QString section_count(const QString &section, const QString &more = "1") {
    return "(SELECT count(*) FROM subathon_setup_sections WHERE installation_ref=X'49' AND "
           "revision=1 AND account_ref=X'41' AND saved_utc_ms=500 AND section='" +
           section + "' AND " + more + ')';
}
// SQL for the present state, its configuration and one value in hex.
const QString in_state = " WHERE token=(SELECT token FROM subathon_app_head)";
const QString in_rules =
    " WHERE reference=(SELECT configuration_ref FROM subathon_app_states" + in_state + ')';
// The clock row of the last head move.
const QString in_root =
    " WHERE revision=(SELECT revision FROM subathon_clock_checkpoint) AND ordinal=0";
QString hex(const QByteArray &bytes) { return "X'" + QString::fromLatin1(bytes.toHex()) + '\''; }

// Sets both limits of the new process and proves it.
std::function<void()> limited(decltype(RLIMIT_FSIZE) resource, rlim_t bytes) {
    return [resource, bytes] {
        const rlimit wanted{bytes, bytes};
        rlimit now{};
        if (setrlimit(resource, &wanted) != 0 || getrlimit(resource, &now) != 0 ||
            now.rlim_cur != bytes || now.rlim_max != bytes ||
            std::signal(SIGXFSZ, SIG_DFL) == SIG_ERR)
            _exit(126);
    };
}
// The steps of the command in this process.
struct Steps {
    QList<Step> seen;
    How how{.at = [this](Step step, const std::string &) { seen << step; }};
};

// A second name of the same file, not a symbolic link.
void second_name(const QString &file, const QString &name) {
    require(::link(QFile::encodeName(file).constData(), QFile::encodeName(name).constData()) == 0,
            "A second name of a file");
}

// Overwrites the first byte of one file as soon as the first part of the archive has arrived. Both
// files are an hour old before that, so that the change always shows in the times.
void changed_during_the_check(const QString Files::*changed, BackupReadStatus expected) {
    const Files files({archive_b()});
    const auto archive = QFile::encodeName(files.archive), key = QFile::encodeName(files.key);
    const timespec old{::time(nullptr) - 3600, 0}, times[2]{old, old};
    for (const auto &path : {archive, key})
        require(::utimensat(AT_FDCWD, path.constData(), times, 0) == 0, "An old file");
    bool done = false;
    const auto read = read_backup(archive.constData(), key.constData(), [&](auto, auto) {
        QFile file(files.*changed);
        done = done || (file.open(QIODevice::ReadWrite) && file.write("X") == 1 && file.flush());
        return done;
    });
    require(done && content(files.*changed).startsWith('X'), "The file changed during the check");
    require(read.status == expected,
            QString("Expected status %1, got %2").arg(int(expected)).arg(int(read.status)));
}

class BackupCheckTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> outer_;
    std::optional<QByteArray> tmpdir_;
  private slots:
    // make-backup in row 01 needs a store below safe folders, which /tmp is not.
    void initTestCase() {
        row([this] {
            if (qEnvironmentVariableIsSet("TMPDIR"))
                tmpdir_ = qgetenv("TMPDIR");
            const auto base =
                tmpdir_.value_or("").isEmpty() ? keys::protected_home() : QDir::tempPath();
            outer_ = std::make_unique<QTemporaryDir>(base + "/.backup-check-XXXXXX");
            require(outer_->isValid() && qputenv("TMPDIR", QFile::encodeName(outer_->path())),
                    "A private folder for all rows");
        });
    }
    void cleanupTestCase() {
        QVERIFY(tmpdir_ ? qputenv("TMPDIR", *tmpdir_) : qunsetenv("TMPDIR"));
        outer_.reset();
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void files_data() {
        QTest::addColumn<Given>("given");
        QTest::addColumn<Expected>("expected");
        QTest::addColumn<QByteArrayList>("sections"); // Of filler that the reader opens.
        const auto add = [](const char *id, const Given &given, const Expected &expected,
                            const QByteArrayList &sections = {}) {
            QTest::newRow(id) << given << expected << sections;
        };
        row([&] {
            const auto inner_a = inner(0, 0, 1, 65536), a = seal(inner_a, 65819), b = archive_b();
            const auto split_key = inner(1, 65504, 1, 1); // Two bytes of SKP1 per frame.
            const auto largest_file = seal(inner(1, 262144, 0, 1), 262427);
            const auto one = pair_from(1), two = pair_from(2);
            const auto resealed = [&](const char *id, const QByteArray &bytes,
                                      const Expected &expected = damaged) {
                add(id, {seal(bytes)}, expected);
            };
            const auto skp1 = "SKP1" + QByteArray(16, 'A') + QByteArray(32, 'k');
            add("02", {a}, contents, {{}, skp1, QByteArray(65536, 'd')});
            add("03", {b}, contents, {QByteArray(22, 'c'), {}, QByteArray(65484, 'd')});
            add("04", {seal(inner(2, 0, 0, 4096), 4310)}, {2, incomplete + no_configuration, {}});
            resealed("05", inner(0, 0, 1, 65536, 1), {2, incomplete + one_credential, {}});
            resealed("06", inner(2, 0, 0, 4096, 1),
                     {2, incomplete + no_configuration + one_credential, {}});
            add("07", {seal(split_key, 65788), key_file(), 0400}, contents,
                {QByteArray(65504, 'c'), skp1, "d"});
            add("08", {a, key_file(two, two)}, other_key);
            add("09", {a, key_file(one, two)}, damaged);
            add("10", {with(a, 65703, QByteArray(1, char(a[65703] ^ 1)))}, damaged);
            add("11", {a.first(65802)}, damaged);
            add("14", {with(b, 0, "SBKX")}, damaged);
            add("15", {with(b, 4, big(quint16(2)))}, unsupported);
            add("17", {with(b, 38, big((quint64(1) << 40) + 1))}, too_large);
            resealed("18", with(inner_b(), 0, "SBKX"));
            resealed("19", with(inner_b(), 4, "\2"), unsupported);
            resealed("20", with(inner_b(), 5, QByteArray(1, 0)));
            resealed("21", with(inner_a, 5, "\1"));
            resealed("22", inner(1, 262145, 0, 1));
            resealed("23", inner(3, 0, 0, 1));
            resealed("24", inner(0, 0, 2, 65536));
            resealed("25", with(split_key, 65537, "2"));
            resealed("26", inner(0, 0, 0, 0));
            resealed("27", with(inner(0, 0, 0, 1), 22, QByteArray(8, '\xff')));
            resealed("28", inner_b().chopped(1));
            resealed("29", inner_b() + 'd');
            add("30", {b, "Synthetic account codes, one per line\n" + QByteArray(31, '0')},
                bad_key);
            add("31", {b, key_file() + '0'}, bad_key);
            add("34", {b, key_file(), 0000}, bad_key);
            add("35", {b, key_file(), 0644}, bad_key);
            add("39", {b, with(key_file(), 4, "\2")}, bad_key);
            add("40", {b, key_file().first(68)}, bad_key);
            add("41", {largest_file}, contents, {QByteArray(262144, 'c'), {}, "d"});
            add("42", {largest_file, key_file(), 0600, 0000}, bad_archive);
        });
    }
    void files() {
        QFETCH(Given, given);
        QFETCH(Expected, expected);
        QFETCH(QByteArrayList, sections);
        row([&] {
            const Files files(given, sections.isEmpty() ? expected : complete);
            files.check(expected);
            if (!sections.isEmpty())
                gives(files, sections);
        });
    }

    void r01_commands_together_and_no_installation() {
        row([] {
            Rig r;
            require(r.launch().status == Status::ready, "The server starts on a new store");
            r.stop();
            const auto owner = r.dir.filePath("owner"), backups = r.dir.filePath("backups");
            require(::mkdir(QFile::encodeName(owner).constData(), 0700) == 0, "A private folder");
            const auto ok = [&](const QStringList &arguments) {
                const auto ran = run(arguments, owner);
                require(ran.code == 0, "Each earlier command succeeds");
                return ran.out;
            };
            const auto text = QString::fromLatin1(ok({"make-backup-key"})).section(' ', -1);
            ok({"set-backup-key", "--configuration", r.file, text.trimmed()});
            ok({"make-backup", "--configuration", r.file, "--database", r.db});
            const auto names = QDir(backups).entryList({"*.sbke"}, QDir::Files);
            require(names.size() == 1, "Exactly one archive");
            Files({content(backups + '/' + names[0]), content(owner + "/backup-recovery.key")})
                .check(complete);
        });
    }
    void r32_relative_paths_and_links() {
        row([] {
            for (const auto &[bytes, expected] :
                 {std::pair{archive_b(), contents}, std::pair{fresh().archive, complete}}) {
                const Files files({bytes});
                files.check(expected, {QFileInfo(files.archive).fileName(), "--recovery-key",
                                       "./backup-recovery.key"});
                const auto archive = files.dir.filePath("archive"), key = files.dir.filePath("key");
                require(QFile::link(files.archive, archive) && QFile::link(files.key, key),
                        "Links to both files");
                files.check(expected, {archive, "--recovery-key", key});
            }
        });
    }
    void r33_pipe_without_a_writer() {
        row([] {
            const Files files({});
            require(QFile::remove(files.archive) &&
                        ::mkfifo(QFile::encodeName(files.archive).constData(), 0600) == 0,
                    "A pipe");
            files.check(bad_archive);
        });
    }
    void r36_option_of_Qt() {
        row([] {
            const Files files({archive_b()});
            files.check(usage,
                        {files.archive, "--recovery-key", files.key, "-qmljsdebugger=port:1"});
        });
    }
    void r37_no_protected_memory() {
        row([] {
            const auto no_lock = [] {
                const rlimit none{0, 0};
                rlimit now{1, 1};
                if (setrlimit(RLIMIT_MEMLOCK, &none) != 0 || getrlimit(RLIMIT_MEMLOCK, &now) != 0 ||
                    now.rlim_cur != 0 || now.rlim_max != 0 || mlock(&now, sizeof now) == 0)
                    _exit(126); // This process may lock memory without a limit.
            };
            Files({archive_b()}).check(no_crypto, How{.child = no_lock});
        });
    }
    void r38_output_into_the_key() {
        row([] {
            for (const auto &[bytes, expected] :
                 {std::pair{archive_b(), contents}, std::pair{fresh().archive, not_shown}}) {
                const Files files({bytes});
                files.check(expected, How{.append_to = files.key});
            }
        });
    }
    void r43_wrong_arguments_and_errors_into_the_key() {
        row([] {
            const Files files({archive_b()});
            const auto name = files.dir.filePath("second-name");
            second_name(files.key, name);
            files.check({1, {}, {}}, {files.archive, "--recovery-key", files.key, "--extra"},
                        How{.errors_to = name});
        });
    }
    void r44_key_out_of_reach_and_errors_into_the_key() {
        row([] {
            const Files files({archive_b()});
            const auto closed = files.dir.filePath("closed"), key = closed + "/key";
            require(QDir().mkdir(closed), "A folder for the key");
            set_mode(closed, 0700);
            second_name(files.key, key);
            const auto close = [folder = QFile::encodeName(closed), path = QFile::encodeName(key)] {
                if (::chmod(folder.constData(), 0) != 0 || ::access(path.constData(), F_OK) == 0)
                    _exit(126); // This user can search every folder.
            };
            files.check({1, {}, {}}, {files.archive, "--recovery-key", key},
                        How{.child = close, .errors_to = files.key, .after = [closed] {
                                set_mode(closed, 0700);
                            }});
        });
    }
    void r45_archive_changed_during_the_check() {
        row([] { changed_during_the_check(&Files::archive, BackupReadStatus::archive_file); });
    }
    void r46_key_changed_during_the_check() {
        row([] { changed_during_the_check(&Files::key, BackupReadStatus::key_file); });
    }
    void r47_missing_archive_and_errors_into_a_log() {
        row([] {
            const Files files({archive_b()});
            const auto log = files.dir.filePath("log");
            Rig::write(log, {});
            const auto ran = run(
                {"check-backup", files.dir.filePath("missing.sbke"), "--recovery-key", files.key},
                files.dir.path(), How{.errors_to = log});
            require(ran.code == 1 && ran.out.isEmpty(), "Exit 1 without a result");
            require(content(log) == bad_archive.err, "The log has exactly the agreed line");
        });
    }
    void r48_who_may_own_the_key_file() {
        row([] {
            const struct {
                const char *name;
                mode_t mode;
                uid_t owner;
                bool refused;
            } lines[]{{"own", S_IFREG | 0600, 1000, false},
                      {"other account", S_IFREG | 0600, 1001, true},
                      {"administrator", S_IFREG | 0600, 0, true},
                      {"group may read", S_IFREG | 0640, 1000, true},
                      {"pipe", S_IFIFO | 0600, 1000, true}};
            QStringList wrong;
            for (const auto &line : lines) {
                struct stat info{};
                info.st_mode = line.mode;
                info.st_uid = line.owner;
                if (key_file_refused(info, 1000) != line.refused)
                    wrong << line.name;
            }
            require(wrong.isEmpty(), "Wrong for: " + wrong.join(", "));
        });
    }

    // #1871: the examples table of the database inside.
    void r49_started_with_credentials_in_little_protected_memory() {
        row([] {
            const auto &b = started();
            require(rows(b.image,
                         "SELECT generation,revision,(SELECT count(*) FROM "
                         "subathon_provider_credentials) FROM subathon_clock_checkpoint") ==
                        SqlRows{{1, 1, 2}},
                    "The first write at Start and two credentials");
            const Files files({b.archive});
            files.check(complete, How{.child = limited(RLIMIT_MEMLOCK, 262144)});
            QList<Step> seen;
            QByteArray folder;
            bool safe = false, gone = false;
            files.check(complete, How{.at = [&](Step step, const std::string &image) {
                            seen << step;
                            if (step == Step::wrote) {
                                const auto path = QByteArray::fromStdString(image);
                                folder = path.first(path.lastIndexOf('/'));
                                struct stat file{}, above{};
                                safe = ::lstat(path.constData(), &file) == 0 &&
                                       ::lstat(folder.constData(), &above) == 0 &&
                                       file.st_mode == (S_IFREG | 0600) &&
                                       above.st_mode == (S_IFDIR | 0700) &&
                                       file.st_uid == ::geteuid() && above.st_uid == ::geteuid() &&
                                       folder.startsWith(QFile::encodeName(QDir::tempPath()) +
                                                         "/subathon-check-");
                            } else if (step == Step::inspect) {
                                struct stat above{};
                                gone = ::lstat(folder.constData(), &above) != 0 && errno == ENOENT;
                            }
                        }});
            require(seen == (QList{Step::wrote, Step::open, Step::inspect}),
                    "One copy, one open, then one check");
            require(safe && gone, "A private copy that is gone before the check starts");
        });
    }
    void r50_saved_timer_before_start() {
        row([] {
            const auto a = real(false, [](Rig &r) {
                api009a_seed::commit(r.db, [](const SqliteWorkSession &session) {
                    (void)session.execute({newest_timer, {}});
                });
            });
            require(rows(a.image, "SELECT (SELECT count(*) FROM subathon_app_head),(SELECT "
                                  "count(*) FROM subathon_clock_checkpoint)," +
                                      section_count("timer")) == SqlRows{{0, 0, 1}},
                    "A saved timer without a state or a clock");
            Files({a.archive}).check(complete);
        });
    }
    void r51_extra_index() {
        row([] {
            auto a = fresh();
            change(a, {"CREATE INDEX extra ON subathon_account_installation(revision_ref)"},
                   "EXISTS(SELECT 1 FROM sqlite_schema WHERE type='index' AND name='extra')");
            refused_inside(a);
        });
    }
    void r52_broken_constraint() {
        row([] {
            auto a = fresh();
            change(a, {"INSERT INTO subathon_retained_configurations VALUES(X'',X'01')"},
                   "EXISTS(SELECT 1 FROM subathon_retained_configurations WHERE reference=X'')",
                   "CHECK constraint failed in subathon_retained_configurations");
            refused_inside(a);
        });
    }
    void r53_account_without_its_installation() {
        row([] {
            auto a = fresh();
            change(a, {"INSERT INTO subathon_accounts VALUES(X'4A',X'41',1,X'45',X'52')"},
                   "EXISTS(SELECT 1 FROM subathon_accounts WHERE installation_ref=X'4A')", "ok",
                   {{"subathon_accounts", 1, "subathon_account_installation", 0}});
            refused_inside(a);
        });
    }
    void r54_session_reference_too_long() {
        row([] {
            auto a = fresh();
            change(a, {"UPDATE subathon_account_installation SET session_epoch_ref=zeroblob(4097)"},
                   "EXISTS(SELECT 1 FROM subathon_account_installation WHERE "
                   "session_epoch_ref=zeroblob(4097))");
            refused_inside(a);
        });
    }
    void r55_configuration_is_no_JSON() {
        row([] {
            auto a = fresh();
            require(a.file.startsWith('{'), "The file before the change");
            a.file[0] = '!';
            refused_inside(a);
        });
    }
    void r56_saved_timer_is_not_the_bound_one() {
        row([] {
            auto b = started();
            change(b, {newest_timer}, section_count("timer"));
            refused_inside(b);
        });
    }
    void r57_rules_differ_from_the_file() {
        row([] {
            auto b = started();
            change(b, {"UPDATE subathon_retained_configurations SET document=X'01'" + in_rules},
                   "(SELECT document=X'01' FROM subathon_retained_configurations" + in_rules + ')');
            refused_inside(b);
        });
    }
    void r58_number_of_balances() {
        row([] {
            auto b = started();
            change(b, {"UPDATE subathon_app_states SET balance_count=balance_count+1" + in_state},
                   "(SELECT balance_count-(SELECT count(*) FROM subathon_app_balances" + in_state +
                       ") FROM subathon_app_states" + in_state + ')');
            refused_inside(b);
        });
    }
    void r59_unreadable_state() {
        row([] {
            auto b = started();
            change(b, {"UPDATE subathon_app_states SET document=X'01'" + in_state},
                   "(SELECT document=X'01' FROM subathon_app_states" + in_state + ')');
            refused_inside(b);
        });
    }
    void r60_unreadable_clock() {
        row([] {
            auto b = started();
            change(b, {"UPDATE subathon_clock_checkpoint SET document=X'01'"},
                   "(SELECT document=X'01' FROM subathon_clock_checkpoint)");
            refused_inside(b);
        });
    }
    void r61_one_extra_millisecond() {
        row([] {
            auto b = started();
            change(b, {"UPDATE subathon_clock_checkpoint SET main_ms=main_ms+1"},
                   "(SELECT main_ms=3600001 FROM subathon_clock_checkpoint)");
            refused_inside(b);
        });
    }
    void r62_wrong_credential_key() {
        row([] {
            auto b = started();
            require(b.key.size() == 52 && b.key.endsWith('k'), "The key before the change");
            b.key[51] = 'k' ^ 1;
            refused_inside(b);
        });
    }
    void r63_missing_credential_key() {
        row([] {
            auto b = started();
            b.key.clear();
            refused_inside(b);
        });
    }
    void r64_missing_configuration_file() {
        row([] {
            const auto a = real(false, [](Rig &r) {
                require(QFile::remove(r.file), "The configuration file is gone");
            });
            const Files files({a.archive});
            const Expected expected{2, incomplete + no_configuration, {}};
            files.check(expected);
            Steps steps;
            files.check(expected, steps.how);
            require(!steps.seen.contains(Step::open) && !steps.seen.contains(Step::inspect),
                    "Nothing inside is opened");
        });
    }
    void r65_other_recovery_key() {
        row([] {
            const auto two = pair_from(2);
            const Files files({started().archive, key_file(two, two)});
            files.check(other_key);
            Steps steps;
            files.check(other_key, steps.how);
            require(steps.seen.isEmpty(), "No copy is made");
        });
    }
    void r66_damaged_end() {
        row([] {
            auto archive = started().archive;
            archive.back() = char(archive.back() ^ 1);
            const Files files({archive});
            files.check(damaged);
            Steps steps;
            files.check(damaged, steps.how);
            require(steps.seen == QList{Step::wrote}, "A copy is made and never opened");
        });
    }
    // The last two versions of format 1, the last one first.
    void r67_one_version_older() {
        row([] {
            for (const int at : {38, 37}) {
                auto a = fresh();
                older(a, at);
                refused_inside(a, version);
            }
        });
    }
    void r68_newer_version() {
        row([] {
            auto a = fresh();
            newer(a);
            refused_inside(a, version);
        });
    }
    void r69_interrupted_copy() {
        row([] {
            const Files files({started().archive});
            for (const int signal : {SIGTERM, SIGHUP}) {
                struct sigaction before{}, standard{}, after{};
                sigset_t only, mask;
                standard.sa_handler = SIG_DFL;
                sigemptyset(&only);
                sigaddset(&only, signal);
                require(::sigaction(signal, &standard, &before) == 0 &&
                            pthread_sigmask(SIG_UNBLOCK, &only, &mask) == 0,
                        "The signal has its standard effect");
                const auto restore = qScopeGuard([&] {
                    pthread_sigmask(SIG_SETMASK, &mask, nullptr);
                    ::sigaction(signal, &before, nullptr);
                });
                QList<Step> seen;
                files.check(interrupted, How{.at = [&](Step step, const std::string &) {
                                seen << step;
                                if (step == Step::wrote)
                                    ::raise(signal);
                            }});
                require(seen == QList{Step::wrote}, "A copy is made and never opened");
                require(::sigaction(signal, nullptr, &after) == 0 && after.sa_handler == SIG_DFL,
                        "The signal has its earlier effect again");
            }
        });
    }
    void r70_disk_full() {
        row([] {
            require(started().image.size() > 4096, "The copy does not fit");
            Files({started().archive}).check(no_copy, How{.child = limited(RLIMIT_FSIZE, 4096)});
        });
    }
    void r71_bound_file_before_start() {
        row([] {
            auto a = fresh();
            a.file.clear();
            a.mode = 0;
            refused_inside(a);
        });
    }
    void r72_invalid_saved_rules() {
        row([] {
            auto a = fresh();
            change(a,
                   {"INSERT INTO subathon_setup_sections VALUES(X'49','rules',1,'{}',X'41',500)"},
                   section_count("rules", "document='{}'"));
            refused_inside(a);
        });
    }
    void r73_only_the_second_credential() {
        row([] {
            auto b = started();
            const auto stored = rows(b.image, "SELECT scope,record FROM "
                                              "subathon_provider_credentials ORDER BY scope");
            require(stored.size() == 2, "Two credentials");
            auto record = stored[1][1].toByteArray();
            record.back() = char(record.back() ^ 1);
            const auto where = " WHERE scope=" + hex(stored[1][0].toByteArray());
            change(b, {"UPDATE subathon_provider_credentials SET record=" + hex(record) + where},
                   "(SELECT record=" + hex(record) + " FROM subathon_provider_credentials" + where +
                       ')');
            refused_inside(b);
        });
    }
    void r74_clock_of_another_installation() {
        row([] {
            auto b = started();
            auto slot = sd::decode_keyed_slot(
                rows(b.image, "SELECT document FROM subathon_clock_checkpoint")[0][0]
                    .toByteArray());
            require(slot && slot->installation == "I", "The clock before the change");
            slot->installation = "J";
            const auto document = hex(sd::encode_keyed_slot(*slot));
            change(b, {"UPDATE subathon_clock_checkpoint SET document=" + document},
                   "(SELECT document=" + document + " FROM subathon_clock_checkpoint)");
            refused_inside(b);
        });
    }
    void r75_heartbeat_after_start() {
        row([] {
            const auto a = real(false, [](Rig &r) {
                const auto settings = resolved(decode_server_file(r.bytes));
                api009a_seed::started(r.db, settings, 1000);
                const auto token = r.inspect("SELECT token FROM subathon_app_head")[0][0];
                SqliteWriter writer;
                require(writer.open(r.db) == StorageError::none, "The stopped store");
                auto done = std::make_shared<std::optional<sd::LiveOutcome>>();
                require(sd::LiveClockStore::checkpoint(
                            writer,
                            {{token.toByteArray().toStdString(), 1},
                             {settings.configuration_ref, settings.timer.config},
                             {"seed-heartbeat", "seed-lineage", 6000, 5000}},
                            [done](auto result) { *done = std::move(result); }) ==
                                StorageError::none &&
                            QTest::qWaitFor([done] { return done->has_value(); }, 10000) &&
                            (**done).transaction == Tx::committed &&
                            (**done).write == sd::LiveWrite::heartbeat,
                        "A heartbeat is saved");
            });
            require(rows(a.image, "SELECT generation,revision,main_ms,grace_ms FROM "
                                  "subathon_clock_checkpoint") == SqlRows{{2, 1, 3595000, 120000}},
                    "The backup has the heartbeat");
            Files({a.archive}).check(complete);
        });
    }
    void r76_clock_waits_for_review() {
        row([] {
            const auto a = real(false, [](Rig &r) {
                const auto settings = resolved(decode_server_file(r.bytes));
                api009a_seed::started(r.db, settings, 1000);
                api009a_seed::pending_pair(r.db,
                                           {core::TimerLifecycle::Active,
                                            core::CountdownPhase::Main, 3600000, 120000, false},
                                           settings.timer.config, 0);
            });
            require(rows(a.image,
                         "SELECT generation,revision,pending_revision,pending_ordinal,main_ms,"
                         "grace_ms FROM subathon_clock_checkpoint") ==
                        SqlRows{{3, 3, 2, 1, 3600000, 120000}},
                    "The backup has the pending pair");
            Files({a.archive}).check(complete);
        });
    }
    // Someone else's file in the temporary folder, so the folder cannot be removed. Missing rights
    // would not stop the administrator account.
    void r77_temporary_folder_stays() {
        row([] {
            const Files files({started().archive});
            QByteArray image, foreign;
            QList<Step> seen;
            const auto clean = qScopeGuard([&] {
                ::unlink(foreign.constData());
                ::unlink(image.constData());
                ::rmdir(image.first(std::max<qsizetype>(0, image.lastIndexOf('/'))).constData());
            });
            auto entries = state();
            const auto ran =
                observed({"check-backup", files.archive, "--recovery-key", files.key},
                         How{.at = [&](Step step, const std::string &path) {
                             seen << step;
                             if (step == Step::open) {
                                 image = QByteArray::fromStdString(path);
                                 foreign = image.first(image.lastIndexOf('/')) + "/foreign";
                                 Rig::write(QFile::decodeName(foreign), "someone else's file");
                             }
                         }});
            const auto name = QFile::decodeName(foreign);
            entries[QFileInfo(name).path()] = "40700 ";
            entries[name] = QByteArray::number(mode_of(name), 8) + " someone else's file";
            require(state() == entries, "Only the folder with the foreign file is new");
            require(ran.code == copy_remains.code,
                    QString("Expected exit %1, got exit %2").arg(copy_remains.code).arg(ran.code));
            require(ran.out.isEmpty() && ran.err == copy_remains.err, "Exactly the agreed text");
            require(seen == (QList{Step::wrote, Step::open}), "The database is never checked");
            require(content(QFile::decodeName(foreign)) == "someone else's file",
                    "The command removes only its own files");
        });
    }

    // After the review: the server itself refuses each of these stores later.
    void r78_score_differs_from_the_state_document() {
        row([] {
            auto a = real(false, [](Rig &r) {
                api009a_seed::started(r.db, resolved(decode_server_file(r.bytes)), 1000);
            });
            require(rows(a.image, "SELECT balance_kind,units FROM subathon_app_balances" +
                                      in_state) == SqlRows{{2, 0}},
                    "One score before the change");
            change(a, {"UPDATE subathon_app_balances SET units=1" + in_state},
                   "(SELECT units=1 FROM subathon_app_balances" + in_state + ')');
            refused_inside(a);
        });
    }
    void r79_root_of_another_installation() {
        row([] {
            auto b = started();
            change(b, {"UPDATE subathon_clock_evidence SET installation_ref=X'4A'" + in_root},
                   "(SELECT installation_ref=X'4A' FROM subathon_clock_evidence" + in_root + ')');
            refused_inside(b);
        });
    }
    void r80_root_document_names_another_operation() {
        row([] {
            auto b = started();
            const auto root = rows(b.image, "SELECT operation_scope,operation_ref,document FROM "
                                            "subathon_clock_evidence" +
                                                in_root)[0];
            const auto operation = root[1].toByteArray();
            auto document = root[2].toByteArray();
            // Tag, length and tag, then both references with their lengths.
            const auto at = 1 + 4 + 1 + 4 + root[0].toByteArray().size() + 4;
            require(!operation.isEmpty() && document.mid(at, operation.size()) == operation,
                    "The document names the operation of its row");
            document[at] = char(document[at] ^ 1);
            change(b, {"UPDATE subathon_clock_evidence SET document=" + hex(document) + in_root},
                   "(SELECT document=" + hex(document) + " FROM subathon_clock_evidence" + in_root +
                       ')');
            refused_inside(b);
        });
    }
    // --installation takes no value that looks like an option.
    void r81_installation_that_nobody_can_select() {
        row([] {
            auto a = fresh();
            change(a, {"UPDATE subathon_account_installation SET installation_ref=" + hex("--I")},
                   "(SELECT installation_ref=" + hex("--I") +
                       " FROM subathon_account_installation)");
            refused_inside(a);
        });
    }
    void r82_saved_streamelements() {
        row([] {
            auto a = real(false, [](Rig &r) {
                api009a_seed::commit(r.db, [](const SqliteWorkSession &session) {
                    (void)session.execute(
                        {R"(INSERT INTO main.subathon_setup_sections VALUES(X'49','streamelements',)"
                         R"(1,'{"channel_id":"room-1","settlement_policy":)"
                         R"("accept_provider_settlement"}',X'41',500))",
                         {}});
                });
            });
            Files({a.archive}).check(complete);
            change(a, {"UPDATE subathon_setup_sections SET document='{}'"},
                   section_count("streamelements", "document='{}'"));
            refused_inside(a);
        });
    }
    void r83_temporary_folder_that_others_can_change() {
        row([] {
            const Files files({fresh().archive});
            const auto shared = files.dir.filePath("shared");
            require(QDir().mkdir(shared), "A folder for the copy");
            set_mode(shared, 0770);
            require(mode_of(shared) == (S_IFDIR | 0770), "The group may write, without sticky");
            files.check(no_copy, How{.temporary = shared});
        });
    }
    void r84_image_marked_for_WAL() {
        row([] {
            auto a = fresh();
            require(a.image.sliced(18, 2) == "\1\1", "The image before the change");
            a.image.replace(18, 2, "\2\2");
            refused_inside(a);
        });
    }
    // Only a restore needs an owner and an allocator that agrees with the receipts (#326).
    void r85_readable_but_not_restorable() {
        row([] {
            auto a = fresh();
            allocator_disagrees(a);
            Files({a.sealed()}).check(complete);
        });
    }
};
} // namespace

// For restore_tests.cpp (#326): a started backup for pair 1 with the change of row 52, 63, 67, 84
// or 85 after its export. The reader opens it as complete. 64 has no key and names one credential
// that does not open. Every call has the same `before`. 38 is the last version of format 1, 68 row
// 68.
QByteArray changed_backup(int row, const std::function<void(Rig &)> &before) {
    static const auto made = real(true, before);
    auto b = made;
    if (row == 52)
        change(b, {"INSERT INTO subathon_retained_configurations VALUES(X'',X'01')"},
               "EXISTS(SELECT 1 FROM subathon_retained_configurations WHERE reference=X'')",
               "CHECK constraint failed in subathon_retained_configurations");
    else if (row == 67 || row == 38)
        older(b, row == 67 ? 37 : 38);
    else if (row == 68)
        newer(b);
    else if (row == 84)
        b.image.replace(18, 2, "\2\2");
    else if (row == 85)
        allocator_disagrees(b);
    else
        b.key.clear();
    if (row == 64)
        return b.sealed(1);
    gives(Files({b.sealed()}), {b.file, b.key, b.image});
    return b.sealed();
}

int run_backup_check_tests(int argc, char **argv) {
    BackupCheckTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "backup_check_tests.moc"
