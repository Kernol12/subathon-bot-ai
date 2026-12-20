// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B: the port between the shipping Drogon transport
// (api_host_drogon.cpp) and the AUTH routes (auth_routes.cpp), so the transport library never
// links the auth host. The transport owns the wire: the AUTH POST routes after the command
// routes, the binding's one install_auth call, the guard mapping (1280.7 Q2), the request's
// correlation (1280.7 Q5) and every reply on the peer's IO owner. The extension admits each
// AUTH original on the Qt owner and answers through Replies. Server-private header.
#pragma once

#include "auth_secret_reply.hpp"
#include "protected_commands.hpp"
#include "session_ingress.hpp"
#include "session_transport.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace subathon::server::auth_transport {

// One AUTH POST route: its exact target and the guard purpose the published facts give it.
// `guarded` routes are decoded by the hook's guarded decoder (#1266).
struct Route {
    std::string target;
    AccountTransportPurpose purpose = AccountTransportPurpose::desktop_sign_in;
    bool guarded = false;
};

// The transport's answers for one admitted or refused AUTH request, named by its ticket. Qt
// owner only.
class Replies {
  public:
    virtual ~Replies() = default;
    // Admission refused: the request gets the fixed 503 (BF correction 22). false when it no
    // longer waits for a reply.
    virtual bool refuse(std::uint64_t ticket) noexcept = 0;
    // EG A1: hands `reply` to the request's IO owner, which writes the 200 with the K1 lines and
    // the admitted correlation from it and wipes it right after the fill. true only when the
    // request still waits for its reply; then `reply` is taken. false leaves it with the caller.
    virtual bool deliver(std::uint64_t ticket,
                         std::unique_ptr<auth_reply::SecretReply> &reply) noexcept = 0;
};

class Extension {
  public:
    virtual ~Extension() = default;
    // The AUTH routes in table order; read once when the transport is built.
    virtual std::vector<Route> routes() const = 0;
    // Qt owner, cold, inside Transport::start before listener registration: the hook of the
    // binding's single install_auth call. nullopt refuses the start.
    virtual std::optional<session_ingress::AuthHook> hook() = 0;
    // The peer's IO owner, inside the request callback after the binding released `handoff`,
    // whose guard passed and which holds a job or a recorded refusal: one AUTH original on
    // routes()[route]. Before it returns the extension takes the AuthPeer of `lease` and
    // attaches the first read of `request` (TB §3); it then admits on the Qt owner and answers
    // through `replies` with `ticket`. false: nothing was queued.
    virtual bool admit(api_host::Ingress &ingress, const api_host::PeerLease &lease,
                       bounded_http::Request &request, session_ingress::Handoff handoff,
                       std::size_t route, std::shared_ptr<Replies> replies,
                       std::uint64_t ticket) = 0;
};

// The #560 transport with the extension's AUTH routes. invalid_options as the #560 factory, and
// for a null extension or an AUTH target that is empty, not absolute or repeated. Defined with
// the transport (api_host_drogon.cpp).
api_host::Result<std::unique_ptr<api_host::Transport>>
    make_drogon_transport(api_host::DrogonOptions, api_host::ListenersObserver,
                          protected_commands::Composition, std::shared_ptr<Extension>);

} // namespace subathon::server::auth_transport
