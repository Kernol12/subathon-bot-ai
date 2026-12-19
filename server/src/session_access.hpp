// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-003 (#264): the shipping host's account-ingress composition (#264 comment 7245466744;
// advisor 264.5 Q1 = A, Q3 = A). Protected account access runs on composed GET routes; the host
// installs the SESSION-010 binding over its full route table through the S4 entry, releases each
// protected request's typed handoff to the Qt policy owner and answers there. Private header.
#include "session_egress.hpp"
#include "session_ingress.hpp"

#include <functional>
#include <string>
#include <subathon/server/api_host_drogon.hpp>
#include <vector>

namespace subathon::server::session_access {

// One composed protected GET route. `handler` runs on the Qt policy owner thread only after
// current authorization and returns the route's reply.
struct ProtectedRoute {
    std::string target;
    bool require_fresh = false;
    std::function<api_negotiation::Reply(const ResolvedAccountSession &)> handler;
};

// What the composer (the Qt policy owner) gives the shipping host.
struct Composition {
    // Appended after the host's public routes, each `GET`.
    std::vector<ProtectedRoute> routes;
    // The trusted admitted artifact/profile registry of the binding.
    session_ingress::AdmittedRegistry registry;
    // The deployment's trusted facts. The host fills `routes` (its full table, in order, with
    // the protected purpose) and `listener` before it calls `publish`.
    session_policy::Facts facts;
    // Qt owner thread, once the binding is installed: publishes `facts` through the S4 entry
    // (session_host::publish) and returns the published pin; null refuses readiness.
    std::function<session_policy::Pin(session_ingress::Binding &, const session_policy::Facts &)>
        publish;
    // The Qt policy owner's policy; it outlives the transport.
    session_policy::Policy *policy = nullptr;
    // The installation the host selected (session-transport §3, last paragraph).
    std::string installation_ref;
    session_egress::Resolve resolve;
};

// The shipping Drogon transport with account ingress composed only through the S4 entry. The
// plain factory in api_host_drogon.hpp stays unchanged. Defined with the transport
// (api_host_drogon.cpp); invalid_options when `policy`, `publish` or a route handler is missing.
api_host::Result<std::unique_ptr<api_host::Transport>>
    make_drogon_transport(api_host::DrogonOptions, api_host::ListenersObserver, Composition);

// Qt policy owner thread: the access step for one released handoff of `routes[route]`. Through
// the S4 entry (session_host::execute) it refuses a pin that is no longer current, then
// authorizes (session_egress::authorize) and runs the route's handler only for a resolved
// session. Returns the reply to write; status 0 closes without output.
api_negotiation::Reply execute(const Composition &, std::size_t route,
                               const session_ingress::Handoff &);

} // namespace subathon::server::session_access
