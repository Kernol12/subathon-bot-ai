// SPDX-License-Identifier: GPL-3.0-or-later
#include "backup_public_key.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
using Status = BackupPublicKeyStatus;
using testing::SimulatedOwners;

constexpr auto key_name = "backup-public.key";
constexpr qsizetype text_size = 78;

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
// Opens the folder of the path as it is given.
int open_folder(const QString &configuration_file, int flags) {
    return ::open(QFile::encodeName(QFileInfo(configuration_file).path()).constData(),
                  flags | O_DIRECTORY | O_CLOEXEC);
}
bool writable_by_others(const struct stat &info) { return (info.st_mode & 0022) != 0; }
bool safe(const struct stat &info, const std::optional<uid_t> &simulated_owner) {
    return simulated_owner.value_or(info.st_uid) == geteuid() && !writable_by_others(info);
}

QByteArray key_of(const QByteArray &text) { return QByteArray::fromHex(text.sliced(5, 64)); }
// Null means that the public text is good. Otherwise the line that refuses it.
const char *problem_of(const QByteArray &text) {
    // fromHex passes over other characters and takes upper case, so compare the way back.
    if (text.size() != text_size || !text.startsWith("SBK1-") || text[69] != '-' ||
        key_of(text).toHex() != text.sliced(5, 64) ||
        QByteArray::fromHex(text.last(8)).toHex() != text.last(8))
        return "Enter the public text that starts with SBK1-. Never give the server the file "
               "backup-recovery.key.\n";
    const auto hash = QCryptographicHash::hash(key_of(text), QCryptographicHash::Sha256);
    return text.endsWith(hash.toHex().first(8))
               ? nullptr
               : "The check digits do not match. Copy the whole public text again.\n";
}

struct Saved {
    Status status;
    QByteArray text = {}; // The public text, only if usable.
};
// The one reader of the file, for the command and for later callers.
Saved read_saved(int folder, const std::optional<uid_t> &simulated_owner) {
    // Looks before it opens: an open could wake a program at the other end of a named pipe.
    struct stat info{};
    if (::fstatat(folder, key_name, &info, AT_SYMLINK_NOFOLLOW) != 0)
        return {errno == ENOENT ? Status::none : Status::unreadable};
    if (!S_ISREG(info.st_mode))
        return {Status::not_regular};
    // O_NONBLOCK: a named pipe must not make the caller wait.
    const Fd fd(
        ::openat(folder, key_name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC));
    if (fd.value < 0)
        return {errno == ELOOP || errno == ENXIO ? Status::not_regular : Status::unreadable};
    if (::fstat(fd.value, &info) != 0)
        return {Status::unreadable};
    if (!S_ISREG(info.st_mode))
        return {Status::not_regular};
    // No link at all is fine: the command has just replaced the file that is open here.
    if (info.st_nlink > 1)
        return {Status::several_links};
    const auto owner = simulated_owner.value_or(info.st_uid);
    if (owner != 0 && owner != geteuid())
        return {Status::wrong_owner};
    if (writable_by_others(info))
        return {Status::writable_by_others};
    QFile file;
    if (!file.open(fd.value, QIODevice::ReadOnly))
        return {Status::unreadable};
    auto text = file.read(text_size + 2); // One byte more than a good file has.
    if (file.error() != QFileDevice::NoError)
        return {Status::unreadable};
    if (!text.endsWith('\n') || problem_of(text.chopped(1)))
        return {Status::damaged};
    return {Status::usable, text.chopped(1)};
}

// Why the command cannot use the saved file.
const char *reason(Status status) {
    return status == Status::not_regular          ? "is not a regular file"
           : status == Status::several_links      ? "has more than one hard link"
           : status == Status::wrong_owner        ? "belongs to another user"
           : status == Status::writable_by_others ? "can be changed by its group or by others"
           : status == Status::damaged            ? "does not hold exactly one valid public text"
                                                  : "cannot be read";
}

// Puts a new file in place of the old one, or leaves the old one as it was.
bool save(const QString &configuration_file, const QByteArray &line) {
    QSaveFile file(QFileInfo(configuration_file).path() + '/' + key_name);
    file.setDirectWriteFallback(false);
    return file.open(QIODevice::WriteOnly) &&
           file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                               QFileDevice::ReadGroup | QFileDevice::ReadOther) &&
           file.write(line) == line.size() && file.flush() && file.commit();
}
} // namespace

BackupPublicKey read_backup_public_key(const QString &configuration_file) {
    return testing::read_backup_public_key(configuration_file, {});
}

int run_set_backup_key(int argc, const char *const *argv) {
    // A closed output or a file-size limit is an ordinary failure and does not end the process.
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGXFSZ, SIG_IGN);
    const auto [code, text] = testing::set_backup_key(QByteArrayList(argv + 2, argv + argc), {});
    std::fputs(text.c_str(), code == EXIT_SUCCESS ? stdout : stderr);
    return code;
}

BackupPublicKey testing::read_backup_public_key(const QString &configuration_file,
                                                const SimulatedOwners &owners) {
    const Fd folder(open_folder(configuration_file, O_PATH));
    if (folder.value < 0)
        return {Status::unreadable};
    const auto saved = read_saved(folder.value, owners.key);
    BackupPublicKey result{saved.status};
    if (saved.status == Status::usable)
        std::ranges::copy(key_of(saved.text), result.bytes.begin());
    return result;
}

testing::SetBackupKeyResult testing::set_backup_key(const QByteArrayList &arguments,
                                                    const SimulatedOwners &owners) {
    const auto refuse = [](const QByteArray &line) {
        return SetBackupKeyResult{EXIT_FAILURE, line.toStdString()};
    };
    const bool replace = arguments.size() == 5;
    if ((arguments.size() != 3 && !replace) || arguments[0] != "--configuration" ||
        (replace && arguments[3] != "--replace"))
        return refuse("Run subathon-server set-backup-key --configuration FILE SBK1-... "
                      "[--replace SBK1-...]\n");
    const auto &text = arguments[2];
    for (const auto &given : {text, arguments.last()})
        if (const auto *problem = problem_of(given))
            return refuse(problem);

    const auto not_opened = "Could not open the configuration file.\n";
    const auto not_saved = "Could not save the public key. Nothing was changed. Check the free "
                           "space and that you may write to the folder.\n";
    const auto file = QFile::decodeName(arguments[1]);
    if (QFile::encodeName(file) != arguments[1]) // Qt would look at another path.
        return refuse(not_opened);
    const Fd folder(open_folder(file, O_RDONLY)); // Keeps the lock until the end.
    if (folder.value < 0)
        return refuse(not_opened);
    if (::flock(folder.value, LOCK_EX | LOCK_NB) != 0)
        return refuse(errno == EWOULDBLOCK
                          ? "Another command is changing the public key. Try again.\n"
                          : not_saved);
    struct stat info{};
    if (::fstat(folder.value, &info) != 0 || !safe(info, owners.folder))
        return refuse("The folder of the configuration file is not safe. You must own it, and "
                      "neither the group nor others may write to it.\n");
    // Follows a link, as the server does.
    if (::stat(arguments[1].constData(), &info) != 0)
        return refuse(not_opened);
    if (!S_ISREG(info.st_mode) || !safe(info, owners.configuration))
        return refuse("The configuration file is not safe. It must be a regular file that you own, "
                      "and neither the group nor others may write to it.\n");

    const auto present = read_saved(folder.value, owners.key);
    if (present.status == Status::none) {
        if (replace)
            return refuse("No public key is saved yet. Leave out --replace.\n");
    } else if (present.status != Status::usable) {
        return refuse(QByteArray(key_name) + ' ' + reason(present.status) +
                      ". Nothing was changed. Inspect the file and remove it by hand.\n");
    } else if (present.text == text) {
        return {EXIT_SUCCESS, "This public key is already saved. Nothing was changed.\n"};
    } else if (!replace) {
        return refuse("Another public key is already saved. Nothing was changed. Older backups "
                      "still need their older private key. To replace the saved key, repeat the "
                      "command and add:\n--replace " +
                      present.text + '\n');
    } else if (arguments[4] != present.text) {
        return refuse("The text after --replace is not the saved public key. Nothing was "
                      "changed.\n");
    }

    if (!save(file, text + '\n'))
        return refuse(not_saved);
    if (read_saved(folder.value, owners.key).text != text)
        return refuse("Could not confirm the save. Inspect backup-public.key before you use it.\n");
    return {EXIT_SUCCESS, "Saved backup-public.key. Later backups are for this public key:\n" +
                              text.toStdString() + '\n'};
}
} // namespace subathon::server::program
