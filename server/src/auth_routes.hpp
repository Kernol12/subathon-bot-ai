// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B: the AUTH routes of the shipping Drogon transport. Composition
// (#1429) builds these parts; #1306 enables the capabilities.
// - Routes: POST /api/v1/login (purpose desktop_sign_in, EI A), POST /api/v1/owner-setup
//   (guarded initial_owner, purpose public_pre_session, ET A) and POST
//   /api/v1/reauthenticate (answered 503 after phases 1-3). The Host does not offer the last
//   one until #1445 (http-api-login-v1 §1).
// - One cold install_auth call with the concrete decoders (auth_route_decoders.hpp) and the
//   AuthHost's reservation port; the shared elapsed source stays the host's (R606-4).
// - Replies on the peer's IO owner: guard refusals 403 not_authorized (1280.7 Q2); the
//   refusal set of a sign_in original 403 not_authorized; every other refusal, admission
//   refusal or original ending without a reply the fixed 503 (BF correction 22; EH = B2);
//   secrets through the EG A1 carrier (auth_secret_reply.hpp), never an OwnedReply. A valid
//   X-Subathon-Correlation-Id is echoed (1280.7 Q5).
// Server-private header.
#pragma once

#include "api_host_auth.hpp"
#include "identity_enrollment.hpp"
#include "protected_commands.hpp"

#include <functional>
#include <memory>
#include <string_view>
#include <subathon/server/session_lifecycle.hpp>

namespace subathon::server::auth_routes {

inline constexpr std::string_view login_target = "/api/v1/login";
inline constexpr std::string_view owner_setup_target = "/api/v1/owner-setup";
inline constexpr std::string_view reauthenticate_target = "/api/v1/reauthenticate";

// Qt owner: takes one admitted original (production: LoginIssue::start_original for sign_in,
// identity::InitialOwner::start for initial_owner).
using StartOriginal = std::function<void(api_host::auth::AuthRequestHandle)>;

// The auth side of the transport, shared with the parts that answer AUTH originals.
class AuthBridge final {
  public:
    // `login_only` (#1877): the transport gets the login route alone, and owner setup never starts.
    explicit AuthBridge(bool login_only = false);
    ~AuthBridge();
    AuthBridge(const AuthBridge &) = delete;
    AuthBridge &operator=(const AuthBridge &) = delete;
    // Cold, Qt owner, once: after the Host and its AuthHost exist and before Host::start. The
    // transport installs `host`'s reservation port, admits AUTH originals through
    // try_begin_auth / try_begin_guarded and passes each admitted one to its starter.
    void bind(api_host::auth::AuthHost &host, StartOriginal login, StartOriginal owner_setup);
    // Qt owner: an emitter bound to the sign_in original whose login starter call is running
    // (production: LoginIssue::start_original claims it there); outside a starter call it is
    // bound to nothing (R1280W-1). publish writes the LoginResult into a carrier and hands it to
    // that original's peer (200, K1, correlation); handed_to_emitter only when that request
    // still waits for its reply, otherwise delivery_unknown.
    std::shared_ptr<SessionCredentialEmitter> claim_login_emitter();
    // Qt owner: IE E5's secret output for the initial_owner original admitted last (M1 drives
    // one at a time). reserve() refuses without such an original; deliver() writes the
    // OwnerSetupResult into a carrier and hands it to the peer; release() ends the binding.
    std::shared_ptr<identity::SecretOutput> secret_output();

    // The bridge's state and the transport's extension (auth_transport.hpp), defined in
    // auth_routes.cpp.
    struct Impl;
    const std::shared_ptr<Impl> &impl() const noexcept { return impl_; }

  private:
    std::shared_ptr<Impl> impl_;
};

struct Composition {
    // The #264/#560 composition; its routes stay as they are.
    protected_commands::Composition base;
    // Bound (AuthBridge::bind) after this transport is built and before Host::start.
    std::shared_ptr<AuthBridge> auth;
};

// The shipping transport with the AUTH routes. invalid_options as the #560 factory, and for a
// null `auth`.
api_host::Result<std::unique_ptr<api_host::Transport>>
    make_drogon_transport(api_host::DrogonOptions, api_host::ListenersObserver, Composition);

} // namespace subathon::server::auth_routes
