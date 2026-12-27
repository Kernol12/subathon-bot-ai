// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001c (#1118) test seam: never constructed by the server program.
#include <cstdint>
#include <memory>
#include <string>
#include <subathon/server/twitch_http_adapter.hpp>
#include <vector>

namespace subathon::server::twitch::detail {

// Tests only. Each listed host connects to `address`:port instead of its public address, and the
// peer is trusted through `ca_pem` alone (not the system store). TLS still verifies the listed
// host name, so the peer certificate must name id.twitch.tv or api.twitch.tv.
struct LoopbackRoute {
    std::string host; // exactly "id.twitch.tv" or "api.twitch.tv"
    std::uint16_t port;
    // A loopback IP, or a name in .invalid (row N2). The adapter refuses any other address
    // (not_sent, no connection).
    std::string address{"127.0.0.1"};
};

// Which of the two constructors of the adapter makes it.
enum class LoopbackHosts : std::uint8_t { twitch, frankfurter };

struct TwitchHttpLoopback {
    static std::unique_ptr<TwitchHttpAdapter> make(std::vector<LoopbackRoute> routes,
                                                   std::string ca_pem,
                                                   LoopbackHosts hosts = LoopbackHosts::twitch);
};

} // namespace subathon::server::twitch::detail
