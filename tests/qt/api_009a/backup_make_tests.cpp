// SPDX-License-Identifier: GPL-3.0-or-later
// The console command make-backup (#1831) and its daily run by the server (#1873). Most rows run
// the built program on a real v38 store. The rows for the decision of --every call it on records
// laid out by hand, and those for the schedule start a helper as the child process. #1887 also
// starts the server. The backups are opened with #1593 and synthetic pairs. Offsets, sizes and
// hashes are derived here from the contracts in backup_make.hpp and backup_envelope.hpp. No row
// prints a path, a key or stored bytes.
#include "../support/credential_key_fixture.hpp"
#include "backup_envelope.hpp"
#include "credential_repository_internal.hpp"
#include "fixture.hpp"
#include "old_stores.hpp"
#include "program/backup_make.hpp"
#include "program/backup_request.hpp"
#include "program/backup_schedule.hpp"
#include "rate_credentials.hpp"
#include "start_seed.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <QScopeGuard>
#include <QTimeZone>
#include <QtEndian>
#include <csignal>
#include <sodium.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>

using namespace api_009a;
namespace backup = subathon::server::detail::backup;
namespace fx = subathon::server::rate_credentials;
namespace keys = credential_test_support;
using credential_detail::blob, credential_detail::byte_view;

// From restore_tests.cpp.
void restored_in_place(const QString &db);

namespace {
constexpr auto credentials_sql =
    "SELECT scope,record FROM subathon_provider_credentials ORDER BY scope";
const QByteArray plaintext = "synthetic-value";

QByteArray sha256(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}
QByteArray content(const QString &path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), "A file of the row opens");
    return file.readAll();
}
struct stat info_of(const QString &path) {
    struct stat info{};
    require(lstat(QFile::encodeName(path).constData(), &info) == 0, "An entry of the row exists");
    return info;
}
void folder(const QString &path) {
    require(::mkdir(QFile::encodeName(path).constData(), 0700) == 0, "A private folder");
}

struct Pair {
    QByteArray open, secret;
    [[nodiscard]] QByteArray id() const { return sha256(open).toHex(); }
    [[nodiscard]] QByteArray text() const { return "SBK1-" + open.toHex() + '-' + id().first(8); }
};
Pair pair_from(unsigned char first) {
    std::array<unsigned char, 32> seed, open, secret;
    seed.fill(first);
    require(sodium_init() >= 0 &&
                crypto_box_seed_keypair(open.data(), secret.data(), seed.data()) == 0,
            "A synthetic pair");
    return {blob(open), blob(secret)};
}

struct Run {
    int code = -1; // -1: it did not start, end in time or exit normally.
    QByteArray out, err;
};
Run run(const QStringList &arguments, const QString &working = ".",
        const std::function<void()> &child = {}) {
    QProcess process;
    process.setWorkingDirectory(working);
    if (child)
        process.setChildProcessModifier(child);
    process.start(SUBATHON_SERVER_PROGRAM, arguments, QIODevice::ReadOnly);
    if (!process.waitForFinished(60000) || process.exitStatus() != QProcess::NormalExit)
        return {};
    return {process.exitCode(), process.readAllStandardOutput(), process.readAllStandardError()};
}
// A failure names the codes and the streams that differ, never a byte of the output.
void ended(const Run &run, int code, const QByteArray &out, const QByteArray &err) {
    const auto compared = [](bool same) { return same ? "matches" : "differs"; };
    require(run.code == code && run.out == out && run.err == err,
            QString("Expected exit %1, got exit %2. stdout %3, stderr %4.")
                .arg(code)
                .arg(run.code)
                .arg(compared(run.out == out), compared(run.err == err)));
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
struct Plain final : backup::Sink {
    QByteArray bytes;
    backup::WriteResult write(std::span<const unsigned char> part) noexcept override {
        bytes += blob(part);
        return backup::WriteResult::ok;
    }
};
backup::Result open_with(const QByteArray &archive, const Pair &pair, Plain &plain) {
    Reading source;
    source.bytes = archive;
    const std::atomic_bool stop{false};
    return backup::open(source,
                        {byte_view(pair.open).first<32>(), byte_view(pair.secret).first<32>()},
                        plain, backup::max_content_size, stop);
}

QByteArray utc() {
    return QDateTime::currentDateTimeUtc().toString("yyyyMMdd'T'HHmmss'Z'").toLatin1();
}

struct Site {
    Rig r;
    QString backups = r.dir.filePath("backups"), history = backups + "/key-history",
            credential_key = r.dir.filePath("credential.key"),
            public_key = r.dir.filePath("backup-public.key");
    Pair pair = pair_from(1); // The owner's present backup key.
    QMap<QString, QByteArray> before;
    QByteArray begun; // The UTC as in the name of a backup.

    // The store of a server that ran and stopped before the first Start.
    void fresh() {
        require(r.launch().status == Status::ready, "The server starts on a new store");
        r.stop();
    }
    void set_key(const QStringList &replace = {}) const {
        const QStringList named{"set-backup-key", "--configuration", r.file,
                                QString::fromLatin1(pair.text())};
        require(run(named + replace).code == 0, "The public key is saved");
    }
    CredentialKey provisioned(const QString &path, char id = 'A') const {
        const auto bytes = "SKP1" + QByteArray(16, id) + QByteArray(32, 'k');
        keys::KeyFixture::write(QFile::encodeName(path), bytes);
        auto key = keys::provision_path(QFile::encodeName(path));
        require(std::holds_alternative<CredentialKey>(key), "A synthetic credential key");
        return std::get<CredentialKey>(std::move(key));
    }
    // Every file but the side files of SQLite, with its mode.
    [[nodiscard]] QMap<QString, QByteArray> state() const {
        QMap<QString, QByteArray> all;
        QDirIterator files(r.dir.path(), QDir::Files | QDir::Hidden | QDir::System,
                           QDirIterator::Subdirectories);
        while (files.hasNext()) {
            const auto path = files.next();
            if (!path.endsWith("-wal") && !path.endsWith("-shm"))
                all[path] = QByteArray::number(info_of(path).st_mode, 8) + ' ' + content(path);
        }
        return all;
    }
    Run make(const QStringList &more = {}, const std::function<void()> &child = {}) {
        before = state();
        begun = utc();
        const QStringList all{"make-backup", "--configuration", r.file, "--database", r.db};
        return run(all + more, ".", child);
    }
    [[nodiscard]] bool stage_empty() const {
        const QDir stage(backups + "/stage");
        return !stage.exists() ||
               stage.isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    }
    // No new, changed or missing file, and nothing about it in the output.
    void refused(const Run &run, const QByteArray &reason) const {
        ended(run, 1, {}, reason);
        require(state() == before && stage_empty(), "A refusal changes no file and leaves none");
    }
};
// Waits for the end of the present second, because a name holds whole seconds.
void next_second() {
    const auto now = QDateTime::currentSecsSinceEpoch();
    require(QTest::qWaitFor([now] { return QDateTime::currentSecsSinceEpoch() > now; }, 2000),
            "Another UTC second");
}

// One new backup, opened and taken apart.
struct Backup {
    QString path;
    QByteArray stamp, archive, file, key, image;
    int configuration = -1;
    quint64 unopened = 0;
    std::shared_ptr<QTemporaryDir> copy = std::make_shared<QTemporaryDir>();
    [[nodiscard]] SqlRows rows(const QString &sql) const {
        return sql::Observer(copy->filePath("image")).rows(sql);
    }
};
Backup saved(Site &site, const Run &run, int code = 0, const QByteArray &missing = {},
             const QString &removed = {}) {
    if (run.code != code) // Without the right result there is no backup to look at.
        ended(run, code, "a new backup", {});
    auto after = site.state(), before = site.before;
    before.remove(site.history);
    before.remove(removed);
    auto added = after.keys();
    added.removeIf([&](const auto &path) { return before.contains(path) || path == site.history; });
    require(added.size() == 1, "Exactly one new backup");
    Backup made;
    made.path = added.first();
    require(info_of(site.history).st_mode == (S_IFREG | 0600), "A private key history");
    after.remove(site.history);
    after.remove(made.path);
    require(after == before, "Every other file is as it was");
    const auto name = QFileInfo(made.path).fileName().toLatin1();
    const QByteArray end = code == 2 ? "-incomplete.sbke" : ".sbke";
    made.stamp = name.sliced(7, 16);
    require(name == "backup-" + made.stamp + end && made.stamp >= site.begun &&
                made.stamp <= utc() && QFileInfo(made.path).path() == site.backups,
            "The name holds the UTC of the backup");
    ended(run, code,
          "Saved backups/" + name + '.' + (code == 2 ? " This backup is incomplete.\n" : "\n") +
              missing,
          {});
    const auto info = info_of(made.path);
    require(info.st_mode == (S_IFREG | 0600) && info.st_nlink == 1 &&
                info_of(site.backups).st_mode == (S_IFDIR | 0700) &&
                info_of(site.backups + "/stage").st_mode == (S_IFDIR | 0700) && site.stage_empty(),
            "Private files and folders");

    made.archive = content(made.path);
    Plain all;
    require(open_with(made.archive, site.pair, all) == backup::Result::ok,
            "The private key opens it");
    const auto &bytes = all.bytes;
    require(bytes.size() >= 30 && bytes.startsWith(QByteArray("SBKP\1", 5)), "SBKP version 1");
    made.configuration = bytes[5];
    const auto f = qFromBigEndian<quint32>(bytes.constData() + 6);
    const auto k = qFromBigEndian<quint32>(bytes.constData() + 10);
    made.unopened = qFromBigEndian<quint64>(bytes.constData() + 14);
    const auto b = qFromBigEndian<quint64>(bytes.constData() + 22);
    const auto n = quint64(bytes.size());
    require(k <= 1 && f <= 262144 && b <= n && n == 30 + f + 52 * k + b &&
                qFromBigEndian<quint64>(made.archive.constData() + 38) == n &&
                quint64(made.archive.size()) == 150 + n + 17 * ((n + 65535) / 65536 + 1),
            "The sizes of the prefix and of the envelope");
    made.file = bytes.sliced(30, f);
    made.key = bytes.sliced(30 + f, 52 * k);
    made.image = bytes.sliced(30 + f + 52 * k);
    Rig::write(made.copy->filePath("image"), made.image);
    require(made.rows("PRAGMA integrity_check") == SqlRows{{"ok"}} &&
                made.rows("SELECT max(version) FROM subathon_migration_history") ==
                    SqlRows{{head}} &&
                made.rows("SELECT * FROM subathon_account_installation") ==
                    site.r.inspect("SELECT * FROM subathon_account_installation") &&
                made.rows("SELECT * FROM subathon_account_installation").size() == 1,
            "The intact image of this installation");
    return made;
}

// One sound record of a connector on the caller's session.
void put(const SqliteWorkSession &session, const CredentialKey &key, std::string_view connector) {
    const auto staged =
        CredentialRepository(session, key)
            .stage_put({"I", ConnectorProvider::twitch, connector, InstallationSubject{}, "t"},
                       byte_view(plaintext));
    require(std::holds_alternative<CredentialStaged>(staged), "A sound connector record");
}

// Runs a row on the store of a stopped server whose owner has saved a public key.
template <class Body> void ready(Body body) {
    row([&] {
        Site s;
        s.fresh();
        s.set_key();
        body(s);
    });
}

// #1872, the identified requests. Every record is laid out here by hand from backup_request.hpp and
// compared with the whole file.
const QByteArray no_space = "Could not save the backup. Check the free space.\n";
const QByteArray no_file = "The configuration file is missing or not valid.\n";
QString id(int number) { return QString("%1").arg(number, 32, 16, QChar('0')); }
QByteArray hash_of(const QByteArrayList &values) {
    QByteArray framed;
    for (const auto &value : values) {
        const auto size = qToBigEndian(quint32(value.size()));
        framed += QByteArray(reinterpret_cast<const char *>(&size), 4) + value;
    }
    return sha256(framed).toHex();
}
QByteArray record_of(const QByteArrayList &lines) {
    const auto text = lines.join('\n') + '\n';
    return text + sha256(text).toHex() + '\n';
}
QByteArray first_line(const QByteArray &name, int code) {
    return "Saved backups/" + name + (code == 2 ? ". This backup is incomplete.\n" : ".\n");
}

// The store and the name of its file are I and store (fixture.hpp).
struct Requests : Site {
    QString requests = backups + "/requests";
    QStringList key; // The option for the credential key.
    QMap<QString, QByteArray> earlier;

    [[nodiscard]] QString record(int n) const { return requests + '/' + id(n); }
    // Every entry but the side files of SQLite, with its mode and number, the number of its names
    // and its bytes or the target of the link. It follows no link.
    [[nodiscard]] QMap<QString, QByteArray> entries() const {
        QMap<QString, QByteArray> all;
        QDirIterator found(r.dir.path(),
                           QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                           QDirIterator::Subdirectories);
        while (found.hasNext()) {
            const auto path = found.next();
            if (path.endsWith("-wal") || path.endsWith("-shm"))
                continue;
            const auto info = info_of(path);
            auto &entry = all[path];
            entry = QByteArray::number(info.st_mode, 8) + ' ' + QByteArray::number(info.st_ino);
            if (S_ISLNK(info.st_mode))
                entry += ' ' + QFile::encodeName(QFile::symLinkTarget(path));
            else if (S_ISREG(info.st_mode))
                entry += ' ' + QByteArray::number(info.st_nlink) + ' ' + content(path);
        }
        return all;
    }
    Run ask(const QString &kind, int n, const QStringList &more = {},
            const std::function<void()> &child = {}) {
        earlier = entries();
        return make(key + QStringList{"--kind", kind, "--request", id(n)} + more, child);
    }
    // The answer without any new, changed or missing entry.
    void answered(const Run &run, int code, const QByteArray &line) const {
        ended(run, code, code == 1 ? QByteArray() : line, code == 1 ? line : QByteArray());
        require(entries() == earlier, "An answer changes nothing");
    }
    [[nodiscard]] QByteArrayList head(int n, int number, const QByteArray &kind,
                                      const QByteArray &keep, const QByteArray &stamp,
                                      const QByteArray &result) const {
        const auto hash = hash_of(
            {kind, keep, "store", QFile::encodeName(r.file), QFile::encodeName(key.value(1))});
        return {"1", id(n).toLatin1(), QByteArray::number(number), kind, hash, stamp, result};
    }
    // One new backup with its record. Everything else stays, but for the archive `gone`.
    QString made(const Run &run, int n, int number, const QByteArray &kind,
                 const QByteArray &keep = {}, int code = 0, const QString &gone = {}) {
        if (run.code != code)
            ended(run, code, "a new backup", {});
        const auto text = content(record(n));
        const auto stamp = text.split('\n').value(5);
        require(stamp >= begun && stamp <= utc(), "The record holds the UTC of the backup");
        const auto name =
            "backup-" + stamp + '-' + id(n).toLatin1() + (code == 2 ? "-incomplete.sbke" : ".sbke");
        const auto path = backups + '/' + name;
        ended(run, code, first_line(name, code) + (code == 2 ? no_file : QByteArray()), {});
        const auto archive = content(path);
        auto lines = head(n, number, kind, keep, stamp, code == 2 ? "incomplete" : "complete") +
                     QByteArrayList{name, QByteArray::number(archive.size()),
                                    sha256(archive).toHex(), hash_of({"I", "store"})};
        if (kind == "pre-upgrade" && code == 0) {
            const auto wal = r.db + "-wal";
            const auto frames = QFileInfo::exists(wal) ? content(wal) : QByteArray();
            lines << sha256(content(r.db)).toHex()
                  << (frames.isEmpty() ? "-" : sha256(frames).toHex());
        }
        require(text == record_of(lines), "The exact record");
        require(info_of(path).st_mode == (S_IFREG | 0600) && info_of(path).st_nlink == 1 &&
                    info_of(record(n)).st_mode == (S_IFREG | 0600) &&
                    info_of(requests).st_mode == (S_IFDIR | 0700) && stage_empty(),
                "Private files and folders");
        auto after = entries(), expected = earlier;
        require(gone.isEmpty() || expected.remove(gone) == 1, "The surplus copy was there");
        for (const auto &first : {backups, backups + "/stage", requests, history})
            if (!expected.contains(first))
                after.remove(first);
        after.remove(path);
        after.remove(record(n));
        require(after == expected, "Every other entry is as it was");
        return path;
    }
    // A finished copy with its record, both by hand. Returns the path of the archive.
    QString place(int n, int number, const QByteArray &keep, const QByteArray &stamp,
                  const QByteArray &result = "complete", const QByteArray &installation = "I") {
        for (const auto &path : {backups, requests})
            if (!QFileInfo::exists(path))
                folder(path);
        const auto name = "backup-" + stamp + '-' + id(n).toLatin1() + ".sbke";
        const auto bytes = "finished " + QByteArray::number(n);
        auto lines = head(n, number, "automatic", keep, stamp, result);
        if (result == "complete")
            lines += {name, QByteArray::number(bytes.size()), sha256(bytes).toHex(),
                      hash_of({installation, "store"})};
        keys::KeyFixture::write(QFile::encodeName(record(n)), record_of(lines));
        keys::KeyFixture::write(QFile::encodeName(backups + '/' + name), bytes);
        return backups + '/' + name;
    }
};
// Changes one byte in place.
void flip(const QString &path, qint64 at) {
    QFile file(path);
    char byte = 0;
    require(file.open(QIODevice::ReadWrite) && file.seek(at) && file.getChar(&byte) &&
                file.seek(at) && file.putChar(char(byte ^ 1)) && file.flush(),
            "One byte of a file changes");
}
// #1842: whether unrelated code can call the copy of the credential key.
template <class T>
concept CopiesKey = requires(const CredentialKey &key, std::size_t offset,
                             std::span<unsigned char> into) { T::copy_file(key, offset, into); };
template <class Body> void requested(Body body) {
    row([&] {
        Requests s;
        s.fresh();
        s.set_key();
        body(s);
    });
}

// #1887, the lock file beside the store.
struct Locked : Requests {
    QString lock = r.db + ".lock", runtime = r.dir.path();

    // The rights, the number, the count of names and the bytes of the lock file.
    [[nodiscard]] QByteArray entry() const { return entries().value(lock); }
    void rights(mode_t mode) const {
        require(::chmod(QFile::encodeName(lock).constData(), mode) == 0, "Mode");
    }
    [[nodiscard]] QString second_link() const {
        const auto other = r.dir.filePath("other");
        require(::link(QFile::encodeName(lock).constData(), QFile::encodeName(other).constData()) ==
                    0,
                "A second name of the lock file");
        return other;
    }
    // Starts and stops the server. Returns the lock file as it was while the server ran.
    [[nodiscard]] QByteArray served() {
        const auto status = r.launch().status;
        const auto held = entry();
        r.stop();
        require(status == Status::ready, "The server starts");
        return held;
    }
    // The built server.
    [[nodiscard]] Run start(const QString &db, const QString &working = ".") const {
        return run({"--configuration", r.file, "--database", db, "--installation", "I",
                    "--runtime-directory", runtime},
                   working);
    }
    // It names the reason directly before store.refused and changes nothing.
    void start_refused(const QByteArray &line) const {
        const auto old = entries();
        const auto start = this->start(r.db);
        const auto shown = '\n' + start.err;
        require(start.code == 1 && start.out.isEmpty() &&
                    shown.endsWith('\n' + line + "\nstore.refused\n") &&
                    !shown.contains(QFile::encodeName(r.dir.path())),
                "The server gives its reason, not only: " + start.err.toStdString());
        require(entries() == old, "A refused start changes nothing");
    }
    // The server and a pre-upgrade backup. The backup makes its own folders, but no record.
    void refused_at_both(const QByteArray &server, const QByteArray &backup) {
        start_refused(server);
        ended(ask("pre-upgrade", 1), 1, {}, backup + '\n');
        auto after = entries();
        after.remove(backups);
        after.remove(backups + "/stage");
        require(after == earlier, "A refused backup changes nothing");
    }
};
template <class Body> void locked(Body body) {
    row([&] {
        Locked s;
        s.fresh();
        s.set_key();
        body(s);
    });
}

// #1873, the daily automatic backup.
constexpr qint64 day = 86400;
QDateTime at(const QByteArray &stamp) {
    const auto text = QString::fromLatin1(stamp);
    return {QDate::fromString(text.left(8), "yyyyMMdd"),
            QTime::fromString(text.mid(9, 6), "HHmmss"), QTimeZone::UTC};
}
QByteArray later(const QByteArray &stamp, qint64 seconds) {
    return at(stamp).addSecs(seconds).toString("yyyyMMdd'T'HHmmss'Z'").toLatin1();
}
QByteArray jan(int date) { return "2027010" + QByteArray::number(date) + "T120000Z"; }
QByteArray facts(const QByteArray &complete, const QByteArray &failure, const QByteArray &due) {
    return "backup.last_complete=" + complete + "\nbackup.last_failure=" + failure +
           "\nbackup.next_due=" + due + '\n';
}
// An exclusive lock on a file or folder, without waiting.
struct Lock {
    int fd;
    bool taken;
    explicit Lock(const QString &path)
        : fd(::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC)),
          taken(fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0) {}
    Lock(const Lock &) = delete;
    Lock &operator=(const Lock &) = delete;
    ~Lock() { ::close(fd); }
};
struct Daily : Requests {
    Run every(int n, int hours = 24) {
        return ask("automatic", n, {"--every", QString::number(hours)});
    }
    [[nodiscard]] QByteArray line(int n, int at) const {
        return content(record(n)).split('\n').value(at);
    }
    [[nodiscard]] QByteArray stamp(int n) const { return line(n, 5); }
    // One new backup, and no other complete one or failure among the facts.
    void saves(Run run, int n, int number, int code = 0) {
        if (run.code != code)
            ended(run, code, "a new backup", {});
        const auto u = stamp(n);
        const auto three = code == 2 ? facts("none", u + " incomplete", later(u, day))
                                     : facts(u, "none", later(u, day));
        require(run.out.endsWith(three), "The facts after a backup");
        run.out.chop(three.size());
        (void)made(run, n, number, "automatic", "14", code);
    }
    void write(int n, const QByteArrayList &lines, mode_t mode = 0600) const {
        for (const auto &path : {backups, requests})
            if (!QFileInfo::exists(path))
                folder(path);
        keys::KeyFixture::write(QFile::encodeName(record(n)), record_of(lines), mode);
    }
    // A complete record without its archive. Its number is its ID.
    [[nodiscard]] QByteArrayList complete(int n, const QByteArray &kind, const QByteArray &keep,
                                          const QByteArray &at) const {
        return head(n, n, kind, keep, at, "complete") +
               QByteArrayList{"backup-" + at + '-' + id(n).toLatin1() + ".sbke", "1", hash_of({}),
                              hash_of({"I", "store"})};
    }
    // The command's own decision at `now` on the records under the lock.
    void decides(const QByteArray &now, bool due, const QByteArray &lines) const {
        const Lock held(backups), list(requests);
        require(held.taken, "The lock of backups");
        const auto hash = head(1, 1, "automatic", "14", now, {})[4];
        const auto made = backup_due(read_records(list.fd, requests), hash, 24, at(now));
        require(made.due == due && made.lines == lines,
                QString::fromLatin1("At " + now + ": " + made.lines));
    }
};
template <class Body> void daily(Body body) {
    row([&] {
        Daily s;
        s.fresh();
        s.set_key();
        body(s);
    });
}
// Every message of the program, one line each, and its type. They are printed as before.
struct Log {
    static inline QByteArray text;
    static inline QList<QtMsgType> types;
    static inline QtMessageHandler prior;
    Log() {
        clear();
        prior = qInstallMessageHandler(
            [](QtMsgType type, const QMessageLogContext &context, const QString &line) {
                text += line.toUtf8() + '\n';
                types << type;
                prior(type, context, line);
            });
    }
    ~Log() { qInstallMessageHandler(prior); }
    static void clear() {
        text.clear();
        types.clear();
    }
    // Exactly these lines, all of this type.
    static bool holds(const QByteArray &lines, QtMsgType type) {
        return text == lines && types == QList<QtMsgType>(lines.count('\n'), type);
    }
};
// The schedule of a server. The helper notes its arguments, its environment, its standard input
// and descriptor 200. Then it gives the chosen output and ends with a code, a crash or not at all.
struct Served {
    Log log;
    Rig wake; // Only its wake and its folder.
    std::unique_ptr<BackupSchedule> schedule;
    QProcess *child;
    int started = 0, finished = 0, failed = 0;

    explicit Served(const QStringList &launch = {"--configuration", "C", "--database", "D"},
                    const QString &program = {}, const BackupSettings *lent = nullptr) {
        const auto path = wake.dir.filePath("helper");
        keys::KeyFixture::write(QFile::encodeName(path), R"(#!/usr/bin/python3 -I
import os, pathlib, signal, sys
here = pathlib.Path(sys.argv[0]).parent
null = os.path.samestat(os.fstat(0), os.stat("/dev/null"))
try:
    os.fstat(200)
    closed = False
except OSError:
    closed = True
seen = [*sys.argv[1:], *sorted(f"{k}={v}" for k, v in os.environ.items()), null, closed]
with (here / "seen").open("a") as file:
    print(*seen, sep="\n", file=file)
os.write(1, (here / "out").read_bytes())
os.write(2, (here / "err").read_bytes())
end = (here / "end").read_text()
if end == "crash":
    os.kill(os.getpid(), signal.SIGKILL)
if end == "pause":
    signal.pause()
sys.exit(int(end))
)",
                                0700);
        const auto &chosen = program.isEmpty() ? path : program;
        schedule = lent ? std::make_unique<BackupSchedule>(wake, chosen, launch, *lent)
                        : std::make_unique<BackupSchedule>(wake, chosen, launch);
        require(wake.delay == 300000 && wake.wake, "The first wake comes after five minutes");
        child = schedule->findChild<QProcess *>();
        require(child, "One process");
        QObject::connect(child, &QProcess::started, child, [this] { ++started; });
        QObject::connect(child, &QProcess::finished, child, [this] { ++finished; });
        QObject::connect(child, &QProcess::errorOccurred, child,
                         [this](auto error) { failed += error == QProcess::FailedToStart; });
    }
    void helper(const QByteArray &end, const QByteArray &out = {}, const QByteArray &err = {}) {
        for (const auto &[name, text] :
             {std::pair{"end", end}, std::pair{"out", out}, std::pair{"err", err}})
            Rig::write(wake.dir.filePath(name), text);
    }
    void fire() {
        wake.delay = -1;
        std::exchange(wake.wake, {})();
    }
    // The next wake, the end of its child and the wake after it.
    void settles(int timeout = 10000) {
        const int before = finished + failed;
        fire();
        require(QTest::qWaitFor([&] { return finished + failed > before; }, timeout), "An end");
        require(finished + failed == before + 1 && wake.delay == 3600000 && wake.wake,
                "One end and one hourly wake");
    }
};
// #1874, what the schedule says about its checks (docs/contracts/http-api-backups-v1.md §2).
using Result = BackupStatus::Result;
using Reason = BackupStatus::Failure::Reason;
struct Checked : Served {
    using Served::Served;
    // The next check has this result. It brings `now`, seen at its end, or keeps the facts.
    void ends(Result result, std::optional<BackupStatus::Facts> now = {}) {
        const auto prior = schedule->status().facts;
        const auto begun = utc();
        settles();
        const auto after = utc();
        const auto status = schedule->status();
        require(status.last_check && status.last_check->result == result,
                "The result of the newest check");
        require(status.last_check->utc >= begun && status.last_check->utc <= after,
                "The time of the newest check");
        require(!status.running, "No check runs after its end");
        if (now)
            now->observed_at = status.last_check->utc;
        require(status.facts == (now ? now : prior),
                now ? "The facts of this check" : "Kept facts");
    }
    void recovers() {
        helper("0", facts(jan(1), "none", jan(2)));
        ends(Result::ok, {{{}, jan(1), {}, jan(2)}});
    }
};

// #1960, the manual backup of the owner (http-api-backups-v1.md §5).
QByteArray word(const std::optional<ManualBackup> &answer) {
    constexpr std::array words{"running", "complete", "incomplete", "failed", "unknown", "busy"};
    return answer ? words.at(std::size_t(*answer)) : "refused";
}
struct Manual : Served {
    using Served::Served;
    QByteArray start(int n) { return word(schedule->back_up(id(n).toLatin1())); }
    QByteArray state(int n) { return word(schedule->manual_state(id(n).toLatin1())); }
    void waits(int ends, int timeout = 10000) {
        require(QTest::qWaitFor([&] { return finished + failed >= ends; }, timeout), "An end");
    }
    // One whole manual backup. The status of the automatic ones stays, and only `lines` are new.
    void ends(int n, const QByteArray &end, const QByteArray &out, const QByteArray &err,
              const QByteArray &expected, const QByteArray &lines) {
        const auto before = schedule->status();
        const int ended = finished + failed;
        helper(end, out, err);
        log.clear();
        const auto first = start(n);
        require(first == "running" && state(n) == first, QString("Manual backup starts: ") + first);
        require(wake.wake && wake.delay == 3600000, "It has one hour");
        waits(ended + 1);
        require(state(n) == expected, QString("Manual backup ends: ") + state(n));
        require(wake.wake && wake.delay == 300000, "The next check comes after five minutes");
        require(log.text == lines, QString("The log holds: ") + log.text);
        require(schedule->status() == before, "The status stays");
    }
};

class BackupMakeTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> outer_;
  private slots:
    // Every folder above a store must be safe, which /tmp is not.
    void initTestCase() {
        row([this] {
            auto base = qEnvironmentVariable("TMPDIR");
            if (base.isEmpty())
                base = keys::protected_home();
            outer_ = std::make_unique<QTemporaryDir>(base + "/.backup-make-XXXXXX");
            require(outer_->isValid() && qputenv("TMPDIR", QFile::encodeName(outer_->path())),
                    "A private folder for all rows");
        });
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void A_complete_with_the_keys_of_the_console() {
        row([] {
            Site s;
            s.fresh();
            const auto owner = s.r.dir.filePath("owner");
            folder(owner);
            const auto made = run({"make-backup-key"}, owner);
            require(made.code == 0, "The owner's key is made");
            const auto file = content(owner + "/backup-recovery.key");
            s.pair = {file.sliced(5, 32), file.sliced(37, 32)};
            require(made.out.trimmed().endsWith(s.pair.text()), "Its public text");
            s.set_key();
            const auto b = saved(s, s.make());
            QCOMPARE(b.configuration, 1);
            QVERIFY(b.file == s.r.bytes && b.key.isEmpty());
            QCOMPARE(b.unopened, 0u);
            QVERIFY(content(s.history) == b.stamp + ' ' + s.pair.id() + '\n');
        });
    }
    void B_configuration_from_Start() {
        row([] {
            Site s;
            const QByteArray rules =
                R"({"maximum_chain_depth":32,"maximum_generated_events":256,"definitions":[]})";
            const auto original = s.r.bytes;
            const auto from = original.indexOf("\"timer\": ") + 9;
            const auto to = original.indexOf('}', from) + 1;
            const auto timer = edit(original.sliced(from, to - from), "3600000", "7200000");
            const auto last = original.indexOf("\"rules\": ") + 9;
            s.r.bytes = original.first(from) + timer + original.sliced(to, last - to) + rules +
                        original.sliced(original.lastIndexOf('}') - 1);
            s.r.started();
            api009a_seed::commit(s.r.db, [&](const SqliteWorkSession &session) {
                for (const auto &[section, document] :
                     {std::pair{"timer", timer}, std::pair{"rules", rules}})
                    (void)session.execute({"INSERT INTO main.subathon_setup_sections "
                                           "VALUES(X'49',?,1,CAST(? AS TEXT),X'41',500)",
                                           {section, document}});
            });
            Rig::write(s.r.file, edit(original, "3600000", "5400000"));
            s.set_key();
            const auto b = saved(s, s.make());
            QCOMPARE(b.configuration, 0);
            QVERIFY(b.file.isEmpty() && !b.image.contains("5400000"));
            const auto reference = "server-file/2/" + sha256(s.r.bytes).toHex() + "/file";
            QVERIFY(b.rows("SELECT document FROM subathon_retained_configurations WHERE "
                           "CAST(reference AS TEXT)='" +
                           reference + "'") == (SqlRows{{s.r.bytes}}));
            QVERIFY(b.rows("SELECT section,CAST(document AS BLOB) FROM subathon_setup_sections "
                           "ORDER BY section") == (SqlRows{{"rules", rules}, {"timer", timer}}));
        });
    }
    void C_missing_configuration() {
        ready([](Site &s) {
            require(QFile::remove(s.r.file), "The configuration file is gone");
            const auto b =
                saved(s, s.make(), 2, "The configuration file is missing or not valid.\n");
            QCOMPARE(b.configuration, 2);
            QVERIFY(b.file.isEmpty() && b.key.isEmpty() && b.unopened == 0);
        });
    }
    // Another connection holds the store open, with all of this in its WAL.
    void D_credentials_of_connectors_and_rates() {
        ready([](Site &s) {
            const auto key = s.provisioned(s.credential_key);
            SqliteWriter live;
            require(live.open(s.r.db) == StorageError::none, "The store of a running server");
            sql::run(live, [&](SqliteWorkContext context) -> QVariant {
                auto session = context.begin();
                put(session, key, "a");
                const fx::RateCredentialChange change{
                    {"I", fx::KeyedRateProvider::exchange_rate_api, "A", "S"},
                    fx::Verb::put,
                    "management-decision",
                    {}};
                credential_detail::GuardedBytes value(plaintext.size());
                std::ranges::copy(byte_view(plaintext), value.bytes().begin());
                fx::CredentialOwner owner;
                require(owner.admit_change(change, change, value.bytes()) == fx::Result::admitted &&
                            owner.stage_rate_credential_put(session, &key, change, value).status ==
                                fx::Result::staged_put,
                        "A sound rate record");
                session.commit();
                return 1;
            });
            require(QFileInfo(s.r.db + "-wal").size() > 32, "Committed frames in the WAL");
            const auto b = saved(s, s.make({"--credential-key", s.credential_key}));
            QVERIFY(b.key == content(s.credential_key) && b.key.size() == 52);
            QVERIFY(b.configuration == 1 && b.file == s.r.bytes && b.unopened == 0);
            const auto stored = b.rows(credentials_sql);
            QVERIFY(stored.size() == 2 && stored == s.r.inspect(credentials_sql));
            QVERIFY(!b.image.contains(plaintext));
        });
    }
    void E_credentials_that_do_not_open() {
        ready([](Site &s) {
            const auto key = s.provisioned(s.credential_key);
            const auto other = s.provisioned(s.r.dir.filePath("other.key"), 'B');
            api009a_seed::commit(s.r.db, [&](const SqliteWorkSession &session) {
                put(session, key, "a");
                put(session, other, "b");
                // The last byte belongs to the tag, byte 47 to the length.
                for (const auto &[connector, at] : {std::pair{"c", -1}, std::pair{"d", 47}}) {
                    put(session, key, connector);
                    const auto found =
                        session.execute({"SELECT scope,record FROM subathon_provider_credentials "
                                         "ORDER BY rowid DESC LIMIT 1",
                                         {}});
                    auto record = found[0][1].toByteArray();
                    auto &byte = record[at < 0 ? record.size() - 1 : at];
                    byte = char(byte ^ 1);
                    (void)session.execute(
                        {"UPDATE subathon_provider_credentials SET record=? WHERE scope=?",
                         {record, found[0][0]}});
                }
            });
            const auto b = saved(s, s.make({"--credential-key", s.credential_key}), 2,
                                 "Saved credentials that do not open: 3.\n");
            QVERIFY(b.unopened == 3 && b.configuration == 1 && b.key == content(s.credential_key));
            const auto stored = b.rows(credentials_sql);
            QVERIFY(stored.size() == 4 && stored == s.r.inspect(credentials_sql));
        });
    }
    void F_no_credential_key() {
        ready([](Site &s) {
            const auto key = s.provisioned(s.credential_key);
            api009a_seed::commit(s.r.db, [&](const SqliteWorkSession &session) {
                put(session, key, "a");
                put(session, key, "b");
            });
            const auto b = saved(s, s.make(), 2, "Saved credentials that do not open: 2.\n");
            QVERIFY(b.unopened == 2 && b.configuration == 1 && b.key.isEmpty());
        });
    }
    void G_unsafe_credential_key() {
        ready([](Site &s) {
            (void)s.provisioned(s.credential_key);
            require(::chmod(QFile::encodeName(s.credential_key).constData(), 0644) == 0, "Mode");
            s.refused(s.make({"--credential-key", s.credential_key}),
                      "The credential key cannot be used. Check its full path, its owner and its "
                      "mode 0600 or 0400. Leave out --credential-key only if the key is lost.\n");
        });
    }
    void I_no_public_key() {
        row([] {
            Site s;
            s.fresh();
            s.refused(s.make(),
                      "No public key is saved. Run subathon-server set-backup-key first.\n");
        });
    }
    void J_damaged_public_key() {
        ready([](Site &s) {
            Rig::write(s.public_key, s.pair.text().first(70) + pair_from(2).id().first(8) + '\n');
            s.refused(s.make(), "backup-public.key is damaged or not safe. Inspect the file, "
                                "remove it by hand and set the key again.\n");
        });
    }
    void K_unusable_recipient() {
        row([] {
            Site s;
            s.fresh();
            s.pair.open.fill('\0');
            s.set_key();
            s.refused(s.make(),
                      "No backup can be made for the saved public key. Make a new backup key.\n");
        });
    }
    void M_history_of_the_public_keys() {
        ready([](Site &s) {
            const auto a = s.pair;
            const auto first = saved(s, s.make());
            next_second();
            const auto second = saved(s, s.make());
            require(QFile::remove(second.path), "The second backup is deleted");
            s.pair = pair_from(2);
            s.set_key({"--replace", QString::fromLatin1(a.text())});
            next_second();
            const auto third = saved(s, s.make());
            QVERIFY(content(s.history) ==
                    first.stamp + ' ' + a.id() + '\n' + third.stamp + ' ' + s.pair.id() + '\n');
            Plain none;
            QVERIFY(open_with(first.archive, s.pair, none) == backup::Result::other_recipient);
        });
    }
    void O_unsafe_parent() {
        ready([this](Site &s) {
            const auto above = QFile::encodeName(outer_->path());
            const auto restore = qScopeGuard([&] { ::chmod(above.constData(), 0700); });
            require(::chmod(above.constData(), 0770) == 0, "The group may write above the store");
            s.refused(
                s.make(),
                "The folder of the database is not safe. It and every folder above it must belong "
                "to root or to you, and neither the group nor others may write to them.\n");
            QVERIFY(!QFileInfo::exists(s.backups));
        });
    }
    void P_another_backup_runs() {
        ready([](Site &s) {
            folder(s.backups);
            Rig::write(s.backups + "/.backup-" + QString(32, 'a') + ".part", "running");
            const int lock = ::open(QFile::encodeName(s.backups).constData(),
                                    O_RDONLY | O_DIRECTORY | O_CLOEXEC);
            const auto release = qScopeGuard([lock] { ::close(lock); });
            require(::flock(lock, LOCK_EX | LOCK_NB) == 0, "Another process holds the lock");
            s.refused(s.make(), "Another backup is running. Try again later.\n");
        });
    }
    void Q_disk_full() {
        ready([](Site &s) {
            const auto measured = s.r.dir.filePath("measured");
            (void)sql::Observer(s.r.db).rows("VACUUM INTO '" + measured + "'");
            const rlim_t size = QFileInfo(measured).size();
            const auto prior = saved(s, s.make());
            require(size > 0 && quint64(prior.image.size()) == size, "The image has that size");
            next_second(); // The name is free, so that only the limit is left as a reason.
            const auto limited = s.make({}, [size] {
                const rlimit wanted{size, size};
                rlimit now{};
                if (setrlimit(RLIMIT_FSIZE, &wanted) != 0 || getrlimit(RLIMIT_FSIZE, &now) != 0 ||
                    now.rlim_cur != size || std::signal(SIGXFSZ, SIG_DFL) == SIG_ERR)
                    _exit(126);
            });
            s.refused(limited, "Could not save the backup. Check the free space.\n");
        });
    }
    // #1875: only a sound and complete backup of a copy that still waits adds the line.
    void R_waiting_restored_copy() {
        ready([](Site &s) {
            restored_in_place(s.r.db);
            const auto recovery = s.r.dir.filePath("backup-recovery.key"),
                       settings = s.r.dir.filePath("settings"), broken = s.r.dir.filePath("broken");
            keys::KeyFixture::write(QFile::encodeName(recovery),
                                    "SBKR\1" + s.pair.open + s.pair.secret);
            const auto check = [&](const QString &path, int code, const QByteArray &out,
                                   const QByteArray &err = {}) {
                ended(run({"check-backup", path, "--recovery-key", recovery}), code, out, err);
            };
            const QByteArray opens = "Your recovery key opens this backup file. ",
                             again = opens + "This backup can be read again.\n";
            const auto waiting = saved(s, s.make());
            check(waiting.path, 0, again + "Restored copy requires Recovery review.\n");
            auto archive = waiting.archive;
            archive.back() = char(archive.back() ^ 1);
            Rig::write(broken, archive);
            check(broken, 1, {}, "The backup is damaged or the key is wrong.\n");
            require(QFile::rename(s.r.file, settings), "The configuration file is gone");
            check(saved(s, s.make(), 2, no_file).path, 2,
                  opens + "The database inside was not checked.\nThis backup is incomplete.\n" +
                      no_file);
            require(QFile::rename(settings, s.r.file), "The configuration file is back");
            const auto changed = [&](const QString &update) {
                sql::corrupt(s.r.db, {update});
                next_second();
                return saved(s, s.make()).path;
            };
            check(changed("UPDATE subathon_restores SET decision_ref=X'44',actor_ref=X'41',"
                          "decided_utc_ms=5"),
                  0, again);
            check(changed("INSERT INTO subathon_rule_chain_clearances SELECT marker_ref,X'44' FROM "
                          "subathon_restore_markers"),
                  0, again);
            // Cleared without a decision contradicts itself.
            check(changed("UPDATE subathon_restores SET decision_ref=NULL,actor_ref=NULL,"
                          "decided_utc_ms=NULL"),
                  1, {}, "The database or its saved settings could not be verified.\n");
        });
    }
    void S_unfinished_file_of_an_earlier_run() {
        ready([](Site &s) {
            folder(s.backups);
            const auto part = [&](const QString &random) {
                const auto path = s.backups + "/.backup-" + random + ".part";
                keys::KeyFixture::write(QFile::encodeName(path), "unfinished");
                return path;
            };
            const auto old = part(QString(32, 'a'));
            (void)part(QString(32, 'A'));
            (void)part(QString(31, 'a'));
            (void)saved(s, s.make(), 0, {}, old);
            QVERIFY(!QFileInfo::exists(old));
        });
    }
    void W_option_of_Qt() {
        ready([](Site &s) {
            s.refused(s.make({"-qmljsdebugger=port:1"}),
                      "Run subathon-server make-backup --configuration FILE --database DB "
                      "[--credential-key FILE].\n");
            QVERIFY(!QFileInfo::exists(s.backups));
        });
    }
    void X_store_without_its_configuration() {
        row([] {
            Site s;
            s.r.started(false);
            s.set_key();
            s.refused(s.make(), "The database cannot be backed up. It is damaged or belongs to "
                                "another version of the server.\n");
        });
    }
    void Y_damaged_history() {
        ready([](Site &s) {
            const QByteArray damaged = "backups/key-history is damaged or not safe. Nothing was "
                                       "saved. Inspect the file.\n";
            (void)saved(s, s.make());
            const auto sound = content(s.history);
            require(QFile::resize(s.history, QFileInfo(s.history).size() - 1), "One byte is lost");
            next_second();
            s.refused(s.make(), damaged);
            Rig::write(s.history, "20260231" + sound.sliced(8)); // A date that does not exist.
            s.refused(s.make(), damaged);
        });
    }
    // #1872: the examples table of the identified requests.
    void R01_manual_with_an_identity() {
        requested([](Requests &s) {
            (void)s.provisioned(s.credential_key);
            s.key = QStringList{"--credential-key", s.credential_key};
            const auto path = s.made(s.ask("manual", 1), 1, 1, "manual");
            const auto recovery = s.r.dir.filePath("backup-recovery.key");
            keys::KeyFixture::write(QFile::encodeName(recovery),
                                    "SBKR\1" + s.pair.open + s.pair.secret);
            ended(run({"check-backup", path, "--recovery-key", recovery}), 0,
                  "Your recovery key opens this backup file. This backup can be read again.\n", {});
        });
    }
    void R02_same_request_and_other_content() {
        requested([](Requests &s) {
            const auto other = s.r.dir.filePath("other.key");
            (void)s.provisioned(s.credential_key);
            (void)s.provisioned(other, 'B');
            s.key = QStringList{"--credential-key", s.credential_key};
            const auto first = s.ask("manual", 1);
            (void)s.made(first, 1, 1, "manual");
            s.answered(s.ask("manual", 1), 0, first.out);
            const QByteArray conflict = "This ID belongs to another request. Nothing was changed. "
                                        "Use a new ID.\n";
            s.answered(s.ask("pre-upgrade", 1), 1, conflict);
            s.key = QStringList{"--credential-key", other};
            s.answered(s.ask("manual", 1), 1, conflict);
        });
    }
    void R03_archive_deleted_or_changed() {
        for (const bool deleted : {true, false})
            requested([deleted](Requests &s) {
                const auto path = s.made(s.ask("manual", 1), 1, 1, "manual");
                if (deleted)
                    require(QFile::remove(path), "The archive is deleted");
                else
                    flip(path, QFileInfo(path).size() / 2);
                s.answered(s.ask("manual", 1), 1,
                           "The backup of this request is missing or was changed later. This "
                           "command changed nothing. Use a new ID.\n");
            });
    }
    void R04_stopped_before_the_result() {
        requested([](Requests &s) {
            (void)s.place(1, 1, "14", "20260101T000000Z", "pending");
            keys::KeyFixture::write(
                QFile::encodeName(s.backups + "/.backup-" + QString(32, 'a') + ".part"),
                "unfinished");
            s.answered(s.ask("automatic", 1), 1, "Backup result uncertain.\n");
        });
    }
    // The image is larger than the limit, so the capture itself cannot end. The history is written
    // only after it.
    void R05_disk_full_during_the_capture() {
        requested([](Requests &s) {
            const auto measured = s.r.dir.filePath("measured");
            (void)sql::Observer(s.r.db).rows("VACUUM INTO '" + measured + "'");
            const rlim_t half = QFileInfo(measured).size() / 2;
            require(half > 65536, "The records and side files fit in the limit");
            const auto limited = s.ask("manual", 1, {}, [half] {
                const rlimit wanted{half, half};
                rlimit now{};
                if (setrlimit(RLIMIT_FSIZE, &wanted) != 0 || getrlimit(RLIMIT_FSIZE, &now) != 0 ||
                    now.rlim_cur != half || std::signal(SIGXFSZ, SIG_DFL) == SIG_ERR)
                    _exit(126);
            });
            ended(limited, 1, {}, no_space);
            const auto text = content(s.record(1));
            const auto stamp = text.split('\n').value(5);
            QVERIFY(stamp >= s.begun && stamp <= utc());
            QVERIFY(text == record_of(s.head(1, 1, "manual", {}, stamp, "failed") +
                                      QByteArrayList{no_space.chopped(1)}));
            QVERIFY(s.stage_empty() && !QFileInfo::exists(s.history));
            QCOMPARE(QDir(s.backups).entryList(QDir::Files | QDir::Hidden | QDir::System),
                     QStringList());
            s.answered(s.ask("manual", 1), 1, no_space);
        });
    }
    void R06_incomplete_removes_nothing() {
        requested([](Requests &s) {
            for (const int n : {1, 2})
                (void)s.made(s.ask("automatic", n), n, n, "automatic", "14");
            require(QFile::remove(s.r.file), "The configuration file is gone");
            const auto path =
                s.made(s.ask("automatic", 3, {"--keep", "1"}), 3, 3, "automatic", "1", 2);
            s.answered(s.ask("automatic", 3, {"--keep", "1"}), 2,
                       first_line(QFileInfo(path).fileName().toLatin1(), 2));
        });
    }
    void R07_fifteen_automatic_copies() {
        requested([](Requests &s) {
            (void)s.made(s.ask("manual", 101), 101, 1, "manual");
            (void)saved(s, s.make(), 0);
            (void)s.made(s.ask("pre-upgrade", 102), 102, 2, "pre-upgrade");
            const auto away = s.r.file + ".away";
            require(QFile::rename(s.r.file, away), "The configuration file is away");
            (void)s.made(s.ask("automatic", 103), 103, 3, "automatic", "14", 2);
            require(QFile::rename(away, s.r.file), "The configuration file is back");
            (void)s.place(104, 4, "14", "20260101T000000Z", "pending");
            keys::KeyFixture::write(
                QFile::encodeName(s.backups + "/backup-20260101T000000Z-" + id(105) + ".sbke"),
                "foreign");
            QString first;
            for (int n = 1; n <= 15; ++n) {
                const auto path = s.made(s.ask("automatic", n), n, 4 + n, "automatic", "14", 0,
                                         n == 15 ? first : QString());
                if (n == 1)
                    first = path;
            }
            QVERIFY(!QFileInfo::exists(first) && QFileInfo::exists(s.record(1)));
        });
    }
    void R08_unproven_copies_neither_count_nor_go() {
        for (const int change : {0, 1, 2, 3, 4}) // The last two on the third copy.
            requested([change](Requests &s) {
                QStringList paths;
                for (const int n : {1, 2, 3})
                    paths << s.made(s.ask("automatic", n), n, n, "automatic", "14");
                const auto other = s.r.dir.filePath("other");
                if (change == 0)
                    flip(paths[0], QFileInfo(paths[0]).size() / 2);
                else if (change == 1)
                    require(QFile::rename(paths[0], other) && QFile::link(other, paths[0]),
                            "A link in place of the archive");
                else if (change == 3)
                    flip(paths[2], QFileInfo(paths[2]).size() / 2);
                else if (change == 4)
                    require(QFile::remove(paths[2]), "The third archive is deleted");
                else
                    require(::link(QFile::encodeName(paths[0]).constData(),
                                   QFile::encodeName(other).constData()) == 0,
                            "A second name of the archive");
                (void)s.made(s.ask("automatic", 4, {"--keep", "2"}), 4, 4, "automatic", "2", 0,
                             change < 3 ? paths[1] : paths[0]);
            });
    }
    void R09_number_and_store_decide() {
        requested([](Requests &s) {
            const auto older = s.place(1, 1, "2", "20260103T000000Z");
            (void)s.place(2, 2, "2", "20260102T000000Z");
            (void)s.place(3, 3, "2", "20260101T000000Z", "complete", "J");
            (void)s.made(s.ask("automatic", 4, {"--keep", "2"}), 4, 4, "automatic", "2", 0, older);
        });
    }
    void R10_damaged_record() {
        requested([](Requests &s) {
            (void)s.made(s.ask("automatic", 1), 1, 1, "automatic", "14");
            flip(s.record(1), QFileInfo(s.record(1)).size() - 2);
            s.answered(s.ask("automatic", 1), 1,
                       "The record of this request is damaged or not safe. Nothing was changed. "
                       "Use a new ID.\n");
            (void)s.made(s.ask("automatic", 2, {"--keep", "1"}), 2, 1, "automatic", "1");
        });
    }
    void R11_stopped_store_before_an_upgrade() {
        requested([](Requests &s) {
            const auto key = s.provisioned(s.credential_key);
            s.key = QStringList{"--credential-key", s.credential_key};
            require(s.r.launch().status == Status::ready, "The server runs");
            ended(s.ask("pre-upgrade", 1), 1, {}, "Stop the server first.\n");
            QVERIFY(!QFileInfo::exists(s.record(1)));
            s.r.stop();
            (void)s.made(s.ask("pre-upgrade", 1), 1, 1, "pre-upgrade");
            // A plain writer takes no lock. It keeps its committed frames in the WAL.
            SqliteWriter live;
            require(live.open(s.r.db) == StorageError::none, "A store that is held open");
            sql::run(live, [&](SqliteWorkContext context) -> QVariant {
                auto session = context.begin();
                put(session, key, "a");
                session.commit();
                return 1;
            });
            (void)s.made(s.ask("pre-upgrade", 2), 2, 2, "pre-upgrade");
            QVERIFY(QFileInfo(s.r.db + "-wal").size() > 32); // The record has its hash.
        });
    }
    void R12_start_while_the_store_is_locked() {
        requested([](Requests &s) {
            const int lock = ::open(QFile::encodeName(s.r.db + ".lock").constData(),
                                    O_RDWR | O_CREAT | O_CLOEXEC, 0600);
            require(lock >= 0 && ::flock(lock, LOCK_EX | LOCK_NB) == 0, "The store is locked");
            const auto refused = s.r.launch().status;
            s.r.stop();
            ::close(lock);
            QCOMPARE(refused, Status::store_refused);
            QCOMPARE(s.r.launch().status, Status::ready);
            s.r.stop();
            QCOMPARE(info_of(s.r.db + ".lock").st_mode, mode_t(S_IFREG | 0600));
        });
    }
    void R13_malformed_requests() {
        requested([](Requests &s) {
            const auto good = id(1);
            const QStringList malformed[]{
                {"--kind", "manual", "--request", good.chopped(1)},
                {"--kind", "manual", "--request", good.chopped(1) + 'A'},
                {"--kind", "automatic", "--request", good, "--keep", "0"},
                {"--kind", "automatic", "--request", good, "--keep", "366"},
                {"--kind", "manual", "--request", good, "--keep", "14"},
                {"--kind", "manual"},
                {"--kind", "weekly", "--request", good}};
            for (const auto &more : malformed) {
                s.refused(s.make(more),
                          "Run subathon-server make-backup --configuration FILE --database DB "
                          "[--credential-key FILE] --kind manual|automatic|pre-upgrade --request "
                          "ID [--keep K]. ID is 32 lowercase hex digits. K is 1 to 365 and only "
                          "for automatic.\n");
                QVERIFY(!QFileInfo::exists(s.backups));
            }
        });
    }
    // #1887: the examples table of the lock file beside the store.
    // #738: the store of an older server, with and without an identity, gets no backup and no WAL.
    // What an earlier request saved is still answered.
    void R14_older_store() {
        requested([](Requests &s) {
            const auto first = s.ask("manual", 1);
            require(first.code == 0, "PREREQUISITE: a backup of the current store");
            sql::corrupt(s.r.db, to_format_1());
            const auto stored = [&s] {
                return QList{content(s.r.db),
                             QByteArray::number(QFileInfo::exists(s.r.db + "-wal"))};
            };
            const auto before = stored();
            const auto backups = [&s] { return QDir(s.backups).entryList({"*.sbke"}); };
            const auto one = backups();
            for (const bool identified : {true, false}) {
                const auto run = identified ? s.ask("pre-upgrade", 2) : s.make();
                require(run.code == 1 && run.out.isEmpty() && run.err == failure::bad_database,
                        "The refusal names another version");
                require(stored() == before && backups() == one && one.size() == 1 &&
                            s.stage_empty(),
                        "The store keeps its bytes and gets no WAL, and no archive is new");
            }
            const auto again = s.ask("manual", 1);
            require(again.code == 0 && again.out == first.out && stored() == before,
                    "The stored answer of the first request");
        });
    }
    void L1_wider_rights_are_set_back() {
        locked([](Locked &s) {
            const auto good = s.entry();
            int n = 0;
            for (const mode_t mode : {0644, 0666}) {
                s.rights(mode);
                QCOMPARE(s.served(), good);
                s.rights(mode);
                const auto run = s.ask("pre-upgrade", ++n);
                s.earlier[s.lock] = good;
                (void)s.made(run, n, n, "pre-upgrade");
            }
        });
    }
    void L2_second_link() {
        locked([](Locked &s) {
            s.rights(0644);
            (void)s.second_link();
            const QByteArray line =
                "The lock file beside the database has a second link. Nothing was changed.";
            s.refused_at_both(line, line);
        });
    }
    void L3_second_link_removed() {
        locked([](Locked &s) {
            const auto good = s.entry();
            s.rights(0644);
            const auto other = s.second_link();
            (void)s.ask("pre-upgrade", 1);
            require(QFile::remove(other), "The second name goes");
            QCOMPARE(s.served(), good);
            (void)s.made(s.ask("pre-upgrade", 1), 1, 1, "pre-upgrade");
        });
    }
    // Green before #1887 too: the arguments are refused before the lock (decision 1887.2).
    void L4_folder_that_does_not_exist() {
        row([] {
            Locked s;
            const auto empty = s.r.dir.filePath("empty");
            folder(empty);
            const auto start = s.start(s.r.dir.filePath("missing/store"), empty);
            QVERIFY(start.code == 1 && !start.err.contains("store.refused"));
            QVERIFY(
                ('\n' + start.err)
                    .endsWith("\nExpected --configuration FILE --database FILE --installation ID "
                              "--runtime-directory DIR [--credential-key FILE]\n"));
            QVERIFY(QDir(empty).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden |
                                        QDir::System));
        });
    }
    void L5_held_by_another_process() {
        locked([](Locked &s) {
            const Lock other(s.lock);
            require(other.taken, "This process holds the lock");
            s.refused_at_both("Another process holds the lock file beside the database.",
                              "Stop the server first.");
        });
    }
    void L6_correct_file_and_new_store() {
        row([] {
            Locked s;
            s.fresh();
            const auto first = info_of(s.lock);
            QCOMPARE(first.st_mode, mode_t(S_IFREG | 0600));
            (void)s.served();
            const auto then = info_of(s.lock);
            QVERIFY(then.st_ino == first.st_ino && then.st_ctim.tv_sec == first.st_ctim.tv_sec &&
                    then.st_ctim.tv_nsec == first.st_ctim.tv_nsec);
        });
    }
    void L7_no_usable_file() {
        for (const int kind : {0, 1, 2})
            locked([kind](Locked &s) {
                if (kind == 0) {
                    s.rights(0400);
                } else {
                    require(QFile::remove(s.lock), "The lock file is gone");
                    const auto target = s.r.dir.filePath("target");
                    if (kind == 1)
                        folder(s.lock);
                    else
                        keys::KeyFixture::write(QFile::encodeName(target), "target", 0644);
                    require(kind == 1 || QFile::link(target, s.lock), "A link in its place");
                }
                const QByteArray line = "The lock file beside the database cannot be used.";
                s.refused_at_both(line, line);
            });
    }
    void L8_link_to_a_missing_database() {
        row([] {
            Locked s;
            const auto link = s.r.db, target = s.r.dir.filePath("target/store");
            folder(s.r.dir.filePath("target"));
            require(QFile::link(target, link), "The database path is a link");
            s.start_refused("The path of the database cannot be resolved.");
            s.r.db = target;
            s.fresh();
            require(QFile::remove(target + ".lock"), "A valid store without its lock file");
            s.r.db = link;
            (void)s.served();
            QVERIFY(QFileInfo::exists(target + ".lock") && !QFileInfo::exists(link + ".lock"));
        });
    }
    // Two servers on one store would run two clocks. This build has no Host, so a server that
    // gets the store ends with host.unavailable.
    void L9_second_server() {
        locked([](Locked &s) {
            s.runtime = s.r.dir.filePath("runtime");
            folder(s.runtime);
            require(s.r.launch().status == Status::ready, "The first server runs");
            s.start_refused("Another process holds the lock file beside the database.");
            bool committed = false;
            const auto work = [](SqliteWorkContext context) -> QVariant {
                context.begin().commit();
                return 1;
            };
            require(s.r.program->enqueue(work,
                                         [&](const auto &result) {
                                             committed = result.transaction == Tx::committed;
                                         }) == StorageError::none &&
                        QTest::qWaitFor([&] { return committed; }, 10000),
                    "The first server goes on");
            s.r.stop();
            const auto after = s.start(s.r.db);
            QVERIFY(after.err.endsWith("host.unavailable\n") && !after.err.contains("store."));
        });
    }
    // #1873: the examples table of the daily automatic backup, first the command.
    void D01_first_backup_and_a_restart() {
        daily([](Daily &s) {
            s.saves(s.every(9), 9, 1);
            const auto u = s.stamp(9), line = first_line(s.line(9, 7), 0);
            s.answered(s.every(10), 0, facts(u, "none", later(u, day)));
            s.answered(s.every(9, 1), 0, line + facts(u, "none", later(u, 3600)));
            s.answered(s.every(9, 8760), 0, line + facts(u, "none", later(u, 365 * day)));
        });
    }
    void D02_not_due_changes_nothing() {
        for (const bool bare : {false, true})
            row([bare] {
                Daily s;
                s.fresh();
                if (bare)
                    s.key = QStringList{"--credential-key", s.r.dir.filePath("missing.key")};
                else
                    s.set_key();
                const auto t = utc();
                (void)s.place(1, 1, "14", t);
                keys::KeyFixture::write(
                    QFile::encodeName(s.backups + "/.backup-" + QString(32, 'a') + ".part"),
                    "unfinished");
                s.answered(s.every(9), 0, facts(t, "none", later(t, day)));
                QVERIFY(!QFileInfo::exists(s.backups + "/stage"));
            });
    }
    void D03_five_minutes_before() {
        daily([](Daily &s) {
            (void)s.place(1, 1, "14", jan(2));
            (void)s.place(2, 2, "14", jan(1));
            for (const auto &[early, due] :
                 {std::pair{301, false}, std::pair{300, true}, std::pair{299, true}})
                s.decides(later(jan(2), -early), due, facts(jan(1), "none", jan(2)));
        });
    }
    void D04_incomplete_counts_and_failed_does_not() {
        daily([](Daily &s) {
            require(QFile::remove(s.r.file), "The configuration file is gone");
            s.saves(s.every(9), 9, 1, 2);
            const auto u = s.stamp(9);
            s.answered(s.every(10), 0, facts("none", u + " incomplete", later(u, day)));
        });
        daily([](Daily &s) {
            (void)s.place(1, 1, "14", jan(1));
            s.write(2, s.head(2, 2, "automatic", "14", jan(2), "failed") << no_space.chopped(1));
            s.decides(jan(3), true, facts(jan(1), jan(2) + " failed", jan(2)));
            (void)s.place(3, 3, "14", jan(3), "pending");
            s.decides(jan(3), true, facts(jan(1), jan(3) + " pending", jan(2)));
        });
    }
    void D05_clock_set_back_and_missed_days() {
        for (const auto &[capture, now, next, offset] :
             {std::tuple{jan(3), jan(2), jan(2), day},
              std::tuple{jan(1), jan(5), jan(2), -4 * day}}) {
            daily([&](Daily &s) {
                (void)s.place(1, 1, "14", capture);
                s.decides(now, true, facts(capture, "none", next));
            });
            daily([&](Daily &s) {
                (void)s.place(1, 1, "14", later(utc(), offset));
                s.saves(s.every(9), 9, 2);
                const auto u = s.stamp(9);
                s.answered(s.every(10), 0, facts(u, "none", later(u, day)));
            });
        }
    }
    void D06_records_that_do_not_count() {
        daily([](Daily &s) {
            const auto t = utc();
            auto other = s.complete(1, "automatic", "14", t);
            other[4] = hash_of({"automatic", "14", "other", QFile::encodeName(s.r.file), {}});
            other[10] = hash_of({"I", "other"});
            s.write(1, other);
            s.write(2, s.complete(2, "manual", {}, t));
            s.write(3, s.complete(3, "pre-upgrade", {}, t) << hash_of({}) << "-");
            s.write(4, s.complete(4, "automatic", "14", t));
            flip(s.record(4), QFileInfo(s.record(4)).size() - 2);
            auto unknown = s.complete(5, "automatic", "14", t);
            unknown[0] = "2";
            s.write(5, unknown);
            s.write(6, s.complete(6, "automatic", "14", t), 0644);
            require(QFile::remove(s.r.file), "The configuration file is gone");
            s.saves(s.every(9), 9, 4, 2);
            const auto u = s.stamp(9);
            ended(s.every(4), 1, facts("none", u + " incomplete", later(u, day)),
                  "The record of this request is damaged or not safe. Nothing was changed. Use a "
                  "new ID.\n");
            QVERIFY(s.entries() == s.earlier);
        });
    }
    void D07_facts_after_a_refusal() {
        const auto unknown = facts("unknown", "unknown", "unknown");
        daily([&](Daily &s) {
            (void)s.place(1, 1, "14", utc());
            const Lock held(s.backups);
            require(held.taken, "Another process holds the lock");
            ended(s.every(9), 1, unknown, "Another backup is running. Try again later.\n");
            QVERIFY(s.entries() == s.earlier);
        });
        daily([&](Daily &s) {
            (void)s.place(1, 1, "14", utc());
            require(::chmod(QFile::encodeName(s.backups).constData(), 0755) == 0, "Mode");
            ended(s.every(9), 1, unknown, failure::unsafe_backups);
            QVERIFY(s.entries() == s.earlier);
        });
        row([] {
            Daily s;
            s.fresh();
            const auto run = s.every(9);
            const auto now = run.out.right(17).trimmed();
            ended(run, 1, facts("none", "none", now),
                  "No public key is saved. Run subathon-server set-backup-key first.\n");
            QVERIFY(now >= s.begun && now <= utc());
            s.set_key();
            s.saves(s.every(10), 10, 1);
        });
    }
    void D08_malformed_hours() {
        daily([](Daily &s) {
            const QStringList automatic{"--kind", "automatic", "--request", id(1)};
            const QStringList malformed[]{
                {"--kind", "manual", "--request", id(1), "--every", "24"},
                {"--kind", "pre-upgrade", "--request", id(1), "--every", "24"},
                automatic + QStringList{"--every", "0"},
                automatic + QStringList{"--every", "8761"},
                automatic + QStringList{"--every", "01"},
                automatic + QStringList{"--every"},
                automatic + QStringList{"--every", "24", "--every", "24"}};
            for (const auto &more : malformed) {
                s.refused(s.make(more),
                          "Run subathon-server make-backup --configuration FILE --database DB "
                          "[--credential-key FILE] --kind manual|automatic|pre-upgrade --request "
                          "ID [--keep K]. ID is 32 lowercase hex digits. K is 1 to 365 and only "
                          "for automatic.\n");
                QVERIFY(!QFileInfo::exists(s.backups));
            }
        });
    }
    // The schedule of the server, with a wake of its own and a helper in place of the program.
    void D09_what_the_server_starts() {
        const int inherited = ::fcntl(STDERR_FILENO, F_DUPFD, 200);
        const auto close = qScopeGuard([inherited] { ::close(inherited); });
        QCOMPARE(inherited, 200);
        const std::array names{"LD_LIBRARY_PATH", "QT_PLUGIN_PATH"};
        const std::array old{qgetenv(names[0]), qgetenv(names[1])};
        const auto restore = qScopeGuard([&] {
            for (const int i : {0, 1})
                old[i].isEmpty() ? qunsetenv(names[i]) : qputenv(names[i], old[i]);
        });
        for (const bool key : {true, false})
            row([&] {
                const QStringList credential{"--credential-key", "keys/c.key"};
                for (const auto *name : names)
                    key ? qputenv(name, "/synthetic") : qunsetenv(name);
                Served s(QStringList{"--runtime-directory", "R", "--database", "state/db"} +
                         (key ? credential : QStringList()) +
                         QStringList{"--installation", "I", "--configuration", "etc/s.json"});
                s.helper("0", facts(jan(1), "none", jan(2)));
                QCOMPARE(s.started, 0);
                s.settles();
                s.settles();
                const auto seen =
                    QString::fromUtf8(content(s.wake.dir.filePath("seen"))).split('\n');
                QStringList expected{"make-backup", "--configuration", "etc/s.json", "--database",
                                     "state/db"};
                expected += (key ? credential : QStringList()) +
                            QStringList{"--kind",  "automatic", "--request",     "", "--keep", "14",
                                        "--every", "24",        "LC_ALL=C.UTF-8"};
                if (key)
                    expected << "LD_LIBRARY_PATH=/synthetic" << "QT_PLUGIN_PATH=/synthetic";
                expected << "True" << "True";
                const auto at = expected.indexOf(""), size = expected.size();
                const QStringList ids{seen.value(at), seen.value(size + at)};
                for (const auto &one : ids)
                    QVERIFY(QRegularExpression(R"(\A[0-9a-f]{32}\z)").match(one).hasMatch());
                QVERIFY(ids[0] != ids[1]);
                auto both = expected + expected + QStringList{""};
                both[at] = ids[0];
                both[size + at] = ids[1];
                QCOMPARE(seen, both);
            });
    }
    void D10_what_the_log_gets() {
        // A child that ends normally without a word, from the first run on.
        row([] {
            Served s;
            int run = 0;
            for (const auto &[code, lines] : {std::pair{"1", ""}, std::pair{"1", ""},
                                              std::pair{"1", "\n\n"}, std::pair{"0", ""}}) {
                s.helper(code, lines, lines);
                s.log.clear();
                s.settles();
                require(s.log.holds(QByteArray("Backup ended without a message (exit code ") +
                                        code + ").\n",
                                    QtWarningMsg),
                        QString("Run %1 logs: '%2'").arg(++run).arg(QString::fromUtf8(s.log.text)));
            }
        });
        row([] {
            Served s;
            const auto skip = facts(jan(1), "none", jan(2)), saved = first_line("b.sbke", 0),
                       partial = first_line("b-incomplete.sbke", 2),
                       second = facts(jan(1), jan(2) + " incomplete", jan(3)),
                       third = facts(jan(1), jan(2) + " failed", jan(2));
            const auto logs = [&](const QByteArray &code, const QByteArray &out,
                                  const QByteArray &err, const QByteArray &expected,
                                  QtMsgType type = QtInfoMsg) {
                s.helper(code, out, err);
                s.log.clear();
                s.settles();
                require(s.log.holds(expected, type), "The log holds: " + s.log.text.toStdString());
            };
            logs("0", skip, {}, skip);
            logs("0", skip, {}, {});
            logs("0", saved + skip, {}, saved + skip);
            logs("2", partial + second, {}, partial + second);
            logs("1", third, no_space, third + no_space);
            const auto x = QByteArray(256, 'x');
            logs("1", {}, x + '\n', x + '\n');
            for (const auto &bad : {x + "x\n", QByteArray("a\x1b[1mb\n")})
                logs("1", {}, bad, "Backup output refused.\n", QtWarningMsg);
        });
    }
    void D11_not_started_and_crashed() {
        for (const bool missing : {true, false})
            row([missing] {
                Served s({}, missing ? "/nonexistent/program" : QString());
                s.helper("crash");
                s.settles();
                QCOMPARE(s.failed, missing ? 1 : 0);
                QCOMPARE(s.log.text,
                         missing ? "Backup could not be started.\n" : "Backup crashed.\n");
            });
    }
    void D12_stop_before_the_writer_closes() {
        for (const bool active : {false, true})
            row([active] {
                Rig r;
                require(r.launch().status == Status::ready, "The server runs");
                const auto free = [&r] { return Lock(r.db + ".lock").taken; };
                int prior = 0, finished_before = -1, drained = 0;
                bool waits = false, locked = false, open = false;
                Served s;
                s.helper("pause");
                const auto drain =
                    BackupSchedule::drain(s.schedule, [&](std::function<void()> next) {
                        ++prior;
                        finished_before = s.finished;
                        locked = !free();
                        r.program->stop(std::move(next));
                    });
                const auto stop = [&] {
                    for (int i = 0; i < 2; ++i) {
                        s.schedule->stop();
                        drain([&] {
                            ++drained;
                            open = free();
                        });
                    }
                    waits = prior == 0 && s.finished == 0;
                };
                if (active) {
                    QObject::connect(s.child, &QProcess::started, s.child, stop);
                    s.fire();
                } else {
                    stop();
                }
                require(QTest::qWaitFor([&] { return drained > 0; }, 10000), "The drain ends");
                QCOMPARE(waits, active);
                QCOMPARE(finished_before, active ? 1 : 0);
                QCOMPARE(s.started, active ? 1 : 0);
                QVERIFY(prior == 1 && drained == 1 && locked && open && !s.wake.wake);
                QCOMPARE(s.log.text, active ? "Backup ended with the server.\n" : "");
            });
    }
    void D13_one_hour() {
        row([] {
            Served s;
            s.helper("pause");
            QObject::connect(s.child, &QProcess::started, s.child, [&s] { s.fire(); });
            s.settles();
            QVERIFY(s.started == 1 && s.finished == 1 &&
                    s.child->exitStatus() == QProcess::CrashExit);
            s.schedule->stop();
            QVERIFY(!s.wake.wake);
            QCOMPARE(s.log.text, "Backup stopped after one hour.\n");
        });
    }
    void D14_beside_the_active_writer() {
        row([] {
            struct : ReferenceClockSampler {
                qint64 now = 0;
                ReferenceClockSampleResult sample() override {
                    return ReferenceClockSample{now, 60000 + now};
                }
            } clock;
            Daily s;
            s.r.started();
            api009a_seed::commit(s.r.db, [](const SqliteWorkSession &session) {
                (void)session.execute(
                    {"WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<256) "
                     "INSERT INTO main.subathon_retained_configurations "
                     "SELECT CAST('large-'||i AS BLOB),zeroblob(262144) FROM n",
                     {}});
            });
            require(QFileInfo(s.r.db).size() >= 64 << 20, "A store of 64 MiB");
            s.set_key();
            Rig live;
            Program program(clock, s.r, live);
            const QStringList launch{
                "--configuration", s.r.file, "--database",          s.r.db,
                "--installation",  "I",      "--runtime-directory", s.r.dir.path()};
            auto status = Status::unavailable;
            program.start(launch, [&](const Startup &startup) { status = startup.status; });
            require(QTest::qWaitFor([&] { return status == Status::ready; }, 10000), "Ready");
            Served served(launch, SUBATHON_SERVER_PROGRAM);
            int commits = 0;
            bool sound = true, done = false;
            // The n-th wake of the clock and then a transaction of the server.
            std::function<void(int)> next = [&](int n) {
                const int beats = std::min(n, 3);
                if (n <= 3) {
                    sound = sound && live.wake;
                    if (!live.wake)
                        return;
                    clock.now = 1000 * n;
                    live.delay = -1;
                    std::exchange(live.wake, {})();
                }
                const auto slot = std::make_shared<SqlRow>();
                const auto work = [n, slot](SqliteWorkContext context) -> QVariant {
                    auto session = context.begin();
                    *slot = session.execute({"SELECT generation,revision,main_ms FROM "
                                             "main.subathon_clock_checkpoint",
                                             {}})[0];
                    (void)session.execute({"INSERT INTO main.subathon_retained_configurations "
                                           "VALUES(?,X'00')",
                                           {"small-" + QByteArray::number(n)}});
                    session.commit();
                    return 1;
                };
                const auto admitted =
                    program.enqueue(work, [&, n, beats, slot](const auto &result) {
                        sound = sound && result.transaction == Tx::committed &&
                                live.delay == 1000 &&
                                *slot == SqlRow{2 + beats, 2, 3600000 - 1000 * beats};
                        done = !sound || served.finished > 0;
                        if (!done) {
                            ++commits;
                            next(n + 1);
                        }
                    });
                sound = sound && admitted == StorageError::none;
            };
            QObject::connect(served.child, &QProcess::started, served.child, [&] { next(1); });
            s.begun = utc();
            served.settles(60000);
            require(QTest::qWaitFor([&] { return done; }, 10000), "The last commit comes back");
            bool closed = false;
            program.stop([&] { closed = true; });
            require(QTest::qWaitFor([&] { return closed; }, 10000), "Ordered shutdown");
            QVERIFY(sound);
            QVERIFY2(commits >= 3, QByteArray::number(commits));
            const auto records = QDir(s.requests).entryList(QDir::Files);
            QCOMPARE(records.size(), 1);
            const auto lines = content(s.requests + '/' + records[0]).split('\n');
            const auto u = lines.value(5);
            QVERIFY(lines.value(6) == "complete" && u >= s.begun && u <= utc());
            QCOMPARE(served.child->exitCode(), 0);
            QCOMPARE(served.log.text,
                     first_line(lines.value(7), 0) + facts(u, "none", later(u, day)));
        });
    }
    // #1894: a skip is quiet only with real dates. -1: all of them are real.
    void D15_dates_that_do_not_exist() {
        row([] {
            Served s;
            s.helper("0", facts(jan(1), "none", jan(2)));
            s.settles(); // The first run is never quiet.
            for (const int at : {-1, 0, 1, 2}) {
                std::array dates{jan(1), jan(2), jan(3)};
                if (at >= 0)
                    dates[at] = "20270230T120000Z";
                const auto lines = facts(dates[0], dates[1] + " failed", dates[2]);
                s.helper("0", lines);
                s.log.clear();
                s.settles();
                require(s.log.holds(at < 0 ? QByteArray() : lines, QtInfoMsg),
                        QString("With date %1 the log holds: ").arg(at) + s.log.text);
            }
        });
    }
    // #1874
    void B01_before_the_first_check() {
        for (int i = 0; i < 2; ++i)
            row([] {
                Served s;
                QVERIFY(s.schedule->status() == BackupStatus{});
                s.helper("0", facts(jan(1), "none", jan(2)));
                s.settles(); // The next schedule knows nothing of it.
            });
    }
    void B02_skips_and_a_backup() {
        row([] {
            Checked s;
            s.recovers();
            s.recovers();
            QCOMPARE(s.log.text, facts(jan(1), "none", jan(2))); // The second one is quiet.
            s.helper("0", first_line("b.sbke", 0) + facts(jan(2), "none", jan(3)));
            s.ends(Result::ok, {{{}, jan(2), {}, jan(3)}});
        });
    }
    void B03_failures_and_an_incomplete_backup() {
        row([] {
            Checked s;
            s.helper("1", facts("none", "none", jan(1)));
            s.ends(Result::failed, {{{}, {}, {}, jan(1)}});
            s.helper("2", first_line("b-incomplete.sbke", 2) +
                              facts("none", jan(2) + " incomplete", jan(3)));
            s.ends(Result::incomplete, {{{}, {}, {{jan(2), Reason::incomplete}}, jan(3)}});
            s.helper("1", facts("unknown", "unknown", "unknown"));
            s.ends(Result::failed);
            s.helper("1", facts(jan(1), jan(3) + " pending", jan(4)));
            s.ends(Result::failed, {{{}, jan(1), {{jan(3), Reason::pending}}, jan(4)}});
        });
    }
    void B04_a_success_after_a_recorded_failure() {
        row([] {
            Checked s;
            s.helper("1", facts(jan(1), jan(2) + " failed", jan(2)), no_space);
            s.ends(Result::failed, {{{}, jan(1), {{jan(2), Reason::failed}}, jan(2)}});
            s.helper("0", first_line("b.sbke", 0) + facts(jan(3), jan(2) + " failed", jan(4)));
            s.ends(Result::ok, {{{}, jan(3), {{jan(2), Reason::failed}}, jan(4)}});
        });
    }
    void B08_checks_without_readable_facts() {
        for (const auto &[end, result] :
             {std::pair{"missing", Result::start_failed}, std::pair{"crash", Result::crashed},
              std::pair{"pause", Result::timed_out}})
            row([end, result] {
                const bool missing = end == QByteArray("missing"),
                           pause = end == QByteArray("pause");
                Checked s({}, missing ? "/nonexistent/program" : QString());
                s.helper(end);
                bool ran = false;
                if (pause)
                    QObject::connect(
                        s.child, &QProcess::started, s.child,
                        [&] {
                            ran = s.schedule->status().running;
                            s.fire();
                        },
                        Qt::SingleShotConnection);
                s.ends(result);
                QCOMPARE(ran, pause);
                s.child->setProgram(s.wake.dir.filePath("helper"));
                s.recovers();
            });
        row([] {
            Checked s;
            s.recovers();
            s.helper("0", facts(jan(2), "none", jan(3)), QByteArray(257, 'x') + '\n');
            s.ends(Result::failed);
            s.recovers();
            for (const int at : {0, 1, 2}) {
                std::array dates{jan(2), jan(3), jan(4)};
                dates[at] = "20270230T120000Z";
                s.helper("0", facts(dates[0], dates[1] + " failed", dates[2]));
                s.ends(Result::failed);
                s.recovers();
            }
            s.helper("0", facts("unknown", "unknown", "unknown"));
            s.ends(Result::failed);
            s.recovers();
        });
    }
    // #1959, the settings of the owner (http-api-backups-v1.md §4). A child keeps its own.
    void E09_new_settings_start_with_the_next_child() {
        row([] {
            const QByteArray evening = "20270101T180000Z";
            QByteArray during; // The due time while the second child runs.
            BackupSettings lent;
            Checked s({"--configuration", "C", "--database", "D"}, {}, &lent);
            QObject::connect(s.child, &QProcess::started, s.child, [&] {
                lent.interval_hours = 6;
                lent.keep = 2;
                if (const auto &facts = s.schedule->status().facts)
                    during = facts->next_due;
            });
            for (const auto &due : {jan(2), evening}) {
                s.helper("0", first_line("b.sbke", 0) + facts(jan(1), "none", due));
                s.ends(Result::ok, {{{}, jan(1), {}, due}});
            }
            QCOMPARE(during, jan(2));
            QCOMPARE(s.started, 2);
            const auto seen = QString::fromUtf8(content(s.wake.dir.filePath("seen")));
            static const QRegularExpression child(
                R"(\n--request\n([0-9a-f]{32})\n--keep\n(\d+)\n--every\n(\d+)\n)");
            QStringList ids, pairs;
            for (const auto &one : child.globalMatch(seen)) {
                ids << one.captured(1);
                pairs << one.captured(2) + '/' + one.captured(3);
            }
            QCOMPARE(pairs, (QStringList{"14/24", "2/6"}));
            QVERIFY(ids[0] != ids[1]);
        });
    }
    void E10_one_history_for_every_number() {
        for (const auto &[keep, hours] : {std::pair{"2", 6}, std::pair{"14", 1}})
            daily([&](Daily &s) {
                const auto t = utc();
                (void)s.place(1, 1, "14", t);
                s.write(2, s.head(2, 2, "automatic", "365", t, "failed") << no_space.chopped(1));
                const auto run =
                    s.ask("automatic", 9, {"--keep", keep, "--every", QString::number(hours)});
                s.answered(run, 0, facts(t, t + " failed", later(t, hours * 3600)));
            });
    }
    void E11_a_smaller_number_waits_for_a_complete_backup() {
        requested([](Requests &s) {
            const QStringList two{"--keep", "2"};
            const auto oldest = s.made(s.ask("automatic", 1), 1, 1, "automatic", "14");
            (void)s.made(s.ask("manual", 2), 2, 2, "manual");
            (void)s.made(s.ask("pre-upgrade", 3), 3, 3, "pre-upgrade");
            (void)s.made(s.ask("automatic", 4), 4, 4, "automatic", "14");
            const auto away = s.r.file + ".away";
            require(QFile::rename(s.r.file, away), "The configuration file is away");
            (void)s.made(s.ask("automatic", 5, two), 5, 5, "automatic", "2", 2);
            require(QFile::rename(away, s.r.file), "The configuration file is back");
            (void)s.made(s.ask("automatic", 6, two), 6, 6, "automatic", "2", 0, oldest);
            QCOMPARE(QDir(s.requests).entryList(QDir::Files).size(), 6);
            s.answered(s.ask("automatic", 6), 1,
                       "This ID belongs to another request. Nothing was changed. Use a new ID.\n");
        });
    }
    void N07_a_manual_child() {
        row([] {
            Manual s;
            const auto saved = first_line("b.sbke", 0),
                       partial = first_line("b-incomplete.sbke", 2),
                       skip = facts(jan(1), "none", jan(2));
            s.ends(1, "0", saved, {}, "complete", saved);
            s.helper("0", skip);
            s.log.clear();
            s.settles();
            QCOMPARE(s.log.text, skip); // Still the first check of this run.
            QCOMPARE(s.state(1), "complete");
            const auto seen = QString::fromUtf8(content(s.wake.dir.filePath("seen"))).split('\n');
            const QString environment = "LC_ALL=C.UTF-8";
            const QStringList paths{"make-backup", "--configuration", "C", "--database", "D"};
            const auto manual = paths + QStringList{"--kind", "manual", "--request", id(1)};
            QCOMPARE(seen.first(seen.indexOf(environment)), manual);
            const auto second = seen.sliced(seen.lastIndexOf("make-backup"));
            const auto check =
                paths + QStringList{"--kind", "automatic", "--request", second.value(8),
                                    "--keep", "14",        "--every",   "24"};
            QCOMPARE(second.first(second.indexOf(environment)), check);
            QVERIFY(second.value(8) != id(1));
            s.ends(2, "2", partial, {}, "incomplete", partial);
            s.ends(3, "1", {}, no_space, "failed", no_space);
            s.ends(4, "crash", {}, {}, "failed", "Backup crashed.\n");
            s.child->setProgram("/nonexistent/program");
            s.ends(5, "0", {}, {}, "failed", "Backup could not be started.\n");
            QCOMPARE(s.state(4), "unknown"); // Only the last ID.
        });
    }
    void N08_a_manual_child_that_does_not_end() {
        row([] {
            Manual s;
            QObject::connect(s.child, &QProcess::started, s.child, [&s] {
                if (s.wake.wake) // None once the row has failed and its schedule goes.
                    s.fire();
            });
            s.ends(1, "pause", {}, {}, "failed", "Backup stopped after one hour.\n");
        });
        row([] {
            Manual s;
            s.helper("pause");
            int drained = 0;
            const auto drain = BackupSchedule::drain(
                s.schedule, [](const std::function<void()> &next) { next(); });
            QObject::connect(s.child, &QProcess::started, s.child, [&] {
                for (int i = 0; i < 2; ++i)
                    s.schedule->stop();
                drain([&] { ++drained; });
            });
            (void)s.start(1);
            require(QTest::qWaitFor([&] { return drained > 0; }, 10000), "The drain ends");
            QCOMPARE(s.log.text, "Backup ended with the server.\n");
            QCOMPARE(s.state(1), "refused");
            QVERIFY(!s.wake.wake);
            QCOMPARE(s.start(2), "refused");
            QVERIFY(drained == 1 && s.started == 1 && !s.wake.wake &&
                    s.child->state() == QProcess::NotRunning);
        });
        // The schedule goes with its child, whose end must not arm the wake again.
        row([] {
            Manual s;
            s.helper("pause");
            QCOMPARE(s.start(1), "running");
            require(QTest::qWaitFor([&] { return s.started == 1; }, 10000), "The child runs");
            s.schedule.reset();
            QVERIFY(!s.wake.wake);
        });
    }
    void N09_beside_an_automatic_check() {
        row([] {
            Manual s;
            const auto saved = first_line("b.sbke", 0);
            s.ends(1, "0", saved, {}, "complete", saved);
            s.helper("pause");
            s.fire();
            require(QTest::qWaitFor([&] { return s.started == 2; }, 10000), "The check runs");
            QCOMPARE(s.start(2), "busy");
            QCOMPARE(s.state(2), "unknown");
            QVERIFY(s.child->state() == QProcess::Running && s.schedule->status().running &&
                    s.wake.delay == 3600000);
            s.fire(); // Ends the check.
            s.waits(2);
            QCOMPARE(s.start(1), "complete");
            QVERIFY(s.child->state() == QProcess::NotRunning && s.started == 2 &&
                    s.wake.delay == 3600000);
        });
    }
    void N10_the_same_request_after_a_restart() {
        requested([](Requests &s) {
            const QStringList launch{"--configuration", s.r.file, "--database", s.r.db};
            s.earlier = s.entries();
            s.begun = utc();
            {
                Manual first(launch, SUBATHON_SERVER_PROGRAM);
                const auto began = first.start(1);
                first.waits(1, 60000);
                const auto records = QDir(s.requests).entryList(QDir::Files);
                QCOMPARE(records.size(), 1);
                QCOMPARE(content(s.requests + '/' + records[0]).split('\n').value(3), "manual");
                QCOMPARE(began, "running");
                QCOMPARE(first.state(1), "complete");
                (void)s.made({first.child->exitCode(), first.log.text, {}}, 1, 1, "manual");
            }
            const auto kept = s.entries();
            Manual second(launch, SUBATHON_SERVER_PROGRAM);
            QCOMPARE(second.state(1), "unknown");
            QCOMPARE(second.start(1), "running");
            second.waits(1, 60000);
            QCOMPARE(second.state(1), "complete");
            QVERIFY(s.entries() == kept);
        });
    }
    // #1842: the copy of the credential key, the message of `ended` and old unfinished files.
    void C1_only_the_backup_copies_the_key() {
        QVERIFY(!CopiesKey<credential_detail::RepositoryAccess>);
    }
    void C2_message_without_the_output() {
        QByteArray text; // The source location, ": " and the message.
        try {
            ended({2, "marker", {}}, 2, {}, {});
        } catch (const std::runtime_error &failure) {
            text = failure.what();
        }
        QVERIFY2(text.mid(text.indexOf(": ")) ==
                     ": Expected exit 2, got exit 2. stdout differs, stderr matches.",
                 "A failed comparison names the exit codes and the streams that differ");
    }
    // 30 + 65455 bytes leave 51 of the first frame of 65536, so the last key byte is in the next.
    void C3_frame_ends_inside_the_key() {
        ready([](Site &s) {
            const auto padded = s.r.bytes.leftJustified(65455, ' ');
            Rig::write(s.r.file, padded);
            (void)s.provisioned(s.credential_key);
            const auto b = saved(s, s.make({"--credential-key", s.credential_key}));
            QVERIFY(b.configuration == 1 && b.file.size() == 65455 && b.file == padded);
            QVERIFY(b.key.size() == 52 && b.key == content(s.credential_key) && b.unopened == 0);
        });
    }
    void C4_unfinished_files_that_cannot_go() {
        row([] {
            const QTemporaryDir dir;
            const Lock held(dir.path()); // Open since the folder was 0700.
            const auto rights = [name = QFile::encodeName(dir.path())](mode_t mode) {
                return ::chmod(name.constData(), mode) == 0;
            };
            const auto restore = qScopeGuard([&] { (void)rights(0700); });
            const auto part = [&](char digit) {
                return dir.filePath(".backup-" + QString(32, QChar(digit)) + ".part");
            };
            const auto old = part('a'), other = part('b'), upper = part('A');
            for (const auto &path : {old, upper})
                keys::KeyFixture::write(QFile::encodeName(path), "unfinished");
            folder(other);
            // No removal, no lookup, no list, and then everything.
            for (const mode_t mode : {0500, 0600, 0300, 0700}) {
                require(held.taken && rights(mode), "Mode");
                const bool removed = remove_unfinished(held.fd, dir.path());
                require(rights(0700), "Mode");
                require(removed == (mode == 0700), "Only the whole removal succeeds");
                require(QFileInfo::exists(old) == (mode != 0700) && QFileInfo(other).isDir() &&
                            QFileInfo(upper).isFile(),
                        "Only the owned file with the exact name goes");
            }
        });
    }
};
} // namespace

// For backup_check_tests.cpp (#1871): the archive, configuration file, credential key and image of
// one real backup for pair 1, made on a stopped store. It has not started yet and has no
// credentials, or it has started and has two. `before` changes the store or its files first.
std::array<QByteArray, 4> real_backup(bool started, const std::function<void(Rig &)> &before) {
    Site s;
    QStringList named;
    if (started) {
        s.r.started();
        const auto key = s.provisioned(s.credential_key);
        api009a_seed::commit(s.r.db, [&](const SqliteWorkSession &session) {
            put(session, key, "a");
            put(session, key, "b");
        });
        named = {"--credential-key", s.credential_key};
    } else {
        s.fresh();
    }
    s.set_key();
    if (before)
        before(s.r);
    const bool whole = QFileInfo::exists(s.r.file);
    const auto made = saved(s, s.make(named), whole ? 0 : 2, whole ? QByteArray() : no_file);
    return {made.archive, made.file, made.key, made.image};
}

int run_backup_make_tests(int argc, char **argv) {
    BackupMakeTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "backup_make_tests.moc"
