// SPDX-License-Identifier: GPL-3.0-or-later
// The console command make-backup (#1831). Every row runs the built program on a real v35 store.
// The backups are opened with #1593 and synthetic pairs. Offsets, sizes and hashes are derived
// here from the contracts in backup_make.hpp and backup_envelope.hpp. No row prints a path, a key
// or stored bytes.
#include "../support/credential_key_fixture.hpp"
#include "backup_envelope.hpp"
#include "credential_repository_internal.hpp"
#include "fixture.hpp"
#include "rate_credentials.hpp"
#include "start_seed.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <QScopeGuard>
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
// Only the fixed texts of the command, never a stored byte.
void ended(const Run &run, int code, const QByteArray &out, const QByteArray &err) {
    require(run.code == code && run.out == out && run.err == err,
            QString("Expected exit %1 '%2', got exit %3 '%4'")
                .arg(code)
                .arg(QString::fromLatin1(out + err))
                .arg(run.code)
                .arg(QString::fromLatin1(run.out + run.err)));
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
template <class Body> void requested(Body body) {
    row([&] {
        Requests s;
        s.fresh();
        s.set_key();
        body(s);
    });
}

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
                  "Your recovery key opens this backup file. The database inside was not "
                  "checked.\n",
                  {});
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
};
} // namespace

int run_backup_make_tests(int argc, char **argv) {
    BackupMakeTests suite;
    return QTest::qExec(&suite, argc, argv);
}
#include "backup_make_tests.moc"
