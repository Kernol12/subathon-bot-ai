// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/connection_model.hpp"

namespace subathon::desktop {

// Tests-stage stubs (DESKTOP-001A): the model stays Connecting, never negotiates, never
// schedules and accepts every policy.
ConnectionModel::ConnectionModel(NegotiateTransport &transport, QStringList requiredCapabilities,
                                 RetryPolicy policy, Clock &clock, QObject *parent)
    : QObject(parent), client_(transport, std::move(requiredCapabilities)), policy_(policy),
      clock_(clock) {}

ConnectionState ConnectionModel::state() const { return state_; }
std::optional<IncompatibleReason> ConnectionModel::reason() const { return std::nullopt; }
bool ConnectionModel::hasReason() const { return false; }
IncompatibleReason ConnectionModel::reasonValue() const {
    return IncompatibleReason::UnrecognizedResponse;
}
QStringList ConnectionModel::capabilities() const { return {}; }
bool ConnectionModel::hasCapability(const QString &) const { return false; }
void ConnectionModel::start() {}
void ConnectionModel::retry() {}
void ConnectionModel::transportLost() {}

} // namespace subathon::desktop
