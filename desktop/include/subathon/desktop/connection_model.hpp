// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/connection_state.hpp"
#include "subathon/desktop/negotiate_client.hpp"

#include <QObject>
#include <QStringList>

#include <optional>

namespace subathon::desktop {

// Connection state for the shell. Every transition that can reach Connected renegotiates first.
//
//   start()          Connecting -> negotiate -> Connected | Offline | Incompatible; resets retries.
//   transportLost()  only from Connected: Reconnecting -> negotiate -> outcome.
//   retry()          only from Offline while retries remain: Reconnecting -> negotiate -> outcome.
//                    Otherwise it sends nothing. The shell's timer decides when to call it.
//
// Capabilities are cleared whenever the state leaves Connected.
class ConnectionModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(subathon::desktop::ConnectionState state READ state NOTIFY stateChanged)
    Q_PROPERTY(QStringList capabilities READ capabilities NOTIFY stateChanged)

  public:
    ConnectionModel(NegotiateTransport &transport, QStringList requiredCapabilities, int maxRetries,
                    QObject *parent = nullptr);

    ConnectionState state() const;
    std::optional<IncompatibleReason> reason() const;
    QStringList capabilities() const;

    // True only while Connected and the server advertised `id` (features are hidden otherwise).
    Q_INVOKABLE bool hasCapability(const QString &id) const;

    Q_INVOKABLE void start();
    Q_INVOKABLE void retry();
    void transportLost();

  signals:
    void stateChanged(subathon::desktop::ConnectionState state);

  private:
    NegotiateClient client_;
    int maxRetries_;
    ConnectionState state_ = ConnectionState::Connecting;
};

} // namespace subathon::desktop
