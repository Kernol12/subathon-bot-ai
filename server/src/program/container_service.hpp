// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backup_public_key.hpp"

#include <QDir>
#include <QStringList>
#include <cstdint>
#include <fcntl.h>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <subathon/server/credential_storage.hpp>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <utility>
#include <variant>

// subathon-server container-service ID (#1498): the service in the container image, which has no
// shell for the native preflight. main.cpp checks the fixed mounts below before the ordinary start
// without --deployment. A refusal is exit code 1 and the line "container.refused CATEGORY" without
// a path. Nothing is repaired or made. One source at two places is refused, also if the keys or the
// configuration lie below the data folder. An empty store beside a backup is no new site.
namespace subathon::server::program::container {
// What the service sees at one path, which may be a link.
struct Entry {
    mode_t mode = 0;
    uid_t uid = 0;
    gid_t gid = 0;
    std::uint64_t links = 1;
    std::pair<std::uint64_t, std::uint64_t> file; // Device and inode.
    bool mount = false;                           // The top of a mount of its own.
    bool read_only = false;                       // Its file system.
    bool writable = false;                        // For this process.
    bool readable = false;                        // The same. A folder can also be entered.
    bool empty = false;                           // A folder without an entry, a file of 0 bytes.
};
using Look = std::function<std::optional<Entry>(const std::string &path)>;

inline const std::string configuration = "/etc/subathon/server/server.json",
                         credential = "/etc/subathon/keys/credential.key",
                         store = "/var/lib/subathon/state/store.sqlite",
                         runtime = "/run/subathon-server";

// The category of the first failed check, or nothing if the site is good. Parents come first.
[[nodiscard]] inline std::string refusal(uid_t uid, gid_t gid, const Look &look) {
    if (uid == 0 || gid == 0)
        return "identity";
    struct Place {
        const char *category;
        std::string path;
        mode_t mode;
        bool mount, writable;
    };
    const Place places[]{
        {"release", "/opt/subathon", S_IFDIR | 0755, false, false},
        {"configuration", "/etc/subathon/server", S_IFDIR | 0700, true, false},
        {"configuration", configuration, S_IFREG | 0600, false, false},
        {"public", "/etc/subathon/server/backup-public.key", S_IFREG | 0644, false, false},
        {"credential", "/etc/subathon/keys", S_IFDIR | 0700, true, false},
        {"credential", credential, S_IFREG | 0400, false, false},
        {"data", "/var/lib/subathon", S_IFDIR | 0700, true, true},
        {"data", "/var/lib/subathon/state", S_IFDIR | 0700, false, true},
        {"store", store, S_IFREG | 0600, false, true},
        {"assets", "/var/lib/subathon/assets", S_IFDIR | 0700, false, true},
        {"backups", "/var/lib/subathon/state/backups", S_IFDIR | 0700, false, true},
        {"runtime", runtime, S_IFDIR | 0700, true, true},
    };
    std::set<std::pair<std::uint64_t, std::uint64_t>> files;
    bool new_store = false;
    for (const auto &[category, path, mode, mount, writable] : places) {
        for (std::size_t end = 0; end != path.npos; end = path.find('/', end + 1)) {
            const auto above = look(end == 0 ? "/" : path.substr(0, end));
            if (!above || !S_ISDIR(above->mode) || (above->uid != 0 && above->uid != uid) ||
                (above->mode & 0022) != 0)
                return category;
        }
        const bool release = path == places[0].path;
        const auto found = look(path);
        if (!found || found->mode != mode || found->uid != (release ? 0 : uid) ||
            found->gid != (release ? 0 : gid) || (S_ISREG(mode) && found->links != 1) ||
            found->mount != mount || found->read_only == writable || found->writable != writable ||
            !found->readable || (path == runtime && !found->empty) ||
            !files.insert(found->file).second)
            return category;
        if (path == store)
            new_store = found->empty;
        if (category == std::string_view("backups") && new_store && !found->empty)
            return "store";
    }
    return {};
}

[[nodiscard]] inline std::optional<Entry> look(const std::string &path) {
    struct statx info{};
    struct statvfs system{};
    if (::statx(AT_FDCWD, path.c_str(), AT_SYMLINK_NOFOLLOW, STATX_BASIC_STATS, &info) != 0 ||
        ::statvfs(path.c_str(), &system) != 0)
        return {};
    return Entry{info.stx_mode,
                 info.stx_uid,
                 info.stx_gid,
                 info.stx_nlink,
                 {std::uint64_t{info.stx_dev_major} << 32 | info.stx_dev_minor, info.stx_ino},
                 (info.stx_attributes & STATX_ATTR_MOUNT_ROOT) != 0,
                 (system.f_flag & ST_RDONLY) != 0,
                 ::faccessat(AT_FDCWD, path.c_str(), W_OK, AT_EACCESS) == 0,
                 ::faccessat(AT_FDCWD, path.c_str(), S_ISDIR(info.stx_mode) ? R_OK | X_OK : R_OK,
                             AT_EACCESS) == 0,
                 !S_ISDIR(info.stx_mode) ? info.stx_size == 0
                                         : QDir(QString::fromStdString(path))
                                               .isEmpty(QDir::AllEntries | QDir::Hidden |
                                                        QDir::System | QDir::NoDotAndDotDot)};
}

// Whether the folder `server` or `keys` lies below `data`. A bind mount keeps device and inode.
// This follows no link. Only a folder that cannot be listed is skipped. Everything else that cannot
// be looked up counts as found.
[[nodiscard]] inline bool below(const std::string &data, const std::string &server,
                                const std::string &keys) {
    using namespace std::filesystem;
    struct stat one{}, two{}, found{};
    if (::lstat(server.c_str(), &one) != 0 || ::lstat(keys.c_str(), &two) != 0)
        return true;
    const auto is = [&found](const struct stat &input) {
        return found.st_dev == input.st_dev && found.st_ino == input.st_ino;
    };
    std::error_code error;
    recursive_directory_iterator at(data, directory_options::skip_permission_denied, error), end;
    for (; !error && at != end; at.increment(error))
        if (::lstat(at->path().c_str(), &found) != 0 || is(one) || is(two))
            return true;
    return bool(error);
}

// The same for this process, and both keys can be used. The key is dropped again. From here on
// only this user gets rights to new files.
[[nodiscard]] inline std::string refusal() {
    ::umask(0077);
    if (const auto category = refusal(::geteuid(), ::getegid(), look); !category.empty())
        return category;
    if (below("/var/lib/subathon", "/etc/subathon/server", "/etc/subathon/keys"))
        return "data";
    if (read_backup_public_key(QString::fromStdString(configuration)).status !=
        BackupPublicKeyStatus::usable)
        return "public";
    return std::holds_alternative<CredentialKey>(provision({credential})) ? "" : "credential";
}

// The ordinary start that follows.
[[nodiscard]] inline QStringList arguments(const QString &installation) {
    return {"--configuration",     QString::fromStdString(configuration),
            "--database",          QString::fromStdString(store),
            "--installation",      installation,
            "--runtime-directory", QString::fromStdString(runtime),
            "--credential-key",    QString::fromStdString(credential)};
}
} // namespace subathon::server::program::container
