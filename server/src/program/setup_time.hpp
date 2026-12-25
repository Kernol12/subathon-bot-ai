// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1716, #1678: the owner's time settings routes (docs/contracts/http-api-setup-time-v1.md). An own
// dispatcher beside the timer's, like overlay_links.hpp. The composition gives the route numbers.
#include "milestone_read.hpp"
#include "overlay_grants.hpp"
#include "protected_post.hpp"
#include "setup_sections.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <subathon/server/api_host.hpp>

namespace subathon::server::program::setup_time {
inline constexpr std::string_view capability = "api.setup-time.v1";
inline constexpr std::string_view state_target = "/api/v1/setup/time";
inline constexpr std::string_view save_target = "/api/v1/setup/time/save";

// The closed body of the save (§3), checked before the credentials. Keeps nothing of it.
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte> body) noexcept;

struct Routes {
    std::uint32_t state, save;
};

struct Ports {
    std::string installation;
    // The settings in force at the moment of the call, never kept beyond it. On Qt.
    std::function<const ServerFileConfiguration *()> configuration;
    // Puts the settings of a committed save in force (Program::publish). On Qt.
    std::function<void(const SqliteWorkResult &, std::unique_ptr<const ServerFileConfiguration>)>
        publish;
    overlay::Clock utc;            // the time of a save, inside the unit
    std::function<bool()> current; // the pinned policy, on Qt
    // Inside the unit: pin, session and owner. Only for the current owner it returns what the
    // given action returns.
    std::function<milestone::Access(SqliteWorkContext &, const SqliteWorkSession &,
                                    const SessionLookupRequest &, const milestone::Permission &)>
        owner;
};

class Dispatcher final {
  public:
    Dispatcher(Routes routes, Ports ports) : routes_(routes), ports_(std::move(ports)) {}
    // Whether `view` is a command of these routes.
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: one writer unit, whose completion finishes with the reply.
    void execute(api_host::CommandHandle handle, api_host::CommandView view);

  private:
    struct Operation;
    TimerSave run(Operation &op, SqliteWorkContext &context,
                  const SqliteWorkSession &session) const;
    Routes routes_;
    Ports ports_;
};
} // namespace subathon::server::program::setup_time
