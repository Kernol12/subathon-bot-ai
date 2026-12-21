// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"

namespace subathon::server::program {
struct AstroDriver::State {};
AstroDriver::AstroDriver(ProviderIO, streamelements_intake::DeliveryContext, bool,
                         decltype(IntakePolicy::with_jwt), Delivery) {}
AstroDriver::~AstroDriver() = default;
void AstroDriver::start() {}
void AstroDriver::on_event(websocket_client::Event) {}
void AstroDriver::tick() {}
void AstroDriver::stop() {}
std::variant<Inert, AstroReport> AstroDriver::report() const { return Inert{}; }
} // namespace subathon::server::program
