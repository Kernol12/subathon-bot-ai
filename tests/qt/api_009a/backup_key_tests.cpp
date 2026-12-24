// SPDX-License-Identifier: GPL-3.0-or-later
// The console command make-backup-key (#1609). Slots carry the row letters of the examples table.
// Most rows run the built program. Faults that need a chosen moment use the testing overload.
// Files are read with the literal offsets of the contract, Qt's SHA-256 and libsodium directly.
// Checks on keys and output give a fixed text, so a failure never prints them.
#include "../../support/credential_native_controls.hpp"
#include "program/backup_key.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sodium.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace native = credential_native;
namespace seam = subathon::server::program::testing;
using Step = seam::BackupKeyStep;
using Reply = seam::BackupKeyFault;

namespace {
constexpr auto key_name = "backup-recovery.key";
constexpr int file_size = 69;
const QByteArray fine; // What the checks below return when nothing is wrong.
const QByteArray usage = "Run subathon-server make-backup-key with no other arguments.\n";
const QByteArray wrong_folder =
    "Use a folder of your own that nobody else can write to, on a Linux file system, and do not "
    "run as root.\n";
const QByteArray exists = "backup-recovery.key already exists. Nothing was replaced.\n";
const QByteArray no_key = "Could not create a secure backup key.\n";
const QByteArray disk_full = "The disk is full. No key was saved.\n";
const QByteArray not_saved = "Could not save the backup key.\n";
const QByteArray leftover = "A temporary key file may remain. Keep this folder private.\n";
const QByteArray uncertain =
    "Could not confirm the save. Keep backup-recovery.key and check it before use.\n";
const QByteArray not_shown = "The key was saved. Could not show its public key.\n";

QByteArray at(const QString &folder, const QString &name) {
    return QFile::encodeName(folder + '/' + name);
}
struct stat info_of(const QByteArray &path) {
    struct stat info{};
    if (lstat(path.constData(), &info) != 0)
        info = {};
    return info;
}
QByteArray content(const QByteArray &path) {
    QFile file(QFile::decodeName(path));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
bool put(const QByteArray &path, const QByteArray &bytes) {
    QFile file(QFile::decodeName(path));
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
           file.write(bytes) == bytes.size();
}
QStringList names(const QString &folder) {
    const auto all = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    auto list = QDir(folder).entryList(all);
    list.sort();
    return list;
}
// One item for each entry: its name, all of its metadata but the access time, and its content.
QByteArrayList state(const QString &folder) {
    QByteArrayList list;
    for (const auto &name : names(folder)) {
        const auto path = at(folder, name);
        auto info = info_of(path);
        info.st_atim = {};
        list << path + QByteArray(reinterpret_cast<const char *>(&info), sizeof info) +
                    (S_ISREG(info.st_mode) ? content(path) : QByteArray());
    }
    return list;
}

struct Run {
    int code = -1; // -1: it did not start, end in time or exit normally.
    QByteArray out, err;
    int signal = 0; // The signal that ended it.
};
// `child` runs in the new process just before the program starts.
Run program(const QString &folder, const QStringList &more = {},
            const std::function<void()> &child = {}) {
    QProcess process;
    process.setWorkingDirectory(folder);
    if (child)
        process.setChildProcessModifier(child);
    process.start(SUBATHON_SERVER_PROGRAM, QStringList{"make-backup-key"} + more,
                  QIODevice::ReadOnly);
    if (!process.waitForFinished(20000))
        return {};
    if (process.exitStatus() != QProcess::NormalExit)
        return {-1, {}, {}, process.exitCode()};
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}

struct Direct : Run {
    std::vector<Step> steps; // Repeated writes count once.
    int writes = 0;
    QString scratch;
    native::Observation memory;
};
using Before = std::function<Reply(Step, const QString &scratch)>;
Direct direct(const QString &folder, const Before &before = {}, uid_t real = getuid(),
              uid_t effective = geteuid(), native::Fault fault = native::Fault::none) {
    Direct run;
    const auto previous = QDir::currentPath();
    const int out = memfd_create("out", MFD_CLOEXEC), err = memfd_create("err", MFD_CLOEXEC);
    if (out < 0 || err < 0 || !QDir::setCurrent(folder))
        return run;
    const auto note = [&](Step step, const std::string &scratch) {
        run.scratch = QString::fromStdString(scratch);
        run.writes += step == Step::write;
        if (run.steps.empty() || run.steps.back() != step)
            run.steps.push_back(step);
        return before ? before(step, run.scratch) : Reply{};
    };
    {
        const native::Controls controls(fault, file_size);
        run.code = seam::run_backup_key(2, {real, effective, out, err, note});
        run.memory = controls.observation();
    }
    QDir::setCurrent(previous);
    for (auto [fd, bytes] : {std::pair{out, &run.out}, {err, &run.err}}) {
        bytes->resize(4096);
        bytes->truncate(std::max<ssize_t>(pread(fd, bytes->data(), 4096, 0), 0));
        close(fd);
    }
    return run;
}
Before fail_at(Step failing, Reply reply) {
    return [=](Step step, const QString &) { return step == failing ? reply : Reply{}; };
}
// The steps up to and including `last`, then the cleanup if the new file exists.
std::vector<Step> steps_until(Step last) {
    std::vector<Step> steps;
    for (int step = 0; step <= int(last); ++step)
        steps.push_back(Step(step));
    if (last > Step::create && last < Step::sync_folder)
        steps.push_back(Step::remove_scratch);
    return steps;
}

const unsigned char *raw(const QByteArray &bytes) {
    return reinterpret_cast<const unsigned char *>(bytes.constData());
}
unsigned char *raw(QByteArray &bytes) { return reinterpret_cast<unsigned char *>(bytes.data()); }
QByteArray public_key(const QString &folder) { return content(at(folder, key_name)).mid(5, 32); }
QByteArray secret_key(const QString &folder) { return content(at(folder, key_name)).mid(37, 32); }

QByteArray wrong_exit(const Run &run, int expected) {
    return run.code == expected ? fine : "Exit code " + QByteArray::number(run.code);
}
// `left` names every entry that the refused command may leave in the folder.
QByteArray refusal(const Run &run, const QByteArray &text, const QString &folder,
                   const QStringList &left = {}) {
    if (run.code != 1)
        return wrong_exit(run, 1);
    if (!run.out.isEmpty() || run.err != text)
        return "The output is not the one agreed line";
    return names(folder) == left ? fine : "The folder has other entries";
}
// `others` are the entries besides the recovery file. All of them sort before it.
QByteArray saved_file(const QString &folder, const QStringList &others = {}) {
    if (names(folder) != others + QStringList{key_name})
        return "The folder has other entries";
    const auto path = at(folder, key_name);
    const auto info = info_of(path);
    if (!S_ISREG(info.st_mode) || (info.st_mode & 07777) != 0600)
        return "The file is not a regular file with mode 0600";
    if (info.st_nlink != 1 || info.st_uid != geteuid() || info.st_size != file_size)
        return "The file has the wrong link count, owner or size";
    if (content(path).first(5) != QByteArray("SBKR\x01"))
        return "The mark or the version is wrong";
    const auto open_key = public_key(folder), secret = secret_key(folder);
    QByteArray derived(32, '\0');
    if (crypto_scalarmult_base(raw(derived), raw(secret)) != 0 || derived != open_key)
        return "The public key does not belong to the secret key";
    const QByteArray message = "synthetic content";
    QByteArray sealed(message.size() + 48, '\0'), opened(message.size(), '\0');
    if (crypto_box_seal(raw(sealed), raw(message), size_t(message.size()), raw(open_key)) != 0 ||
        crypto_box_seal_open(raw(opened), raw(sealed), size_t(sealed.size()), raw(open_key),
                             raw(secret)) != 0 ||
        opened != message)
        return "The pair does not open what was sealed to it";
    return fine;
}
QByteArray success(const Run &run, const QString &folder, const QStringList &others = {}) {
    if (run.code != 0)
        return wrong_exit(run, 0);
    if (const auto problem = saved_file(folder, others); !problem.isEmpty())
        return problem;
    const auto open_key = public_key(folder);
    const auto check = QCryptographicHash::hash(open_key, QCryptographicHash::Sha256).toHex();
    if (run.out != "Saved backup-recovery.key. Keep it private and save a copy offline.\n"
                   "Public key for the server: SBK1-" +
                       open_key.toHex() + '-' + check.first(8) + '\n')
        return "Standard output is not the two agreed lines";
    return run.err.isEmpty() ? fine : "Standard error is not empty";
}

// For a child: a write that extends a file beyond `most` bytes gets SIGXFSZ, which ends it.
void limit_files(rlim_t most) {
    const rlimit limit{most, most};
    setrlimit(RLIMIT_FSIZE, &limit);
    std::signal(SIGXFSZ, SIG_DFL);
}
// A descriptor for a child that nobody reads any more.
int broken_pipe() {
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0)
        return -1;
    close(ends[0]);
    return ends[1];
}

class BackupKeyTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { QVERIFY(native::prepare_sdk()); }

    void A_saves_one_key() {
        const QTemporaryDir dir;
        QCOMPARE(success(program(dir.path()), dir.path()), fine);
    }

    void B_new_key_each_time() {
        const QTemporaryDir one, two;
        const auto first = program(one.path()), second = program(two.path());
        QCOMPARE(success(first, one.path()), fine);
        QCOMPARE(success(second, two.path()), fine);
        const auto key = public_key(one.path()), other = public_key(two.path());
        QVERIFY(key != other && secret_key(one.path()) != secret_key(two.path()));
        QVERIFY(!first.out.contains(other.toHex()) && !second.out.contains(key.toHex()));
        const auto streams = first.out + first.err + second.out + second.err;
        for (const auto &secret : {secret_key(one.path()), secret_key(two.path())})
            QVERIFY(!streams.contains(secret) && !streams.toLower().contains(secret.toHex()) &&
                    !streams.contains(secret.toBase64()));
    }

    void C_other_arguments_data() {
        QTest::addColumn<QString>("argument");
        QTest::newRow("value") << "extra";
        QTest::newRow("empty") << "";
        QTest::newRow("path") << QDir::tempPath();
        QTest::newRow("Qt option") << "-qmljsdebugger=port:1";
    }
    void C_other_arguments() {
        QFETCH(QString, argument);
        const QTemporaryDir dir;
        QCOMPARE(refusal(program(dir.path(), {argument}), usage, dir.path()), fine);
    }

    void D_folder_mode_data() {
        QTest::addColumn<uint>("mode");
        QTest::addColumn<bool>("accepted");
        QTest::newRow("0700") << 0700U << true;
        QTest::newRow("0755") << 0755U << true;
        QTest::newRow("0775") << 0775U << false;
        QTest::newRow("0757") << 0757U << false;
    }
    void D_folder_mode() {
        QFETCH(uint, mode);
        QFETCH(bool, accepted);
        const QTemporaryDir dir;
        QCOMPARE(chmod(QFile::encodeName(dir.path()).constData(), mode), 0);
        const auto run = program(dir.path());
        QCOMPARE(accepted ? success(run, dir.path()) : refusal(run, wrong_folder, dir.path()),
                 fine);
    }

    void D_refuses_user_data() {
        QTest::addColumn<uint>("real");
        QTest::addColumn<uint>("effective");
        const uint user = geteuid();
        QTest::newRow("root") << 0U << 0U;
        QTest::newRow("other real user") << user + 1 << user;
        QTest::newRow("other effective user") << user << user + 1;
        QTest::newRow("folder of another user") << user + 1 << user + 1;
    }
    void D_refuses_user() {
        QFETCH(uint, real);
        QFETCH(uint, effective);
        const QTemporaryDir dir;
        const auto run = direct(dir.path(), {}, real, effective);
        QCOMPARE(refusal(run, wrong_folder, dir.path()), fine);
        QVERIFY(std::ranges::count(run.steps, Step::create) == 0);
    }

    // The file system gives the new file another mode, or refuses to set one.
    void D_refuses_file_system_data() {
        QTest::addColumn<int>("refusal_error");
        QTest::newRow("mode changed") << 0;
        QTest::newRow("mode refused") << EPERM;
    }
    void D_refuses_file_system() {
        QFETCH(int, refusal_error);
        const QTemporaryDir dir;
        bool empty = false;
        const auto run = direct(dir.path(), [&](Step step, const QString &scratch) {
            const auto path = at(dir.path(), scratch);
            const auto info = info_of(path);
            if (step == Step::secure) {
                empty = S_ISREG(info.st_mode) && info.st_size == 0;
                return Reply{refusal_error};
            }
            if (step == Step::inspect_scratch && !refusal_error)
                empty = empty && info.st_size == 0 && chmod(path.constData(), 0644) == 0;
            return Reply{};
        });
        QCOMPARE(refusal(run, wrong_folder, dir.path()), fine);
        QVERIFY(empty && run.writes == 0);
    }

    void E_never_replaces_data() {
        QTest::addColumn<QString>("kind");
        for (const auto kind :
             {"file", "empty file", "directory", "hard link", "dangling link", "named pipe"})
            QTest::newRow(kind) << kind;
    }
    void E_never_replaces() {
        QFETCH(QString, kind);
        const QTemporaryDir dir;
        const auto target = at(dir.path(), key_name), other = at(dir.path(), "a");
        bool made = false;
        if (kind == "file" || kind == "empty file")
            made = put(target, kind == "file" ? "older" : "");
        else if (kind == "directory")
            made = mkdir(target.constData(), 0700) == 0;
        else if (kind == "hard link")
            made = put(other, "older") && link(other.constData(), target.constData()) == 0;
        else if (kind == "dangling link")
            made = symlink("missing", target.constData()) == 0;
        else
            made = mkfifo(target.constData(), 0600) == 0;
        QVERIFY(made);
        const auto before = state(dir.path());
        const auto entries = names(dir.path());
        const int watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        const auto closed = qScopeGuard([watch] { close(watch); });
        QVERIFY(inotify_add_watch(watch, target.constData(), IN_ALL_EVENTS | IN_DONT_FOLLOW) >= 0);
        const auto run = program(dir.path());
        alignas(inotify_event) char event[4096];
        const bool touched = read(watch, event, sizeof event) >= 0;
        QCOMPARE(refusal(run, exists, dir.path(), entries), fine);
        QVERIFY2(!touched, "The command opened or changed the entry");
        QVERIFY(state(dir.path()) == before);
    }

    void E_second_run_refuses() {
        const QTemporaryDir dir;
        QCOMPARE(success(program(dir.path()), dir.path()), fine);
        const auto before = state(dir.path());
        QCOMPARE(refusal(program(dir.path()), exists, dir.path(), {key_name}), fine);
        QVERIFY(state(dir.path()) == before);
    }

    // The refusal would go into the key itself.
    void E_error_output_is_the_key_data() {
        QTest::addColumn<QString>("name");
        QTest::newRow("the key") << key_name;
        QTest::newRow("a second hard link") << "a";
    }
    void E_error_output_is_the_key() {
        QFETCH(QString, name);
        const QTemporaryDir dir;
        QCOMPARE(success(program(dir.path()), dir.path()), fine);
        const auto key = at(dir.path(), key_name), opened = at(dir.path(), name);
        QVERIFY(opened == key || link(key.constData(), opened.constData()) == 0);
        const auto bytes = content(key);
        const auto before = state(dir.path());
        const auto entries = names(dir.path());
        const int fd = open(opened.constData(), O_RDWR | O_CLOEXEC);
        QVERIFY(fd >= 0);
        const auto run = program(dir.path(), {}, [fd] { dup2(fd, STDERR_FILENO); });
        close(fd);
        QCOMPARE(refusal(run, {}, dir.path(), entries), fine);
        QVERIFY2(content(key) == bytes, "The bytes of the key changed");
        QVERIFY(state(dir.path()) == before);
    }

    void F_other_file_just_before_the_rename() {
        const QTemporaryDir dir;
        QByteArrayList other;
        const auto run = direct(dir.path(), [&](Step step, const QString &) {
            if (step == Step::rename && put(at(dir.path(), key_name), "other"))
                other = state(dir.path()).last(1);
            return Reply{};
        });
        QCOMPARE(refusal(run, exists, dir.path(), {key_name}), fine);
        QVERIFY(state(dir.path()) == other);
        QVERIFY(run.steps == steps_until(Step::rename));
    }

    void G_no_secure_key_data() {
        QTest::addColumn<int>("fault");
        QTest::addColumn<int>("failing");
        QTest::addColumn<QList<size_t>>("memory"); // Allocations, locks and releases.
        using native::Fault;
        QTest::newRow("readiness") << int(Fault::readiness) << -1 << QList<size_t>{0, 0, 0};
        QTest::newRow("allocation") << int(Fault::allocation) << -1 << QList<size_t>{1, 0, 0};
        QTest::newRow("lock") << int(Fault::lock) << -1 << QList<size_t>{1, 1, 1};
        QTest::newRow("key pair") << 0 << int(Step::generate) << QList<size_t>{1, 1, 1};
        QTest::newRow("hash") << 0 << int(Step::hash) << QList<size_t>{1, 1, 1};
    }
    void G_no_secure_key() {
        QFETCH(int, fault);
        QFETCH(int, failing);
        QFETCH(QList<size_t>, memory);
        const QTemporaryDir dir;
        const auto run = direct(dir.path(), fail_at(Step(failing), {EIO}), getuid(), geteuid(),
                                native::Fault(fault));
        QCOMPARE(refusal(run, no_key, dir.path()), fine);
        QVERIFY(std::ranges::count(run.steps, Step::create) == 0);
        const auto &seen = run.memory;
        QCOMPARE((QList<size_t>{seen.allocations, seen.locks, seen.releases}), memory);
    }

    void H_umask_data() {
        QTest::addColumn<uint>("mask");
        QTest::newRow("restrictive") << 0777U;
        QTest::newRow("open") << 0U;
    }
    void H_umask() {
        QFETCH(uint, mask);
        const QTemporaryDir dir;
        const auto run = program(dir.path(), {}, [mask] { umask(mask); });
        QCOMPARE(success(run, dir.path()), fine);
    }

    void H_write_loop_data() {
        QTest::addColumn<QList<int>>("plan"); // The most bytes of each write, 0 for EINTR.
        QTest::newRow("short") << QList<int>{1, 40};
        QTest::newRow("interrupted") << QList<int>{0, 0};
        QTest::newRow("both") << QList<int>{40, 0, 1};
    }
    void H_write_loop() {
        QFETCH(QList<int>, plan);
        const QTemporaryDir dir;
        const auto mask = umask(0);
        const auto restored = qScopeGuard([mask] { umask(mask); });
        qsizetype next = 0;
        bool as_agreed = true;
        const auto run = direct(dir.path(), [&](Step step, const QString &scratch) {
            if (step >= Step::secure && step <= Step::rename) {
                const auto info = info_of(at(dir.path(), scratch));
                const auto mode = info.st_mode & 07777;
                as_agreed = as_agreed && S_ISREG(info.st_mode) && (mode & ~0600U) == 0 &&
                            (step < Step::write || mode == 0600) &&
                            (step > Step::inspect_scratch || info.st_size == 0) &&
                            (step < Step::sync_file || info.st_size == file_size);
            }
            if (step != Step::write || next == plan.size())
                return Reply{};
            const int most = plan[next++];
            return most ? Reply{0, size_t(most)} : Reply{EINTR};
        });
        QCOMPARE(success(run, dir.path()), fine);
        QVERIFY(as_agreed);
        QCOMPARE(run.writes, int(plan.size()) + 1);
        QVERIFY(run.steps == steps_until(Step::sync_folder));
        QVERIFY(run.memory.locks == 1 && run.memory.releases == 1);
    }

    void H_scratch_name() {
        const QTemporaryDir one, two;
        const auto first = direct(one.path()), second = direct(two.path());
        QCOMPARE(success(first, one.path()), fine);
        QCOMPARE(success(second, two.path()), fine);
        for (const auto &name : {first.scratch, second.scratch})
            QVERIFY(name.startsWith(".backup-key-"));
        QVERIFY(first.scratch != second.scratch);
    }

    void I_disk_full_data() {
        failures();
        for (const auto &[name, step] : {std::pair{"create", Step::create},
                                         {"write", Step::write},
                                         {"file sync", Step::sync_file},
                                         {"close", Step::close},
                                         {"rename", Step::rename}}) {
            QTest::addRow("%s, no space", name) << int(step) << ENOSPC;
            QTest::addRow("%s, quota", name) << int(step) << EDQUOT;
        }
    }
    void I_disk_full() { fails_with(disk_full); }

    void J_not_saved_data() {
        failures();
        QTest::newRow("open folder") << int(Step::open_folder) << EACCES;
        QTest::newRow("inspect folder") << int(Step::inspect_folder) << EIO;
        QTest::newRow("inspect entry") << int(Step::inspect_target) << EACCES;
        QTest::newRow("create") << int(Step::create) << EACCES;
        QTest::newRow("set mode") << int(Step::secure) << EIO;
        QTest::newRow("inspect new file") << int(Step::inspect_scratch) << EIO;
        QTest::newRow("write") << int(Step::write) << EIO;
        QTest::newRow("write of nothing") << int(Step::write) << 0;
        QTest::newRow("file sync") << int(Step::sync_file) << EIO;
        QTest::newRow("close") << int(Step::close) << EIO;
        QTest::newRow("rename not supported") << int(Step::rename) << EINVAL;
        QTest::newRow("rename") << int(Step::rename) << EIO;
    }
    void J_not_saved() { fails_with(not_saved); }

    void J_name_taken() {
        const QTemporaryDir dir;
        QByteArrayList foreign;
        const auto run = direct(dir.path(), [&](Step step, const QString &scratch) {
            if (step == Step::create && put(at(dir.path(), scratch), "foreign"))
                foreign = state(dir.path());
            return Reply{};
        });
        QCOMPARE(refusal(run, not_saved, dir.path(), {run.scratch}), fine);
        QVERIFY(state(dir.path()) == foreign);
        QVERIFY(run.steps == steps_until(Step::create));
    }

    void J_second_link() {
        const QTemporaryDir dir;
        bool linked = false;
        const auto run = direct(dir.path(), [&](Step step, const QString &scratch) {
            if (step == Step::inspect_scratch)
                linked = link(at(dir.path(), scratch).constData(),
                              at(dir.path(), "other").constData()) == 0;
            return Reply{};
        });
        QCOMPARE(refusal(run, not_saved, dir.path(), {"other"}), fine);
        QVERIFY(linked && run.writes == 0);
    }

    // The limit cuts the first write, and the next one fails.
    void J_file_size_limit() {
        const QTemporaryDir dir;
        const auto run = program(dir.path(), {}, [] { limit_files(50); });
        QCOMPARE(run.signal, 0);
        QCOMPARE(refusal(run, not_saved, dir.path()), fine);
    }

    void K_cleanup_fails_data() {
        QTest::addColumn<int>("failing");
        QTest::newRow("after a part of the key") << int(Step::write);
        QTest::newRow("after the whole key") << int(Step::rename);
    }
    void K_cleanup_fails() {
        QFETCH(int, failing);
        const QTemporaryDir dir;
        bool started = false;
        const auto run = direct(dir.path(), [&](Step step, const QString &) {
            if (step == Step::write && !std::exchange(started, true))
                return Reply{0, 50};
            return step == Step(failing) || step == Step::remove_scratch ? Reply{EIO} : Reply{};
        });
        QCOMPARE(refusal(run, leftover, dir.path(), {run.scratch}), fine);
        QCOMPARE(info_of(at(dir.path(), run.scratch)).st_mode & 07777U, 0600U);
        const auto before = state(dir.path());
        QCOMPARE(success(program(dir.path()), dir.path(), {run.scratch}), fine);
        QVERIFY(state(dir.path()).first(1) == before);
    }

    // The name of the new file means another file by the time of the cleanup.
    void K_keeps_a_foreign_file() {
        const QTemporaryDir dir;
        const auto run = direct(dir.path(), [&](Step step, const QString &scratch) {
            const auto path = at(dir.path(), scratch), moved = at(dir.path(), "moved");
            const bool swapped = step == Step::close &&
                                 rename(path.constData(), moved.constData()) == 0 &&
                                 put(path, "foreign");
            return Reply{swapped ? EIO : 0};
        });
        QCOMPARE(refusal(run, leftover, dir.path(), {run.scratch, "moved"}), fine);
        QVERIFY(content(at(dir.path(), run.scratch)) == "foreign");
    }

    void L_save_not_confirmed_data() {
        QTest::addColumn<int>("error");
        QTest::newRow("no space") << ENOSPC;
        QTest::newRow("other") << EIO;
    }
    void L_save_not_confirmed() {
        QFETCH(int, error);
        const QTemporaryDir dir;
        const auto run = direct(dir.path(), fail_at(Step::sync_folder, {error}));
        QCOMPARE(refusal(run, uncertain, dir.path(), {key_name}), fine);
        QCOMPARE(saved_file(dir.path()), fine);
        QVERIFY(run.steps == steps_until(Step::sync_folder));
        const auto before = state(dir.path());
        QCOMPARE(refusal(program(dir.path()), exists, dir.path(), {key_name}), fine);
        QVERIFY(state(dir.path()) == before);
    }

    void M_output_fails_data() {
        QTest::addColumn<QString>("output");
        QTest::newRow("closed pipe") << "pipe";
        QTest::newRow("closed descriptor") << "closed";
        QTest::newRow("full device") << "full";
    }
    void M_output_fails() {
        QFETCH(QString, output);
        const QTemporaryDir dir;
        const int fd = output == "pipe" ? broken_pipe() : open("/dev/full", O_WRONLY | O_CLOEXEC);
        QVERIFY(fd >= 0);
        const bool shut = output == "closed";
        const auto run = program(dir.path(), {}, [fd, shut] {
            std::signal(SIGPIPE, SIG_DFL);
            shut ? close(STDOUT_FILENO) : dup2(fd, STDOUT_FILENO);
        });
        close(fd);
        QCOMPARE(refusal(run, not_shown, dir.path(), {key_name}), fine);
        QCOMPARE(saved_file(dir.path()), fine);
    }

    // The limit leaves room for the key but not for the two lines.
    void M_output_reaches_file_size_limit() {
        const QTemporaryDir dir, other;
        const int fd = open(at(other.path(), "out").constData(),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        QVERIFY(fd >= 0);
        const auto run = program(dir.path(), {}, [fd] {
            limit_files(100);
            dup2(fd, STDOUT_FILENO);
        });
        close(fd);
        QCOMPARE(run.signal, 0);
        QCOMPARE(refusal(run, not_shown, dir.path(), {key_name}), fine);
        QCOMPARE(saved_file(dir.path()), fine);
    }

    // Nobody reads the diagnostic. The command still ends normally.
    void M_error_output_fails() {
        const QTemporaryDir dir;
        const int fd = broken_pipe();
        QVERIFY(fd >= 0 && put(at(dir.path(), key_name), "older"));
        const auto run = program(dir.path(), {}, [fd] {
            std::signal(SIGPIPE, SIG_DFL);
            dup2(fd, STDERR_FILENO);
        });
        close(fd);
        QCOMPARE(refusal(run, {}, dir.path(), {key_name}), fine);
    }

  private:
    static void failures() {
        QTest::addColumn<int>("failing");
        QTest::addColumn<int>("error"); // 0: a write that takes no byte.
    }
    static void fails_with(const QByteArray &text) {
        QFETCH(int, failing);
        QFETCH(int, error);
        const QTemporaryDir dir;
        const auto run = direct(dir.path(), fail_at(Step(failing), {error, 0}));
        QCOMPARE(refusal(run, text, dir.path()), fine);
        QVERIFY(run.steps == steps_until(Step(failing)));
        QCOMPARE(run.memory.releases, run.memory.allocations);
    }
};
} // namespace

int run_backup_key_tests(int argc, char **argv) {
    BackupKeyTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "backup_key_tests.moc"
