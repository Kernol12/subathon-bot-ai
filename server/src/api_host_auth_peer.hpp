// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600) rebase R5: the inert auth token names its peer by an Ingress-issued lease of
// the same peer. Server-private; shared by Ingress::auth_peer and the auth host.
#pragma once
#include "api_host_auth.hpp"

namespace subathon::server::api_host {
struct AuthPeer::Impl {
    PeerLease lease;
    std::shared_ptr<void> peer; // detail::PeerRef: the same peer, type-erased
    // SESSION-012 (#606): Q's first-read observation, consumed once by try_begin_auth.
    std::optional<auth::FirstRead> first_read = std::nullopt;
};
} // namespace subathon::server::api_host
