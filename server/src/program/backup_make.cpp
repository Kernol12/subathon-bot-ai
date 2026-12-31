// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_make.hpp"

#include "backup_envelope.hpp"
#include "backup_public_key.hpp"
#include "backup_request.hpp"
#include "credential_repository_internal.hpp"
#include "program.hpp"
#include "sqlite_snapshot.hpp"
#include "store_lock.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTimeZone>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <limits>
#include <string_view>
#include <subathon/server/server_file_configuration.hpp>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
namespace backup = detail::backup;
namespace snapshot = detail::snapshot;
using credential_detail::RepositoryAccess;
using namespace failure;

// One fixed line for standard error. It is thrown, so that every owner on the way cleans up.
struct Refusal {
    QByteArray line;
};
constexpr auto bad_history =
    "backups/key-history is damaged or not safe. Nothing was saved. Inspect the file.\n";

constexpr auto history_name = "key-history";

struct Fd {
    int value;
    explicit Fd(int fd) : value(fd) {}
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    ~Fd() {
        if (value >= 0)
            ::close(value);
    }
};
bool own(const struct stat &info, mode_t mode) {
    return info.st_uid == geteuid() && (info.st_mode & (S_IFMT | 07777)) == mode;
}

// The options after the paths. `keep` is empty unless the kind is automatic.
struct Request {
    QByteArray kind, id, keep;
    int every = 0; // Hours, 0 without --every.
};
struct Call {
    std::array<QString, 3> paths;
    std::optional<Request> request;
};
std::optional<Request> parse_request(int argc, const char *const *argv) {
    // No argument can hold the zero byte that joins them.
    static const QRegularExpression pattern(
        R"(\A--kind\x00(manual|automatic|pre-upgrade)\x00--request\x00([0-9a-f]{32}))"
        R"((?:\x00--keep\x00([1-9][0-9]{0,2}))?(?:\x00--every\x00([1-9][0-9]{0,3}))?\z)");
    const auto text = QByteArrayList(argv, argv + argc).join('\0');
    const auto match = pattern.match(QString::fromLatin1(text));
    Request request{match.captured(1).toLatin1(), match.captured(2).toLatin1(),
                    match.captured(3).toLatin1(), match.captured(4).toInt()};
    const bool automatic = request.kind == "automatic";
    if (!match.hasMatch() || request.keep.toInt() > 365 || request.every > 8760 ||
        (!automatic && (!request.keep.isEmpty() || request.every != 0)))
        return {};
    if (automatic && request.keep.isEmpty())
        request.keep = "14";
    return request;
}

// Configuration file, database and credential key, the last one empty if left out.
std::optional<std::array<QString, 3>> parse_paths(int argc, const char *const *argv) {
    constexpr const char *names[]{"--configuration", "--database", "--credential-key"};
    if (argc != 6 && argc != 8)
        return {};
    std::array<QString, 3> values;
    for (int i = 0; i < argc / 2 - 1; ++i) {
        const QByteArray name = argv[2 * i + 2], value = argv[2 * i + 3];
        values[i] = QFile::decodeName(value);
        if (name != names[i] || value.isEmpty() || QFile::encodeName(values[i]) != value)
            return {}; // Qt would look at another path.
    }
    return values;
}

// The paths alone win, so a file may have the name of an option, as before #1872.
std::optional<Call> parse(int argc, const char *const *argv) {
    if (const auto paths = parse_paths(argc, argv))
        return Call{*paths, {}};
    for (const int size : {6, 8}) {
        const auto paths = argc > size ? parse_paths(size, argv) : std::nullopt;
        const auto request =
            paths ? parse_request(argc - size, argv + size) : std::optional<Request>{};
        if (request)
            return Call{*paths, request};
    }
    return {};
}

} // namespace

bool safe_parents(QByteArray path) {
    for (;;) {
        struct stat info{};
        if (::lstat(path.constData(), &info) != 0 || !S_ISDIR(info.st_mode) ||
            (info.st_uid != 0 && info.st_uid != geteuid()) || (info.st_mode & 0022) != 0)
            return false;
        if (path == "/")
            return true;
        path.truncate(std::max<qsizetype>(path.lastIndexOf('/'), 1));
    }
}

namespace {
// Opens the private folder `name` and makes it first if needed. The caller closes it.
int private_folder(int parent, const char *name) {
    if (::mkdirat(parent, name, 0700) != 0 && errno != EEXIST)
        throw Refusal{not_saved};
    Fd folder(::openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct stat info{};
    if (folder.value < 0 || ::fstat(folder.value, &info) != 0 || !own(info, S_IFDIR | 0700))
        throw Refusal{unsafe_backups};
    return std::exchange(folder.value, -1);
}

CredentialKey credential_key(const QByteArray &path) {
    auto result = provision({{path.constData(), std::size_t(path.size())}});
    if (const auto *error = std::get_if<CredentialError>(&result))
        throw Refusal{*error == CredentialError::crypto_unavailable
                          ? no_crypto
                          : "The credential key cannot be used. Check its full path, its owner and "
                            "its mode 0600 or 0400. "
                            "Leave out --credential-key only if the key is lost.\n"};
    return std::get<CredentialKey>(std::move(result));
}

// The whole history, checked, or nothing if there is no file yet.
QByteArray read_history(int folder) {
    const Fd fd(::openat(folder, history_name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
    if (fd.value < 0 && errno == ENOENT)
        return {};
    struct stat info{};
    QFile file;
    if (fd.value < 0 || ::fstat(fd.value, &info) != 0 || !own(info, S_IFREG | 0600) ||
        !file.open(fd.value, QIODevice::ReadOnly))
        throw Refusal{bad_history};
    const auto text = file.readAll();
    static const QRegularExpression pattern(
        R"(\A[0-9]{8}T(?:[01][0-9]|2[0-3])[0-5][0-9][0-5][0-9]Z [0-9a-f]{64}\z)");
    auto lines = QString::fromLatin1(text).split('\n');
    if (file.error() != QFileDevice::NoError || !lines.takeLast().isEmpty() || lines.isEmpty())
        throw Refusal{bad_history};
    // Only the date is parsed. As a local time a clock change could make a good UTC invalid.
    for (const auto &line : lines)
        if (!pattern.match(line).hasMatch() ||
            !QDate::fromString(line.first(8), "yyyyMMdd").isValid())
            throw Refusal{bad_history};
    return text;
}

// Replaces the history or a record only after its new text has reached the disk.
bool save_private(const QString &path, const QByteArray &text) {
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
           file.write(text) == text.size() && file.flush() && ::fsync(file.handle()) == 0 &&
           file.commit();
}

template <class Number> void append(QByteArray &bytes, Number number) {
    const auto big = qToBigEndian(number);
    bytes.append(reinterpret_cast<const char *>(&big), sizeof big);
}
} // namespace

// Prefix and configuration file, the key straight from its guarded memory, then the image.
// Only this type may copy the key, so its name is known outside of this file.
struct BackupContent final : backup::Source {
    QByteArray start;
    const CredentialKey *key;
    std::FILE *image;
    std::size_t at = 0, key_at = 0;

    BackupContent(QByteArray first, const CredentialKey *credential, std::FILE *file)
        : start(std::move(first)), key(credential), image(file) {}
    backup::ReadResult read(std::span<unsigned char> into) noexcept override {
        const auto left = credential_detail::byte_view(start).subspan(at);
        auto count = std::min(left.size(), into.size());
        std::ranges::copy(left.first(count), into.begin());
        at += count;
        if (count == 0 && key) {
            const auto copied = RepositoryAccess::copy_file(*key, key_at, into);
            if (!copied)
                return {backup::ReadStatus::failure};
            key_at += count = *copied;
        }
        if (count == 0)
            count = std::fread(into.data(), 1, into.size(), image);
        if (count != 0)
            return {backup::ReadStatus::data, count};
        return {std::ferror(image) ? backup::ReadStatus::failure : backup::ReadStatus::end};
    }
};

namespace {
struct Part final : backup::Sink {
    int fd;
    QCryptographicHash *hash; // Of the bytes as written, only for a record.
    quint64 written = 0;
    bool begun = false;
    Part(int file, QCryptographicHash *sum) : fd(file), hash(sum) {}
    backup::WriteResult write(std::span<const unsigned char> bytes) noexcept override {
        begun = true;
        while (!bytes.empty()) {
            const auto count = ::write(fd, bytes.data(), bytes.size());
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0)
                return backup::WriteResult::io_failure;
            if (hash)
                hash->addData(QByteArrayView(bytes.data(), count));
            written += quint64(count);
            bytes = bytes.subspan(std::size_t(count));
        }
        return backup::WriteResult::ok;
    }
};

snapshot::Image take_image(const QString &database, const QString &stage,
                           const snapshot::CredentialVisitor &visit) {
    // #738: before the capture, whose read could create a WAL beside the store of another version.
    if (other_version(database))
        throw Refusal{bad_database};
    const std::atomic_bool stop{false};
    auto result = snapshot::capture(database, stage, qint64(backup::max_content_size), stop, visit);
    if (auto *image = std::get_if<snapshot::Image>(&result))
        return std::move(*image);
    const auto error = std::get<snapshot::Error>(result);
    throw Refusal{error == snapshot::Error::busy      ? busy
                  : error == snapshot::Error::invalid ? bad_database
                  : error == snapshot::Error::limit   ? too_large
                  : error == snapshot::Error::unsafe  ? unsafe_backups
                                                      : not_saved};
}

// The record of the present request and its folder, which are both under the lock of backups.
struct Entry {
    const Fd folder;
    const QString path;
    BackupRecord record;
    [[nodiscard]] bool save() noexcept {
        try {
            return save_private(path + '/' + QString::fromLatin1(record.id), record.text()) &&
                   ::fsync(folder.value) == 0;
        } catch (const std::exception &) {
            return false;
        }
    }
};
// Everything that is checked before the capture. All of it is borrowed.
struct Job {
    const Fd &above, &folder;
    const QString &backups, &configuration;
    const QFileInfo &database;
    const BackupPublicKey &recipient;
    const std::optional<CredentialKey> &key;
    const QByteArray &history, &utc;
};
// The exit code and its text. With EXIT_FAILURE the text is for standard error.
using Answer = std::pair<int, QByteArray>;
Answer publish(const Job &job, Entry *entry);

// Opens the folder of the records without making it, -1 if there is none. The caller closes it.
int existing_requests(int folder) {
    Fd requests(::openat(folder, "requests", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (requests.value < 0 && errno == ENOENT)
        return -1;
    struct stat info{};
    if (requests.value < 0 || ::fstat(requests.value, &info) != 0 || !own(info, S_IFDIR | 0700))
        throw Refusal{"The folder backups/requests is not safe. It must belong to you with mode "
                      "0700.\n"};
    return std::exchange(requests.value, -1);
}
std::vector<BackupRecord> existing_records(int folder, const QString &backups) {
    const Fd requests(existing_requests(folder));
    return requests.value < 0 ? std::vector<BackupRecord>()
                              : read_records(requests.value, backups + "requests");
}
QByteArray fact_lines(const QByteArray &complete, const QByteArray &failed, const QByteArray &due) {
    return "backup.last_complete=" + complete + "\nbackup.last_failure=" + failed +
           "\nbackup.next_due=" + due + '\n';
}
QByteArray stamp(const QDateTime &utc) { return utc.toString("yyyyMMdd'T'HHmmss'Z'").toLatin1(); }

// The stored answer to a request that has a record. It changes nothing. Nothing: a new request.
std::optional<Answer> stored_answer(int folder, const BackupRecord &asked) {
    const Fd requests(existing_requests(folder));
    if (requests.value < 0)
        return {};
    BackupRecord found;
    const auto read = read_record(requests.value, asked.id, found);
    if (read == RecordRead::missing)
        return {};
    if (read == RecordRead::damaged)
        throw Refusal{"The record of this request is damaged or not safe. Nothing was changed. "
                      "Use a new ID.\n"};
    if (found.request != asked.request)
        throw Refusal{"This ID belongs to another request. Nothing was changed. Use a new ID.\n"};
    if (found.result == "pending")
        throw Refusal{"Backup result uncertain.\n"};
    if (found.result == "failed")
        throw Refusal{found.failure + '\n'};
    if (!proven(folder, found))
        throw Refusal{"The backup of this request is missing or was changed later. This command "
                      "changed nothing. Use a new ID.\n"};
    const bool complete = found.result == "complete";
    return Answer{complete ? EXIT_SUCCESS : 2,
                  "Saved backups/" + found.name() +
                      (complete ? ".\n" : ". This backup is incomplete.\n")};
}

// The SHA-256 of a file of the stopped store, or a dash if it is missing or empty.
QByteArray store_file(const QString &path) {
    const Fd file(::open(QFile::encodeName(path).constData(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
    if (file.value < 0 && errno == ENOENT)
        return "-";
    const auto hash = file.value < 0 ? std::nullopt : hash_file(file.value);
    if (!hash)
        throw Refusal{unknown};
    return hash->bytes == 0 ? QByteArray("-") : hash->sha256;
}

// A new request: pending on the disk, the backup, its result on the disk, the output and then the
// removal of surplus copies.
Answer make_recorded(const Job &job, const Request &request, BackupRecord record) {
    StoreLock stopped; // Until the result is on the disk.
    if (request.kind == "pre-upgrade") {
        const auto lock = stopped.acquire(job.database.filePath());
        if (lock == StoreLockResult::held)
            throw Refusal{"Stop the server first.\n"};
        if (lock != StoreLockResult::taken)
            throw Refusal{QByteArray(store_lock_refusal(lock)) + '\n'};
    }
    Entry entry{Fd(private_folder(job.folder.value, "requests")), job.backups + "requests",
                std::move(record)};
    auto records = read_records(entry.folder.value, entry.path);
    const auto last = records.empty() ? 0 : records.front().number;
    if (last == std::numeric_limits<quint64>::max())
        throw Refusal{"No number is left for another record in backups/requests.\n"};
    entry.record.number = last + 1;
    entry.record.utc = job.utc;
    entry.record.result = "pending";
    // The folders too, because an earlier command may have stopped before their flush.
    if (!entry.save() || ::fsync(job.folder.value) != 0 || ::fsync(job.above.value) != 0)
        throw Refusal{not_saved};
    records.insert(records.begin(), entry.record); // The result replaces it below.
    Answer answer;
    QByteArray line = unknown;
    try {
        answer = publish(job, &entry);
        line.clear();
    } catch (const Refusal &refusal) {
        line = refusal.line;
    } catch (const std::exception &) {
    }
    // Nothing was published. If this save fails, a repeat finds the record pending or failed.
    if (!line.isEmpty()) {
        entry.record.result = "failed";
        entry.record.failure = line.chopped(1);
        (void)entry.save();
        throw Refusal{line};
    }
    if (request.kind == "automatic" && answer.first == EXIT_SUCCESS &&
        std::fputs(answer.second.constData(), stdout) >= 0) {
        answer.second.clear();
        records.front() = entry.record;
        if (!remove_surplus(job.folder.value, records, entry.record.store, request.keep.toInt()))
            std::fputs("Older automatic backups could not all be removed.\n", stderr);
    }
    return answer;
}

// `facts` gets the lines of --every as soon as the records can be read.
Answer make(const Call &call, QByteArray &facts) {
    const auto &[configuration, given, credential_file] = call.paths;
    const QFileInfo database(QFileInfo(given).canonicalFilePath());
    if (!database.isFile() || !database.isReadable())
        throw Refusal{"Could not open the database.\n"};
    const auto parent = QFile::encodeName(database.path());
    if (!safe_parents(parent))
        throw Refusal{"The folder of the database is not safe. It and every folder above "
                      "it must belong to root or to you, and neither the group nor "
                      "others may write to them.\n"};
    const Fd above(::open(parent.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    const Fd folder(private_folder(above.value, "backups")); // Keeps the lock until the end.
    if (::flock(folder.value, LOCK_EX | LOCK_NB) != 0)
        throw Refusal{errno == EWOULDBLOCK ? "Another backup is running. Try again later.\n"
                                           : not_saved};
    const auto now = QDateTime::currentDateTimeUtc(); // The only reading of the clock.
    const auto backups = database.path() + "/backups/";
    BackupRecord record;
    const int every = call.request ? call.request->every : 0;
    const auto identity = [&](const QByteArray &kind, const QByteArray &keep) {
        return hash_values({kind, keep, QFile::encodeName(database.fileName()),
                            QFile::encodeName(configuration), QFile::encodeName(credential_file)});
    };
    QSet<QByteArray> automatic; // One history, whatever the keep count was (#1959).
    for (int keep = 1; every != 0 && keep <= 365; ++keep)
        automatic.insert(identity("automatic", QByteArray::number(keep)));
    bool fresh = false;
    // Still under the lock, on every way out.
    const auto report = qScopeGuard([&] {
        try {
            if (every == 0)
                return;
            auto records = existing_records(folder.value, backups);
            // Only an earlier call can have left its request pending.
            std::erase_if(records, [&](const BackupRecord &one) {
                return fresh && one.id == record.id && one.result == "pending";
            });
            facts = backup_due(records, automatic, every, now).lines;
        } catch (...) { // They stay unknown. The backup is what it is.
        }
    });
    if (const auto &request = call.request) {
        record.id = request->id;
        record.kind = request->kind;
        record.request = identity(request->kind, request->keep);
        if (auto answer = stored_answer(folder.value, record))
            return *std::move(answer);
        if (every != 0 &&
            !backup_due(existing_records(folder.value, backups), automatic, every, now).due)
            return {EXIT_SUCCESS, {}};
        fresh = true;
    }
    const bool clean = remove_unfinished(folder.value, backups);
    ::close(private_folder(folder.value, "stage"));

    const auto recipient = read_backup_public_key(configuration);
    if (recipient.status != BackupPublicKeyStatus::usable)
        throw Refusal{recipient.status == BackupPublicKeyStatus::none
                          ? "No public key is saved. Run subathon-server set-backup-key first.\n"
                          : "backup-public.key is damaged or not safe. Inspect the file, remove "
                            "it by hand and set the key again.\n"};
    std::optional<CredentialKey> key;
    if (!credential_file.isEmpty())
        key.emplace(credential_key(QFile::encodeName(credential_file)));
    const auto history = read_history(folder.value);

    const auto utc = stamp(now);
    const Job job{above, folder, backups, configuration, database, recipient, key, history, utc};
    auto answer = call.request ? make_recorded(job, *call.request, record) : publish(job, nullptr);
    if (!clean && answer.first != EXIT_FAILURE) // A failure stays one fixed reason.
        std::fputs("Unfinished files of earlier backups could not all be removed.\n", stderr);
    return answer;
}

// Throws only while nothing is published. The entry gets its result here.
Answer publish(const Job &job, Entry *entry) {
    const auto &[above, folder, backups, configuration, database, recipient, key, history, utc] =
        job;
    quint64 unopened = 0;
    const auto image = take_image(database.filePath(), backups + "stage",
                                  [&](const QByteArray &scope, const QByteArray &record) {
                                      if (key && !scope.isEmpty()) {
                                          // An opened value is erased and released at once.
                                          const auto opened = RepositoryAccess::open(
                                              *key, credential_detail::byte_view(scope), record);
                                          const auto *error = std::get_if<CredentialError>(&opened);
                                          if (!error)
                                              return;
                                          if (*error == CredentialError::crypto_unavailable)
                                              throw Refusal{no_crypto};
                                      }
                                      ++unopened;
                                  });

    // After Start the image holds the effective configuration, whatever FILE says now.
    QByteArray start("SBKP\1\0", 6), file;
    if (!image.configuration) {
        auto read = read_server_file(configuration);
        if (auto *valid = std::get_if<ServerFileConfiguration>(&read))
            file = std::move(valid->file_document);
        start[5] = file.isEmpty() ? 2 : 1;
    }
    append(start, quint32(file.size()));
    append(start, quint32(key ? 1 : 0));
    append(start, unopened);
    append(start, quint64(image.bytes));
    start += file;
    const auto size =
        quint64(start.size()) + (key ? RepositoryAccess::file_size : 0) + quint64(image.bytes);
    if (size > backup::max_content_size)
        throw Refusal{too_large};

    const auto part_name = ".backup-" + QUuid::createUuid().toByteArray(QUuid::Id128) + ".part";
    Fd part(::openat(folder.value, part_name.constData(),
                     O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (part.value < 0)
        throw Refusal{not_saved};
    // If this fails, nothing is said: the first reason stays, and the next call tries again.
    auto remove_part = qScopeGuard([&] { ::unlinkat(folder.value, part_name.constData(), 0); });
    BackupContent content(std::move(start), key ? &*key : nullptr, image.file.get());
    QCryptographicHash archive(QCryptographicHash::Sha256);
    Part sink(part.value, entry ? &archive : nullptr);
    const auto sealed = backup::seal(content, size, {recipient.bytes}, sink,
                                     backup::max_content_size, std::atomic_bool{false});
    // Only the check of the recipient refuses before the first byte.
    if (sealed == backup::Result::invalid && !sink.begun)
        throw Refusal{bad_recipient};
    if (sealed == backup::Result::crypto_unavailable)
        throw Refusal{no_crypto};
    if (sealed != backup::Result::ok || ::fchmod(part.value, 0600) != 0 ||
        ::fsync(part.value) != 0 || ::close(std::exchange(part.value, -1)) != 0)
        throw Refusal{not_saved};

    const auto id = QCryptographicHash::hash(recipient.bytes, QCryptographicHash::Sha256).toHex();
    if (!history.endsWith(id + '\n') &&
        !save_private(backups + history_name, history + utc + ' ' + id + '\n'))
        throw Refusal{not_saved};
    const bool complete = unopened == 0 && (image.configuration || !file.isEmpty());
    auto name = "backup-" + utc + (complete ? ".sbke" : "-incomplete.sbke");
    if (entry) {
        auto &record = entry->record;
        record.result = complete ? "complete" : "incomplete";
        record.bytes = sink.written;
        record.archive = archive.result().toHex();
        record.store = hash_values({image.installation, QFile::encodeName(database.fileName())});
        if (complete && record.kind == "pre-upgrade") {
            record.database = store_file(database.filePath());
            record.wal = store_file(database.filePath() + "-wal");
            if (record.database == "-") // Only the -wal file may be missing or empty.
                throw Refusal{unknown};
        }
        name = record.name();
    }
    // All texts are ready before the rename, because a failure to allocate one after it would hide
    // the name of the backup. The save of the record allocates and reports that as a failed save.
    QByteArray text = "Saved backups/" + name + '.';
    QByteArray warning = text + " The backup may not survive a power failure.\n";
    QByteArray unrecorded = text + " The result of this request could not be saved.\n";
    text += complete ? "\n" : " This backup is incomplete.\n";
    if (unopened != 0)
        text += "Saved credentials that do not open: " + QByteArray::number(unopened) + ".\n";
    if (!image.configuration && file.isEmpty())
        text += "The configuration file is missing or not valid.\n";
    if (::renameat2(folder.value, part_name.constData(), folder.value, name.constData(),
                    RENAME_NOREPLACE) != 0)
        throw Refusal{not_saved};
    remove_part.dismiss(); // From here on nothing removes the backup.
    if (::fsync(folder.value) != 0 || ::fsync(above.value) != 0)
        return {EXIT_FAILURE, std::move(warning)};
    if (entry && !entry->save())
        return {EXIT_FAILURE, std::move(unrecorded)};
    return {complete ? EXIT_SUCCESS : 2, std::move(text)};
}
} // namespace

BackupDue backup_due(const std::vector<BackupRecord> &newest_first, const QByteArray &request,
                     int hours, const QDateTime &now) {
    return backup_due(newest_first, QSet<QByteArray>{request}, hours, now);
}
BackupDue backup_due(const std::vector<BackupRecord> &newest_first,
                     const QSet<QByteArray> &requests, int hours, const QDateTime &now) {
    QByteArray complete, failed;
    QDateTime last;
    for (const auto &record : newest_first) {
        if (record.kind != "automatic" || !requests.contains(record.request))
            continue;
        const bool whole = record.result == "complete";
        if (whole && complete.isEmpty())
            complete = record.utc;
        if (!whole && failed.isEmpty())
            failed = record.utc + ' ' + record.result;
        if (!last.isValid() && (whole || record.result == "incomplete")) {
            // As a local time a clock change could make a good UTC invalid.
            const auto text = QString::fromLatin1(record.utc);
            last = QDateTime(QDate::fromString(text.first(8), "yyyyMMdd"),
                             QTime::fromString(text.sliced(9, 6), "HHmmss"), QTimeZone::UTC);
        }
    }
    const auto next = last.isValid() && last <= now ? last.addSecs(qint64(hours) * 3600) : now;
    return {now >= next.addSecs(-300), fact_lines(complete.isEmpty() ? "none" : complete,
                                                  failed.isEmpty() ? "none" : failed, stamp(next))};
}

int run_make_backup(int argc, char **argv) {
    // A closed output or a file-size limit is an ordinary failure and does not end the process.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGXFSZ, SIG_IGN);
    QByteArray line = unknown, facts;
    // After every other output, whatever the end.
    const auto report = qScopeGuard([&] { std::fputs(facts.constData(), stdout); });
    try {
        const auto call = parse(argc, argv);
        if (call && call->request && call->request->every != 0)
            facts = fact_lines("unknown", "unknown", "unknown");
        if (!call && std::any_of(argv + 2, argv + argc, [](std::string_view name) {
                return name == "--kind" || name == "--request" || name == "--keep";
            }))
            throw Refusal{"Run subathon-server make-backup --configuration FILE --database DB "
                          "[--credential-key FILE] --kind manual|automatic|pre-upgrade --request "
                          "ID [--keep K]. ID is 32 lowercase hex digits. K is 1 to 365 and only "
                          "for automatic.\n"};
        if (!call)
            throw Refusal{"Run subathon-server make-backup --configuration FILE --database DB "
                          "[--credential-key FILE].\n"};
        if (geteuid() == 0 || geteuid() != getuid())
            throw Refusal{"Run make-backup as the user of the service, not as root.\n"};
        // Qt loads the SQL driver through its application. Its own messages can hold a path.
        qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &) {});
        int count = 1;
        const QCoreApplication app(count, argv);
        std::setvbuf(stdout, nullptr, _IONBF, 0); // No buffer is allocated for the result.
        const auto [code, text] = make(*call, facts);
        std::fputs(text.constData(), code == EXIT_FAILURE ? stderr : stdout);
        return code;
    } catch (const Refusal &refusal) {
        line = refusal.line;
    } catch (const std::exception &) {
    }
    std::fputs(line.constData(), stderr);
    return EXIT_FAILURE;
}
} // namespace subathon::server::program
