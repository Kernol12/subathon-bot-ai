// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 (API-013-DEC): the pure JSON body scanner under the login and owner-setup decoders.
// It applies the reference "JSON request scan" row (reference-http-v1 l.219, phase 4 at
// l.269-275) to a borrowed body, with per-member string limits for the root object's members.
// It owns offsets and counters only, never plaintext, and allocates nothing. Std only: no Qt,
// Drogon, SQL or host header.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace subathon::server::auth_body {

// The first failure of a body, in the phase-4 order of reference-http-v1: the whole-body bound
// and every scan excess (resource_limit, at the first excess), invalid UTF-8, a BOM or a lone
// surrogate (invalid_encoding), other JSON syntax, a duplicate decoded key or a trailing value
// (invalid_json), then the closed schema (invalid_primitive). The wire mapping is #1280's.
enum class BodyCause : std::uint8_t {
    invalid_encoding,
    invalid_json,
    invalid_primitive,
    resource_limit,
};

enum class ValueKind : std::uint8_t { string, number, boolean, null, array, object };

// A root-object member with its own string bounds: the raw quoted token (quotes and escapes
// included) and the decoded UTF-8 bytes. Members not named use the reference row (1024, 512).
struct MemberRule {
    std::string_view name;
    std::size_t max_quoted;
    std::size_t max_decoded;
};

// What the scan found for one named member: its kind, its raw token (offset and size in the
// body) and, for a string, the decoded byte length; `truth` holds a boolean's value.
struct MemberSlot {
    bool present = false;
    ValueKind kind = ValueKind::null;
    std::size_t token_at = 0;
    std::size_t token_size = 0;
    std::size_t decoded_size = 0;
    bool truth = false;
};

// The root value: whether it is an object, its member count and whether it has a member that
// no rule names.
struct RootShape {
    bool object = false;
    std::size_t members = 0;
    bool unknown_member = false;
};

// Scans the whole body. Returns the cause of the first scan failure (resource_limit,
// invalid_encoding or invalid_json; the schema is the caller's), or nullopt with one slot per
// rule (same order) and the root shape filled in. `slots.size()` must equal `rules.size()`.
std::optional<BodyCause> scan_body(std::span<const std::byte> body,
                                   std::span<const MemberRule> rules, std::span<MemberSlot> slots,
                                   RootShape &root) noexcept;

// Writes the decoded bytes of a string token that scan_body accepted (quotes included in
// `token`) straight into `out`, byte by byte. Returns false, writing nothing, when `out.size()`
// differs from the decoded length.
bool decode_string(std::span<const std::byte> token, std::span<std::byte> out) noexcept;

} // namespace subathon::server::auth_body
