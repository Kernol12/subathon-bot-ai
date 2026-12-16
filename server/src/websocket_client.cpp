// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-WS (#1347) tests-commit stub: a port that executes nothing and reports nothing, so every
// row of tests/qt/twitch_ws fails at its own assertion. The implementation commit replaces it.
#include <subathon/server/detail/websocket_client_loopback.hpp>
#include <subathon/server/websocket_client.hpp>

namespace subathon::server::websocket_client {
namespace {
class Stub final : public Port {
  public:
    void execute(const Command &) override {}
};
} // namespace

std::unique_ptr<Port> make_qt_port(std::function<void(Event)>) { return std::make_unique<Stub>(); }

std::unique_ptr<Port> detail::make_loopback_port(std::function<void(Event)>, std::string) {
    return std::make_unique<Stub>();
}
} // namespace subathon::server::websocket_client
