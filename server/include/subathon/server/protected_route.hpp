// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #560 (H1, owner decision EE: A): the bridge from a composed protected HTTP route to a Host
// command (api_host::RouteId::protected_route). The transport's access step on the Qt policy
// owner turns a resolved request into a Command; the command's input and reply travel through
// the Host as opaque bytes in the forms below. Pure: no Host, transport or Qt dependency.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/session_resolution.hpp>
#include <vector>

namespace subathon::server::protected_route {

// One protected_route command: the composed command route's index and the session lookup of
// the request that passed the access step. The command's unit resolves the lookup again in its
// own transaction; the lookup grants nothing by itself.
struct Command {
    std::uint32_t route = 0;
    SessionLookupRequest lookup;
};

// Byte forms of the Host's opaque command input and reply. decode_* accept exactly the bytes
// the matching encode_* produces and return nullopt for anything else. Any thread.
std::vector<std::byte> encode_command(const Command &);
std::optional<Command> decode_command(std::span<const std::byte>);
std::vector<std::byte> encode_reply(const api_negotiation::Reply &);
std::optional<api_negotiation::Reply> decode_reply(std::span<const std::byte>);

// The in-flight bound of one composed command route (reference-http-v1 l.221: at most 64
// accepted requests; the next one answers 503 unavailable). Taken when a request reaches the
// route, returned when its reply is written or its peer is gone. Any thread.
class InFlight {
  public:
    explicit InFlight(std::uint64_t limit = 64) noexcept : limit_(limit) {}
    // true: one place is taken. false: `limit` places are taken; nothing changes.
    bool try_acquire() noexcept;
    // Returns one place a successful try_acquire took.
    void release() noexcept;
    std::uint64_t count() const noexcept;

  private:
    const std::uint64_t limit_;
    std::atomic<std::uint64_t> count_{0};
};

} // namespace subathon::server::protected_route
