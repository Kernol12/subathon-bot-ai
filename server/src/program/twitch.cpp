// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"

namespace subathon::server::program {
struct TwitchDriver::State {};
TwitchDriver::TwitchDriver(ProviderIO, BroadcasterGrant, TwitchBinding, Delivery) {}
TwitchDriver::~TwitchDriver() = default;
void TwitchDriver::start() {}
void TwitchDriver::on_event(websocket_client::Event) {}
void TwitchDriver::tick() {}
void TwitchDriver::stop() {}
std::variant<Inert, TwitchReport> TwitchDriver::report() const { return Inert{}; }
} // namespace subathon::server::program
