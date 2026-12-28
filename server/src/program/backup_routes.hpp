// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1874: the owner's read of the backup status (docs/contracts/http-api-backups-v1.md). The timer's
// dispatcher (host.cpp) serves the route, like the provider status.
#include "backup_public_key.hpp"
#include "backup_schedule.hpp"

#include <functional>
#include <optional>
#include <string_view>
#include <subathon/server/api_negotiation.hpp>

namespace subathon::server::program::backup_routes {
inline constexpr std::string_view capability = "api.backup-status.v1";
inline constexpr std::string_view status_target = "/api/v1/backups/status";

struct Ports {
    // In the writer unit, once per request and only for the current owner.
    std::function<BackupPublicKeyStatus()> key;
    // On Qt. Nothing while no schedule exists.
    std::function<std::optional<BackupStatus>()> status;
};

// The whole reply. It holds times, fixed names and one flag, and no text from anywhere else.
api_negotiation::Reply project(const BackupStatus &status, BackupPublicKeyStatus key);
} // namespace subathon::server::program::backup_routes
