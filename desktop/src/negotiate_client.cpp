// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/negotiate_client.hpp"

namespace subathon::desktop {

NegotiateClient::NegotiateClient(NegotiateTransport &transport, QStringList requiredCapabilities)
    : transport_(transport), requiredCapabilities_(std::move(requiredCapabilities)) {}

// Tests-stage stub (DESKTOP-001A): sends nothing and classifies nothing.
NegotiateOutcome NegotiateClient::negotiate() {
    return NegotiateOutcome{ConnectionState::Connecting, std::nullopt, {}, {}};
}

} // namespace subathon::desktop
