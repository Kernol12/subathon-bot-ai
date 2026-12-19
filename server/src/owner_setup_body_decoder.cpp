// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 phase T: fail-closed stubs. Phase C replaces them with the decoder.
#include "owner_setup_body_decoder.hpp"

namespace subathon::server::auth_body {

std::variant<BodyCause, OwnerSetupLengths>
measure_owner_setup_body(std::span<const std::byte>) noexcept {
    return BodyCause::invalid_json;
}

bool decode_owner_setup_body(std::span<const std::byte>, std::span<std::byte>, std::span<std::byte>,
                             std::string &) noexcept {
    return false;
}

} // namespace subathon::server::auth_body
