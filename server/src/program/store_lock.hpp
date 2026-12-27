// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace subathon::server::program {
enum class StoreLockResult { taken, held, second_link, unresolved, unusable };

// The line for each refusal. It names no path. Not for `taken`.
[[nodiscard]] constexpr const char *store_lock_refusal(StoreLockResult result) {
    switch (result) {
    case StoreLockResult::held:
        return "Another process holds the lock file beside the database.";
    case StoreLockResult::second_link:
        return "The lock file beside the database has a second link. Nothing was changed.";
    case StoreLockResult::unresolved:
        return "The path of the database cannot be resolved.";
    default:
        return "The lock file beside the database cannot be used.";
    }
}

// The lock file beside a store (backup_make.hpp), on the same path that the writer opens. A server
// and a pre-upgrade backup each hold it alone, so a second server on that path is refused. It never
// touches the store itself: closing that file would drop the locks of SQLite in this process.
class StoreLock final {
  public:
    StoreLock() = default;
    StoreLock(const StoreLock &) = delete;
    StoreLock &operator=(const StoreLock &) = delete;
    ~StoreLock() { release(); }

    // Once, without waiting. Only `taken` keeps the file open. #1887: a lock file with other rights
    // gets 0600 again, but only if this user can open it and it is their regular file with one
    // link.
    [[nodiscard]] StoreLockResult acquire(const QString &database) {
        const QFileInfo file(database);
        auto path = file.canonicalFilePath();
        if (path.isEmpty()) { // A new store. Behind a link the lock would lie beside the link.
            const auto folder = file.dir().canonicalPath();
            if (folder.isEmpty() || file.isSymLink())
                return StoreLockResult::unresolved;
            path = QDir(folder).filePath(file.fileName());
        }
        fd_ = ::open(QFile::encodeName(path + ".lock").constData(),
                     O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
        const auto result = fd_ < 0 ? StoreLockResult::unusable : lock_opened();
        if (result != StoreLockResult::taken)
            release();
        return result;
    }
    void release() {
        if (fd_ >= 0)
            ::close(std::exchange(fd_, -1));
    }

  private:
    [[nodiscard]] StoreLockResult lock_opened() const {
        struct stat info{};
        if (::fstat(fd_, &info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != geteuid())
            return StoreLockResult::unusable;
        if (info.st_nlink != 1)
            return StoreLockResult::second_link;
        if ((info.st_mode & 07777) != 0600 && ::fchmod(fd_, 0600) != 0)
            return StoreLockResult::unusable;
        if (::flock(fd_, LOCK_EX | LOCK_NB) == 0)
            return StoreLockResult::taken;
        return errno == EWOULDBLOCK ? StoreLockResult::held : StoreLockResult::unusable;
    }

    int fd_ = -1;
};
} // namespace subathon::server::program
