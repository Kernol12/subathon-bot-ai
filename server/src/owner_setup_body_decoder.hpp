// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 (API-013-DEC): the two-pass OwnerSetupRequest decoder (http-api-owner-setup-v1 §2) for
// the M1 guarded route. The shape mirrors #1266's guarded route-decoder port (rebase part 2
// l.172-180): pass 1 measures both secrets on a borrowed body and keeps no plaintext; pass 2
// writes the password and the setup code straight into caller storage with no intermediate
// string and yields the username as nonsecret metadata.
#pragma once

#include "auth_json_scan.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <variant>

namespace subathon::server::auth_body {

// Pass 1's result for an accepted owner-setup body, in the guarded port's order (password,
// code/token).
struct OwnerSetupLengths {
    std::size_t password_bytes = 0;
    std::size_t setup_code_bytes = 0;
};

// Pass 1: scans the whole body (≤4096 bytes) and checks the closed schema: exactly the string
// members `setup_code` (≤256 decoded, ≤1024 quoted), `username` (≤512, ≤1024) and `password`
// (≤1024, ≤3074). Returns the first failure's cause or the lengths.
std::variant<BodyCause, OwnerSetupLengths>
measure_owner_setup_body(std::span<const std::byte> body) noexcept;

// Pass 2: re-checks the body as pass 1 does. If it is accepted and both span sizes equal the
// decoded lengths, writes the username, the password and the setup code, and returns true.
// Otherwise returns false and changes no output.
bool decode_owner_setup_body(std::span<const std::byte> body, std::span<std::byte> password,
                             std::span<std::byte> setup_code, std::string &username) noexcept;

} // namespace subathon::server::auth_body
