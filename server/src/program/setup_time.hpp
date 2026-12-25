// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1716: the owner's time settings route (docs/contracts/http-api-setup-time-v1.md). An own
// dispatcher beside the timer's, like overlay_links.hpp. The composition gives the route number.
#include "milestone_read.hpp"
#include "protected_post.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <subathon/server/api_host.hpp>

namespace subathon::server::program::setup_time {
inline constexpr std::string_view capability = "api.setup-time.v1";
inline constexpr std::string_view state_target = "/api/v1/setup/time";

struct Ports {
    std::string installation;
    // The settings in force at the moment of the call, never kept beyond it. On Qt.
    std::function<const ServerFileConfiguration *()> configuration;
    std::function<bool()> current; // the pinned policy, on Qt
    // Inside the unit: pin, session and owner. Only for the current owner it returns what the
    // given action returns.
    std::function<milestone::Access(SqliteWorkContext &, const SqliteWorkSession &,
                                    const SessionLookupRequest &, const milestone::Permission &)>
        owner;
};

class Dispatcher final {
  public:
    Dispatcher(std::uint32_t state, Ports ports) : state_(state), ports_(std::move(ports)) {}
    // Whether `view` is a command of the route.
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: one writer unit, whose completion finishes with the reply.
    void execute(api_host::CommandHandle handle, api_host::CommandView view);

  private:
    std::uint32_t state_;
    Ports ports_;
};
} // namespace subathon::server::program::setup_time
