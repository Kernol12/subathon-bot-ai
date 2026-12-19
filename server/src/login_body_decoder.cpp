// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 (API-013-DEC): the LoginRequest decoder and the LogoutRequest body check over the pure
// scanner. Both passes run the same whole-body check, so pass 2 never writes for a body that
// pass 1 would refuse.
#include "login_body_decoder.hpp"

#include <array>
#include <new>

namespace subathon::server::auth_body {
namespace {

// LG §2: the login members and their string bounds (quoted token, decoded bytes). Only the
// password changes the reference row; `remember` is a boolean and keeps the reference bounds.
enum LoginMember : std::size_t { kUsername, kPassword, kRemember, kLoginMembers };
constexpr std::array<MemberRule, kLoginMembers> kLoginRules{{
    {"username", 1024, 512},
    {"password", 3074, 1024},
    {"remember", 1024, 512},
}};
using LoginSlots = std::array<MemberSlot, kLoginMembers>;

// The scan, then the closed schema (LG l.139-140): an object with string `username` and
// `password`, an optional boolean `remember` and no other member.
std::optional<BodyCause> check_login(std::span<const std::byte> body, LoginSlots &slots) noexcept {
    RootShape root;
    if (auto cause = scan_body(body, kLoginRules, slots, root))
        return cause;
    const auto is_string = [&](LoginMember m) {
        return slots[m].present && slots[m].kind == ValueKind::string;
    };
    if (!root.object || root.unknown_member || !is_string(kUsername) || !is_string(kPassword) ||
        (slots[kRemember].present && slots[kRemember].kind != ValueKind::boolean))
        return BodyCause::invalid_primitive;
    return std::nullopt;
}

std::span<const std::byte> token_of(std::span<const std::byte> body,
                                    const MemberSlot &slot) noexcept {
    return body.subspan(slot.token_at, slot.token_size);
}

} // namespace

std::variant<BodyCause, LoginLengths> measure_login_body(std::span<const std::byte> body) noexcept {
    LoginSlots slots;
    if (auto cause = check_login(body, slots))
        return *cause;
    return LoginLengths{slots[kPassword].decoded_size,
                        slots[kRemember].present && slots[kRemember].truth};
}

bool decode_login_body(std::span<const std::byte> body, std::span<std::byte> password,
                       std::string &username) noexcept {
    LoginSlots slots;
    if (check_login(body, slots) || password.size() != slots[kPassword].decoded_size)
        return false;
    // The username first: its resize is the only possible allocation and is nonsecret. A
    // failed resize leaves `username` unchanged and writes no password byte.
    try {
        username.resize(slots[kUsername].decoded_size);
    } catch (const std::bad_alloc &) {
        return false;
    }
    const std::span<std::byte> name{reinterpret_cast<std::byte *>(username.data()),
                                    username.size()};
    return decode_string(token_of(body, slots[kUsername]), name) &&
           decode_string(token_of(body, slots[kPassword]), password);
}

std::optional<BodyCause> check_logout_body(std::span<const std::byte> body) noexcept {
    RootShape root;
    if (auto cause = scan_body(body, {}, {}, root))
        return cause;
    if (!root.object || root.members != 0)
        return BodyCause::invalid_primitive;
    return std::nullopt;
}

} // namespace subathon::server::auth_body
