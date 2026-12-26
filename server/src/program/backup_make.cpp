// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_make.hpp"

#include "backup_envelope.hpp"
#include "backup_public_key.hpp"
#include "credential_repository_internal.hpp"
#include "sqlite_snapshot.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopeGuard>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <subathon/server/server_file_configuration.hpp>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
namespace backup = detail::backup;
namespace snapshot = detail::snapshot;
using credential_detail::RepositoryAccess;

// One fixed line for standard error. It is thrown, so that every owner on the way cleans up.
struct Refusal {
    QByteArray line;
};
constexpr auto unsafe_backups = "The folder backups beside the database is not safe. It and its "
                                "folder stage must belong to you with mode 0700.\n";
constexpr auto bad_history =
    "backups/key-history is damaged or not safe. Nothing was saved. Inspect the file.\n";
constexpr auto too_large = "The database is too large for one backup.\n";
constexpr auto no_crypto = "Could not use the encryption library or protected memory.\n";
constexpr auto not_saved = "Could not save the backup. Check the free space.\n";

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

// Configuration file, database and credential key, the last one empty if left out.
std::optional<std::array<QString, 3>> parse(int argc, const char *const *argv) {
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

// A folder on a path without links. Only root and this user can change where the path leads.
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

// Under the lock nobody writes these files any more. They hold only encrypted bytes.
void remove_unfinished(int folder, const QString &path) {
    static const QRegularExpression unfinished(R"(\A\.backup-[0-9a-f]{32}\.part\z)");
    for (const auto &name : QDir(path).entryList(QDir::Files | QDir::Hidden | QDir::System)) {
        struct stat info{};
        if (unfinished.match(name).hasMatch() &&
            ::fstatat(folder, name.toLatin1().constData(), &info, AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISREG(info.st_mode) && info.st_uid == geteuid())
            ::unlinkat(folder, name.toLatin1().constData(), 0);
    }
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

// Replaces the history only after its new text has reached the disk.
bool save_history(const QString &path, const QByteArray &text) {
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
// Prefix and configuration file, the key straight from its guarded memory, then the image.
struct Content final : backup::Source {
    QByteArray start;
    const CredentialKey *key;
    std::FILE *image;
    std::size_t at = 0, key_at = 0;

    Content(QByteArray first, const CredentialKey *credential, std::FILE *file)
        : start(std::move(first)), key(credential), image(file) {}
    backup::ReadResult read(std::span<unsigned char> into) noexcept override {
        const auto left = credential_detail::byte_view(start).subspan(at);
        auto count = std::min(left.size(), into.size());
        std::ranges::copy(left.first(count), into.begin());
        at += count;
        if (count == 0 && key)
            key_at += count = RepositoryAccess::copy_file(*key, key_at, into);
        if (count == 0)
            count = std::fread(into.data(), 1, into.size(), image);
        if (count != 0)
            return {backup::ReadStatus::data, count};
        return {std::ferror(image) ? backup::ReadStatus::failure : backup::ReadStatus::end};
    }
};
struct Part final : backup::Sink {
    int fd;
    bool begun = false;
    explicit Part(int file) : fd(file) {}
    backup::WriteResult write(std::span<const unsigned char> bytes) noexcept override {
        begun = true;
        while (!bytes.empty()) {
            const auto count = ::write(fd, bytes.data(), bytes.size());
            if (count < 0 && errno == EINTR)
                continue;
            if (count <= 0)
                return backup::WriteResult::io_failure;
            bytes = bytes.subspan(std::size_t(count));
        }
        return backup::WriteResult::ok;
    }
};

snapshot::Image take_image(const QString &database, const QString &stage,
                           const snapshot::CredentialVisitor &visit) {
    const std::atomic_bool stop{false};
    auto result = snapshot::capture(database, stage, qint64(backup::max_content_size), stop, visit);
    if (auto *image = std::get_if<snapshot::Image>(&result))
        return std::move(*image);
    const auto error = std::get<snapshot::Error>(result);
    throw Refusal{error == snapshot::Error::busy ? "The database is busy. Try again.\n"
                  : error == snapshot::Error::invalid
                      ? "The database cannot be backed up. It is damaged or belongs to another "
                        "version of the server.\n"
                  : error == snapshot::Error::limit  ? too_large
                  : error == snapshot::Error::unsafe ? unsafe_backups
                                                     : not_saved};
}

// Returns the exit code and its text. With EXIT_FAILURE the text is for standard error.
std::pair<int, QByteArray> make(const std::array<QString, 3> &paths) {
    const auto &[configuration, given, credential_file] = paths;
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
    const auto backups = database.path() + "/backups/";
    remove_unfinished(folder.value, backups);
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

    const auto utc = QDateTime::currentDateTimeUtc().toString("yyyyMMdd'T'HHmmss'Z'").toLatin1();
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
    auto remove_part = qScopeGuard([&] { ::unlinkat(folder.value, part_name.constData(), 0); });
    Content content(std::move(start), key ? &*key : nullptr, image.file.get());
    Part sink(part.value);
    const auto sealed = backup::seal(content, size, {recipient.bytes}, sink,
                                     backup::max_content_size, std::atomic_bool{false});
    // Only the check of the recipient refuses before the first byte.
    if (sealed == backup::Result::invalid && !sink.begun)
        throw Refusal{"No backup can be made for the saved public key. Make a new backup key.\n"};
    if (sealed == backup::Result::crypto_unavailable)
        throw Refusal{no_crypto};
    if (sealed != backup::Result::ok || ::fchmod(part.value, 0600) != 0 ||
        ::fsync(part.value) != 0 || ::close(std::exchange(part.value, -1)) != 0)
        throw Refusal{not_saved};

    const auto id = QCryptographicHash::hash(recipient.bytes, QCryptographicHash::Sha256).toHex();
    if (!history.endsWith(id + '\n') &&
        !save_history(backups + history_name, history + utc + ' ' + id + '\n'))
        throw Refusal{not_saved};
    const bool complete = unopened == 0 && (image.configuration || !file.isEmpty());
    const auto name = "backup-" + utc + (complete ? ".sbke" : "-incomplete.sbke");
    // Both texts are ready before the rename. After it nothing allocates memory, because a failure
    // there would hide the name of the backup.
    QByteArray text = "Saved backups/" + name + '.';
    QByteArray warning = text + " The backup may not survive a power failure.\n";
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
    return {complete ? EXIT_SUCCESS : 2, std::move(text)};
}
} // namespace

int run_make_backup(int argc, char **argv) {
    // A closed output or a file-size limit is an ordinary failure and does not end the process.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGXFSZ, SIG_IGN);
    QByteArray line = "Could not make the backup.\n";
    try {
        const auto paths = parse(argc, argv);
        if (!paths)
            throw Refusal{"Run subathon-server make-backup --configuration FILE --database DB "
                          "[--credential-key FILE].\n"};
        if (geteuid() == 0 || geteuid() != getuid())
            throw Refusal{"Run make-backup as the user of the service, not as root.\n"};
        // Qt loads the SQL driver through its application. Its own messages can hold a path.
        qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &) {});
        int count = 1;
        const QCoreApplication app(count, argv);
        std::setvbuf(stdout, nullptr, _IONBF, 0); // No buffer is allocated for the result.
        const auto [code, text] = make(*paths);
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
