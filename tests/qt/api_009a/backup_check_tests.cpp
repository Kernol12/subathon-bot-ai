// SPDX-License-Identifier: GPL-3.0-or-later
// The console command check-backup (#1850). Every row runs the built program. The archives are
// built here from the contracts in backup_make.hpp and backup_envelope.hpp and sealed with #1593
// for synthetic pairs. Only row 01 uses make-backup. No row prints a path, a key or stored bytes.
#include "../support/credential_key_fixture.hpp"
#include "backup_envelope.hpp"
#include "fixture.hpp"

#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <QtEndian>
#include <sodium.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>

using namespace api_009a;
namespace backup = subathon::server::detail::backup;
namespace keys = credential_test_support;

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
};
Run run(const QStringList &arguments, const QString &working, const How &how = {}) {
    QProcess process;
    process.setWorkingDirectory(working);
    if (how.child)
        process.setChildProcessModifier(how.child);
    if (!how.append_to.isEmpty())
        process.setStandardOutputFile(how.append_to, QIODevice::Append);
    process.start(SUBATHON_SERVER_PROGRAM, arguments, QIODevice::ReadOnly);
    if (!process.waitForFinished(60000) || process.exitStatus() != QProcess::NormalExit)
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
const Expected complete{0, opens, {}};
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
        const auto add = [](const char *id, const Given &given, const Expected &expected) {
            QTest::newRow(id) << given << expected;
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
            add("02", {a}, complete);
            add("03", {b}, complete);
            add("04", {seal(inner(2, 0, 0, 4096), 4310)}, {2, incomplete + no_configuration, {}});
            resealed("05", inner(0, 0, 1, 65536, 1), {2, incomplete + one_credential, {}});
            resealed("06", inner(2, 0, 0, 4096, 1),
                     {2, incomplete + no_configuration + one_credential, {}});
            add("07", {seal(split_key, 65788), key_file(), 0400}, complete);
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
            add("41", {largest_file}, complete);
            add("42", {largest_file, key_file(), 0600, 0000}, bad_archive);
        });
    }
    void files() {
        QFETCH(Given, given);
        QFETCH(Expected, expected);
        row([&] { Files(given, expected).check(expected); });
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
            const Files files({archive_b()});
            files.check(complete, {QFileInfo(files.archive).fileName(), "--recovery-key",
                                   "./backup-recovery.key"});
            const auto archive = files.dir.filePath("archive"), key = files.dir.filePath("key");
            require(QFile::link(files.archive, archive) && QFile::link(files.key, key),
                    "Links to both files");
            files.check(complete, {archive, "--recovery-key", key});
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
            const Files files({archive_b()});
            files.check(not_shown, How{.append_to = files.key});
        });
    }
};
} // namespace

int run_backup_check_tests(int argc, char **argv) {
    BackupCheckTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "backup_check_tests.moc"
