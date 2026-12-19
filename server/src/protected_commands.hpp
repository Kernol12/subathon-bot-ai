// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #560 (H1, owner decision EE: A; advisor 560.7 O2): the shipping Drogon transport with composed
// protected command routes. A command route's request passes the #264 access step on the Qt
// policy owner (S4 entry, then session_egress::authorize); a resolved session becomes a
// RouteId::protected_route Host command whose reply is the route's HTTP reply. Private header.
#include "session_access.hpp"

#include <cstdint>
#include <string>
#include <subathon/server/protected_route.hpp>
#include <vector>

namespace subathon::server::protected_commands {

// One composed protected GET route answered by a Host command; its index in `commands` is the
// Command's route.
struct CommandRoute {
    std::string target;
    bool require_fresh = false;
};

struct Composition {
    // The #264 composition; its synchronous `routes` stay as they are.
    session_access::Composition access;
    // Appended after `access.routes`, each `GET`.
    std::vector<CommandRoute> commands;
    // In-flight requests per command route (reference-http-v1 l.221).
    std::uint64_t in_flight = 64;
};

// The shipping transport with both route kinds. invalid_options as the #264 factory, and for an
// empty command target or a zero `in_flight`. Defined in protected_commands.cpp.
api_host::Result<std::unique_ptr<api_host::Transport>>
    make_drogon_transport(api_host::DrogonOptions, api_host::ListenersObserver, Composition);

} // namespace subathon::server::protected_commands
