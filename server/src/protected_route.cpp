// SPDX-License-Identifier: GPL-3.0-or-later
// #560 phase T stub (fail closed): the protected_route command and reply codecs and the
// in-flight gate. Phase C replaces every body; until then the codecs decode nothing and the
// gate refuses nothing, so the API-010 rows fail at their own assertions.
#include <subathon/server/protected_route.hpp>

namespace subathon::server::protected_route {

std::vector<std::byte> encode_command(const Command &) { return {}; }
std::optional<Command> decode_command(std::span<const std::byte>) { return std::nullopt; }
std::vector<std::byte> encode_reply(const api_negotiation::Reply &) { return {}; }
std::optional<api_negotiation::Reply> decode_reply(std::span<const std::byte>) {
    return std::nullopt;
}

bool InFlight::try_acquire() noexcept { return true; }
void InFlight::release() noexcept {}
std::uint64_t InFlight::count() const noexcept { return 0; }

} // namespace subathon::server::protected_route
