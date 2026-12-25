// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1729: the owner reads the rules in force (docs/contracts/http-api-setup-rules-v1.md). An own
// dispatcher beside the one of the time settings; the composition gives the route number.
#include "milestone_read.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <subathon/server/api_host.hpp>

namespace subathon::server::program::setup_rules {
inline constexpr std::string_view capability = "api.setup-rules.v1";
inline constexpr std::string_view target = "/api/v1/setup/rules";

// The reply of §2 for the settings in force, or the 503 of §3 for a body over 65,536 bytes.
api_negotiation::Reply reply(const ServerFileConfiguration &file);

struct Ports {
    std::string installation;
    // The settings in force at the moment of the call, never kept beyond it. On Qt.
    std::function<const ServerFileConfiguration *()> configuration;
    std::function<bool()> current; // the pinned policy, on Qt
    // Inside the unit: pin, session and owner, as in setup_time.hpp.
    std::function<milestone::Access(SqliteWorkContext &, const SqliteWorkSession &,
                                    const SessionLookupRequest &, const milestone::Permission &)>
        owner;
};

class Dispatcher final {
  public:
    Dispatcher(std::uint32_t route, Ports ports) : route_(route), ports_(std::move(ports)) {}
    // Whether `view` is a command of this route.
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: one writer unit that writes nothing, whose completion finishes with
    // the reply.
    void execute(api_host::CommandHandle handle, api_host::CommandView view);

  private:
    struct Operation;
    std::uint32_t route_;
    Ports ports_;
};
} // namespace subathon::server::program::setup_rules
