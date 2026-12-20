// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG): the concrete route decoders the AUTH hook runs, thin adapters from the
// SESSION-010 decoder ports (host-auth rebase part 2 l.116-149, l.172-185) to #1452's pure
// decoders (login_body_decoder.hpp, owner_setup_body_decoder.hpp; 1452.1). Pass 1 keeps no
// plaintext; pass 2 writes the secrets straight into the reserved job. Under EH = B2 (owner,
// 1280.5) a refused body carries no cause: the hook records an empty handle and the route
// answers the fixed 503 (host-auth rebase part 3 item 9).
#pragma once

#include "session_ingress.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace subathon::server::auth_routes {

// POST /api/v1/login (http-api-login-v1 §2). Pass 1 refuses every body #1452 refuses and an
// accepted body with `remember: true` (LG l.55: remembered login is unavailable); otherwise it
// returns the decoded password length. Pass 2 writes the password and gives the username as
// the selection; false (nothing written) when the span size differs from pass 1's length.
class LoginRouteDecoder final : public session_ingress::AuthRouteDecoder {
  public:
    std::optional<std::size_t> measure(std::span<const std::byte> body) noexcept override;
    bool decode(std::span<const std::byte> body, std::span<std::byte> password,
                std::string &selection) noexcept override;
};

// POST /api/v1/owner-setup (http-api-owner-setup-v1 §2). Pass 1 gives {password, setup code}
// lengths. Pass 2 writes both and gives the username as the selection and as `username`
// (OS §2 last paragraph); false (nothing written) when a span size differs.
class OwnerSetupRouteDecoder final : public session_ingress::GuardedRouteDecoder {
  public:
    std::optional<session_ingress::GuardedLengths>
    measure(std::span<const std::byte> body) noexcept override;
    bool decode(std::span<const std::byte> body, std::span<std::byte> password,
                std::span<std::byte> token,
                session_ingress::GuardedSelection &selection) noexcept override;
};

} // namespace subathon::server::auth_routes
