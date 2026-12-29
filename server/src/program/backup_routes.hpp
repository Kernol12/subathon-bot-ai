// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1874: the owner's read of the backup status (docs/contracts/http-api-backups-v1.md). The timer's
// dispatcher (host.cpp) serves the route, like the provider status. #1959: the read and the save of
// the backup settings (§4) have an own dispatcher, like setup_time.hpp. #1960: it also serves the
// owner's manual backup (§5).
#include "backup_public_key.hpp"
#include "backup_schedule.hpp"
#include "setup_time.hpp"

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
    // The two calls of a manual backup with its ID (§5, backup_schedule.hpp). On Qt. Nothing while
    // no schedule exists.
    std::function<std::optional<ManualBackup>(const QByteArray &)> back_up, manual_state;
};

// The whole reply. It holds times, fixed names and one flag, and no text from anywhere else.
api_negotiation::Reply project(const BackupStatus &status, BackupPublicKeyStatus key);

inline constexpr std::string_view settings_capability = "api.backup-settings.v1";
inline constexpr std::string_view settings_target = "/api/v1/backups/settings";
inline constexpr std::string_view save_target = "/api/v1/backups/settings/save";

// The closed body of the save (§4), checked before the credentials. Keeps nothing of it.
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte> body) noexcept;

inline constexpr std::string_view now_capability = "api.backup-now.v1";
inline constexpr std::string_view now_target = "/api/v1/backups/now";
// The same for the manual backup (§5).
std::optional<auth_body::BodyCause> check_now(std::span<const std::byte> body) noexcept;

struct Routes {
    std::uint32_t settings, save, now;
};
struct SettingsPorts {
    std::string installation;
    // The server file's settings and the pair in force at the moment of the call, on Qt.
    std::function<const ServerFileConfiguration *()> configuration;
    std::function<BackupSettings()> settings;
    // Puts the pair of a committed save in force (Program::publish_backups). On Qt.
    std::function<void(const SqliteWorkResult &, const std::optional<BackupSettings> &)> publish;
    // As in setup_time::Ports.
    overlay::Clock utc;
    std::function<bool()> current;
    decltype(setup_time::Ports::owner) owner;
    // As in Ports. Called only after the known commit of the unit.
    decltype(Ports::back_up) back_up, manual_state;
};

class Dispatcher final {
  public:
    Dispatcher(Routes routes, SettingsPorts ports) : routes_(routes), ports_(std::move(ports)) {}
    // Whether `view` is a command of these routes.
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: one writer unit, whose completion finishes with the reply.
    void execute(api_host::CommandHandle handle, api_host::CommandView view);

  private:
    struct Operation;
    api_negotiation::Reply reply(Operation &op) const;
    TimerSave run(Operation &op, SqliteWorkContext &context,
                  const SqliteWorkSession &session) const;
    Routes routes_;
    SettingsPorts ports_;
};
} // namespace subathon::server::program::backup_routes
