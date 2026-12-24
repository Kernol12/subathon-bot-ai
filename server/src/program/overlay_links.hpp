// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1649: the owner's overlay link routes (docs/contracts/http-api-overlay-links-v1.md). An own
// dispatcher beside the timer's, like logout_route.hpp. The composition gives the route numbers.
#include "milestone_read.hpp"
#include "overlay_grants.hpp"
#include "protected_post.hpp"

#include <cstdint>
#include <string_view>
#include <subathon/server/api_host.hpp>

namespace subathon::server::program::overlay_links {
inline constexpr std::string_view capability = "api.overlay-links.v1";
inline constexpr std::string_view state_target = "/api/v1/overlay-links";
inline constexpr std::string_view issue_target = "/api/v1/overlay-links/issue";
inline constexpr std::string_view revoke_target = "/api/v1/overlay-links/revoke";

// The closed body of both POSTs (§2), checked on the IO owner before the credentials.
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte>) noexcept;

struct Routes {
    std::uint32_t state = 0, issue = 0, revoke = 0;
};

struct Ports {
    const overlay::Grants *grants = nullptr; // lives through the writer drain
    std::string origin;                      // of the links; empty refuses issue
    std::function<bool()> current;           // the pinned policy, on Qt
    // Inside the unit: pin, session and owner. Only for the current owner it returns what the
    // given action returns.
    std::function<milestone::Access(SqliteWorkContext &, const SqliteWorkSession &,
                                    const SessionLookupRequest &, const milestone::Permission &)>
        owner;
};

class Dispatcher final {
  public:
    Dispatcher(Routes routes, Ports ports) : routes_(routes), ports_(std::move(ports)) {}
    // Whether `view` is a command of one of the three routes.
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: one writer unit, whose completion finishes with the reply.
    void execute(api_host::CommandHandle, api_host::CommandView);

  private:
    struct Operation;
    overlay::Change run(Operation &, SqliteWorkContext &, const SqliteWorkSession &) const;
    api_negotiation::Reply reply(const Operation &) const;

    Routes routes_;
    Ports ports_;
};
} // namespace subathon::server::program::overlay_links
