// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): the username and password rules of docs/contracts/identity-enrollment-v1.md
// §5 (owner decision DM, U1-U4). Pure rules only; the server reaches the password rule through
// its EnrollmentPolicy seam, #1387's directory producers the username rule.
#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace subathon::core::enrollment {

// U1, U2: the folded key (ASCII A-Z to a-z, nothing else changes), or nullopt when U1 refuses:
// 3-32 bytes of a-z, 0-9, '.', '_', '-' after folding, the first a letter or digit.
std::optional<std::string> username_key(std::string_view input);
// U3: at least 8 characters (bytes outside 0x80-0xBF) and at most 1024 bytes, counted on the
// value as received; no normalization and no other rule.
bool password_acceptable(std::span<const std::byte> password);

} // namespace subathon::core::enrollment
