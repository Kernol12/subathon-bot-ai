// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #560 (H1, owner decision EE: A; advisor 560.7 O2): the shipping Drogon transport with composed
// protected command routes. A command route's request passes the #264 access step on the Qt
// policy owner (S4 entry, then session_egress::authorize); a resolved session becomes a
// RouteId::protected_route Host command whose reply is the route's HTTP reply. Private header.
#include "session_access.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <subathon/server/protected_route.hpp>
#include <variant>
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
// empty command target or a zero `in_flight`. Defined with the transport (api_host_drogon.cpp).
api_host::Result<std::unique_ptr<api_host::Transport>>
    make_drogon_transport(api_host::DrogonOptions, api_host::ListenersObserver, Composition);

// What one access step gives the transport: the reply to write (a refusal; status 0 closes
// without output) or the protected_route command input (protected_route::encode_command).
using Access = std::variant<api_negotiation::Reply, std::vector<std::byte>>;

// Qt policy owner thread (advisor 560.7 O7): the #264 access step of session_access::execute for
// command route `route` of the transport composed with `composition`. Through the S4 entry it
// refuses a pin that is no longer current, then authorizes with session_egress::authorize
// unchanged; a resolved session becomes the command {route, {installation, the request's original
// digest}}, whose unit resolves the session again in its own transaction. Defined in
// protected_commands.cpp.
Access access(const session_access::Composition &composition, std::uint32_t route,
              bool require_fresh, const session_ingress::Handoff &);

} // namespace subathon::server::protected_commands
