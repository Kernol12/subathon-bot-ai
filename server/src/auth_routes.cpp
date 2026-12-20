// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 phase T stub: fail-closed bodies. No AUTH route is registered, the bridge binds nothing,
// no emitter exists and the secret output refuses; replaced in the implementation.
#include "auth_routes.hpp"

namespace subathon::server::auth_routes {

struct AuthBridge::Impl {};

AuthBridge::AuthBridge() : impl_(std::make_shared<Impl>()) {}
AuthBridge::~AuthBridge() = default;

void AuthBridge::bind(api_host::auth::AuthHost &, StartOriginal, StartOriginal) {}

std::shared_ptr<SessionCredentialEmitter> AuthBridge::claim_login_emitter() { return nullptr; }

std::shared_ptr<identity::SecretOutput> AuthBridge::secret_output() {
    return identity::unavailable_output();
}

api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition composition) {
    if (!composition.auth)
        return api_host::Failure::invalid_options;
    return protected_commands::make_drogon_transport(std::move(options), std::move(observer),
                                                     std::move(composition.base));
}

} // namespace subathon::server::auth_routes
