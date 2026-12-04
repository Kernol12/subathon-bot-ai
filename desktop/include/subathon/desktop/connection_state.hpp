// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>

namespace subathon::desktop {
Q_NAMESPACE

// Client-side connection state shown by the desktop shell. Connected means a valid api.v1
// negotiation (http-api-v1 §3); in DESKTOP-001A it is reached only against a fake server and
// is recorded as simulated. Every unrecognized reply fails closed to Offline or Incompatible.
enum class ConnectionState { Connecting, Connected, Offline, Reconnecting, Incompatible };
Q_ENUM_NS(ConnectionState)

// Why a negotiation ended Incompatible. Present only when the state is Incompatible.
enum class IncompatibleReason {
    NoMutualVersion,           // 409/incompatible_version with the upgrade header
    RequiredCapabilityMissing, // 422/unsupported_capability with the upgrade header
    RouteNotServed,            // 404/invalid_primitive: the server serves no api.v1 negotiate
    UnrecognizedResponse       // anything else that is not a valid negotiated 200
};
Q_ENUM_NS(IncompatibleReason)

} // namespace subathon::desktop
