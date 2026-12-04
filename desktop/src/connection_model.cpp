// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/connection_model.hpp"

namespace subathon::desktop {

// Tests-stage stubs (DESKTOP-001A): the model stays Connecting and never negotiates.
ConnectionModel::ConnectionModel(NegotiateTransport &transport, QStringList requiredCapabilities,
                                 int maxRetries, QObject *parent)
    : QObject(parent), client_(transport, std::move(requiredCapabilities)),
      maxRetries_(maxRetries) {}

ConnectionState ConnectionModel::state() const { return state_; }
std::optional<IncompatibleReason> ConnectionModel::reason() const { return std::nullopt; }
QStringList ConnectionModel::capabilities() const { return {}; }
bool ConnectionModel::hasCapability(const QString &) const { return false; }
void ConnectionModel::start() {}
void ConnectionModel::retry() {}
void ConnectionModel::transportLost() {}

} // namespace subathon::desktop
