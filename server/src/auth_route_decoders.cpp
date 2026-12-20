// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG): the route decoders as thin adapters over #1452's pure decoders
// (auth_route_decoders.hpp). Neither keeps plaintext outside the spans the hook passes.
#include "auth_route_decoders.hpp"

#include "login_body_decoder.hpp"
#include "owner_setup_body_decoder.hpp"

#include <variant>

namespace subathon::server::auth_routes {
namespace ab = auth_body;

std::optional<std::size_t> LoginRouteDecoder::measure(std::span<const std::byte> body) noexcept {
    const auto measured = ab::measure_login_body(body);
    const auto *lengths = std::get_if<ab::LoginLengths>(&measured);
    if (!lengths || lengths->remember) // LG l.55: remembered login is unavailable
        return std::nullopt;
    return lengths->password_bytes;
}

bool LoginRouteDecoder::decode(std::span<const std::byte> body, std::span<std::byte> password,
                               std::string &selection) noexcept {
    // Pass 2 refuses what pass 1 refused, `remember: true` included, before writing anything.
    const auto length = measure(body);
    if (!length || *length != password.size())
        return false;
    return ab::decode_login_body(body, password, selection);
}

std::optional<session_ingress::GuardedLengths>
OwnerSetupRouteDecoder::measure(std::span<const std::byte> body) noexcept {
    const auto measured = ab::measure_owner_setup_body(body);
    const auto *lengths = std::get_if<ab::OwnerSetupLengths>(&measured);
    if (!lengths)
        return std::nullopt;
    return session_ingress::GuardedLengths{lengths->password_bytes, lengths->setup_code_bytes};
}

bool OwnerSetupRouteDecoder::decode(std::span<const std::byte> body, std::span<std::byte> password,
                                    std::span<std::byte> token,
                                    session_ingress::GuardedSelection &selection) noexcept {
    std::string username;
    try {
        if (!ab::decode_owner_setup_body(body, password, token, username))
            return false;
        // OS §2: the username is both the original selection and the guarded username.
        selection.selection = username;
        selection.username = std::move(username);
        return true;
    } catch (...) {
        session_ingress::detail::wipe(password);
        session_ingress::detail::wipe(token);
        return false;
    }
}

} // namespace subathon::server::auth_routes
