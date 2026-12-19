// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 phase T: fail-closed stubs. Phase C replaces them with the decoder.
#include "login_body_decoder.hpp"

namespace subathon::server::auth_body {

std::variant<BodyCause, LoginLengths> measure_login_body(std::span<const std::byte>) noexcept {
    return BodyCause::invalid_json;
}

bool decode_login_body(std::span<const std::byte>, std::span<std::byte>, std::string &) noexcept {
    return false;
}

std::optional<BodyCause> check_logout_body(std::span<const std::byte>) noexcept {
    return BodyCause::invalid_json;
}

} // namespace subathon::server::auth_body
