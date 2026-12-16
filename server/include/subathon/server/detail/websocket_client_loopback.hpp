// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-WS (#1347) test seam: never constructed by the server program.
#include <memory>
#include <string>
#include <subathon/server/websocket_client.hpp>

namespace subathon::server::websocket_client::detail {

// Tests only. The same adapter as make_qt_port, except that its trust store is exactly the
// certificates in ca_pem (PEM) instead of the system store. Peer and host name (or IP address)
// verification stay on.
[[nodiscard]] std::unique_ptr<Port> make_loopback_port(std::function<void(Event)> sink,
                                                       std::string ca_pem);

} // namespace subathon::server::websocket_client::detail
