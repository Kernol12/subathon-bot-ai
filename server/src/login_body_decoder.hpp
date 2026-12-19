// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 (API-013-DEC): the two-pass LoginRequest decoder (http-api-login-v1 §2) and the
// LogoutRequest body check. The shape mirrors #1129's route-decoder port (rebase part 2
// l.128-144), so #1280's adapter only forwards: pass 1 measures a borrowed body and keeps no
// plaintext; pass 2 writes the decoded password straight into caller storage with no
// intermediate string and yields the username as nonsecret selection.
#pragma once

#include "auth_json_scan.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <variant>

namespace subathon::server::auth_body {

// Pass 1's result for an accepted login body: the decoded password length (≤1024) and the
// optional `remember` member (absent counts as false; true is the route's 503, LG l.55).
struct LoginLengths {
    std::size_t password_bytes = 0;
    bool remember = false;
};

// Pass 1: scans the whole body (≤4096 bytes) and checks the closed schema: `username` string
// (≤512 decoded, ≤1024 quoted), `password` string (≤1024 decoded, ≤3074 quoted), optional
// `remember` boolean, nothing else. Returns the first failure's cause or the lengths.
std::variant<BodyCause, LoginLengths> measure_login_body(std::span<const std::byte> body) noexcept;

// Pass 2: re-checks the body as pass 1 does. If it is accepted and `password.size()` equals the
// decoded length, writes the username into `username` and the decoded password bytes into
// `password`, and returns true. Otherwise returns false and changes neither output.
bool decode_login_body(std::span<const std::byte> body, std::span<std::byte> password,
                       std::string &username) noexcept;

// LogoutRequest is exactly the empty object (LG l.48-49). Returns nullopt when it is, else the
// cause.
std::optional<BodyCause> check_logout_body(std::span<const std::byte> body) noexcept;

} // namespace subathon::server::auth_body
