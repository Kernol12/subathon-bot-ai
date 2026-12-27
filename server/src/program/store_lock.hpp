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
// The lock file beside a store (backup_make.hpp), on the same path that the writer opens. A server
// takes it with LOCK_SH, a pre-upgrade backup with LOCK_EX. It never touches the store itself:
// closing that file would drop the locks of SQLite in this process.
class StoreLock final {
  public:
    StoreLock() = default;
    StoreLock(const StoreLock &) = delete;
    StoreLock &operator=(const StoreLock &) = delete;
    ~StoreLock() { release(); }

    // Once, without waiting. After false errno is EWOULDBLOCK only if another process holds it.
    [[nodiscard]] bool acquire(const QString &database, int operation) {
        const QFileInfo file(database);
        auto path = file.canonicalFilePath();
        if (path.isEmpty()) // A new store.
            path = QDir(file.dir().canonicalPath()).filePath(file.fileName());
        errno = 0;
        fd_ = ::open(QFile::encodeName(path + ".lock").constData(),
                     O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
        struct stat info{};
        return fd_ >= 0 && ::fstat(fd_, &info) == 0 && S_ISREG(info.st_mode) &&
               info.st_uid == geteuid() && ::flock(fd_, operation | LOCK_NB) == 0;
    }
    void release() {
        if (fd_ >= 0)
            ::close(std::exchange(fd_, -1));
    }

  private:
    int fd_ = -1;
};
} // namespace subathon::server::program
