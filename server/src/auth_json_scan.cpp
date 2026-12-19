// SPDX-License-Identifier: GPL-3.0-or-later
// #1452 phase T: fail-closed stubs. Phase C replaces them with the scanner.
#include "auth_json_scan.hpp"

namespace subathon::server::auth_body {

std::optional<BodyCause> scan_body(std::span<const std::byte>, std::span<const MemberRule>,
                                   std::span<MemberSlot>, RootShape &) noexcept {
    return BodyCause::invalid_json;
}

bool decode_string(std::span<const std::byte>, std::span<std::byte>) noexcept { return false; }

} // namespace subathon::server::auth_body
