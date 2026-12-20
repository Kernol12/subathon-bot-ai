// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 phase T stub: fail-closed bodies (every body refused); replaced in the implementation.
#include "auth_route_decoders.hpp"

namespace subathon::server::auth_routes {

std::optional<std::size_t> LoginRouteDecoder::measure(std::span<const std::byte>) noexcept {
    return std::nullopt;
}

bool LoginRouteDecoder::decode(std::span<const std::byte>, std::span<std::byte>,
                               std::string &) noexcept {
    return false;
}

std::optional<session_ingress::GuardedLengths>
OwnerSetupRouteDecoder::measure(std::span<const std::byte>) noexcept {
    return std::nullopt;
}

bool OwnerSetupRouteDecoder::decode(std::span<const std::byte>, std::span<std::byte>,
                                    std::span<std::byte>,
                                    session_ingress::GuardedSelection &) noexcept {
    return false;
}

} // namespace subathon::server::auth_routes
