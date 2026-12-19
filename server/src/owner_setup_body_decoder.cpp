// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 (API-013-DEC): the OwnerSetupRequest decoder over the pure scanner. Both passes run the
// same whole-body check, so pass 2 never writes for a body that pass 1 would refuse.
#include "owner_setup_body_decoder.hpp"

#include <array>
#include <new>
#include <optional>

namespace subathon::server::auth_body {
namespace {

// OS §2 "JSON scan row of this route": the three members and their string bounds (quoted
// token, decoded bytes).
enum SetupMember : std::size_t { kSetupCode, kUsername, kPassword, kSetupMembers };
constexpr std::array<MemberRule, kSetupMembers> kSetupRules{{
    {"setup_code", 1024, 256},
    {"username", 1024, 512},
    {"password", 3074, 1024},
}};
using SetupSlots = std::array<MemberSlot, kSetupMembers>;

// The scan, then the closed schema (OS l.62-64, l.166): an object with exactly the three
// string members.
std::optional<BodyCause> check_setup(std::span<const std::byte> body, SetupSlots &slots) noexcept {
    RootShape root;
    if (auto cause = scan_body(body, kSetupRules, slots, root))
        return cause;
    if (!root.object || root.unknown_member)
        return BodyCause::invalid_primitive;
    for (const auto &slot : slots)
        if (!slot.present || slot.kind != ValueKind::string)
            return BodyCause::invalid_primitive;
    return std::nullopt;
}

std::span<const std::byte> token_of(std::span<const std::byte> body,
                                    const MemberSlot &slot) noexcept {
    return body.subspan(slot.token_at, slot.token_size);
}

} // namespace

std::variant<BodyCause, OwnerSetupLengths>
measure_owner_setup_body(std::span<const std::byte> body) noexcept {
    SetupSlots slots;
    if (auto cause = check_setup(body, slots))
        return *cause;
    return OwnerSetupLengths{slots[kPassword].decoded_size, slots[kSetupCode].decoded_size};
}

bool decode_owner_setup_body(std::span<const std::byte> body, std::span<std::byte> password,
                             std::span<std::byte> setup_code, std::string &username) noexcept {
    SetupSlots slots;
    if (check_setup(body, slots) || password.size() != slots[kPassword].decoded_size ||
        setup_code.size() != slots[kSetupCode].decoded_size)
        return false;
    // The username first: its resize is the only possible allocation and is nonsecret. A
    // failed resize leaves `username` unchanged and writes no secret byte.
    try {
        username.resize(slots[kUsername].decoded_size);
    } catch (const std::bad_alloc &) {
        return false;
    }
    const std::span<std::byte> name{reinterpret_cast<std::byte *>(username.data()),
                                    username.size()};
    return decode_string(token_of(body, slots[kUsername]), name) &&
           decode_string(token_of(body, slots[kPassword]), password) &&
           decode_string(token_of(body, slots[kSetupCode]), setup_code);
}

} // namespace subathon::server::auth_body
