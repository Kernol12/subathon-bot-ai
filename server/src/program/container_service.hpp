// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <sys/types.h>
#include <utility>

// subathon-server container-service ID (#1498): the service in the container image.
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
    bool writable = false;                        // For this process, which can also read it.
    bool empty = false;                           // A folder without an entry.
};
using Look = std::function<std::optional<Entry>(const std::string &path)>;

// Inert: the category of the first failed check, or nothing if the site is good.
[[nodiscard]] inline std::string refusal(uid_t, gid_t, const Look &) { return {}; }
} // namespace subathon::server::program::container
