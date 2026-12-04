// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/connection_state.hpp"
#include "subathon/desktop/negotiate_client.hpp"

#include <QObject>
#include <QStringList>

#include <chrono>
#include <functional>
#include <optional>

namespace subathon::desktop {

// Time source for automatic retries. The model never starts real timers itself; the
// application passes a QTimer-backed clock and tests pass a manually advanced one.
class Clock {
  public:
    virtual ~Clock() = default;
    // Calls `callback` once after `delay`; a later call replaces a pending one.
    virtual void singleShot(std::chrono::milliseconds delay, std::function<void()> callback) = 0;
    virtual void cancel() = 0;
};

// Automatic retry schedule: up to `maxAttempts` attempts, each `interval` after the previous
// failure (a fixed interval, no backoff). Product defaults are chosen by the application.
struct RetryPolicy {
    std::chrono::milliseconds interval;
    int maxAttempts;
};

// Connection state for the shell. Every transition that can reach Connected renegotiates first.
//
//   start()          Connecting -> negotiate -> Connected | Offline | Incompatible.
//   transportLost()  only from Connected: Reconnecting -> negotiate -> outcome.
//   retry()          only from Offline (also after automatic retries ran out): cancels any
//                    pending attempt, Reconnecting -> negotiate -> outcome, and a failure starts
//                    a fresh automatic cycle. Elsewhere it sends nothing.
//   automatic cycle  after a failure (Offline): `interval` later -> Reconnecting -> attempt.
//                    A failed attempt with attempts left stays Reconnecting and waits another
//                    `interval`; the last failed attempt ends Offline and nothing more is sent.
//                    Connected resets the attempt count. Incompatible never retries.
//
// Capabilities are cleared whenever the state leaves Connected.
class ConnectionModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(subathon::desktop::ConnectionState state READ state NOTIFY stateChanged)
    // `reason` is meaningful only while `hasReason` is true (state Incompatible).
    Q_PROPERTY(bool hasReason READ hasReason NOTIFY stateChanged)
    Q_PROPERTY(subathon::desktop::IncompatibleReason reason READ reasonValue NOTIFY stateChanged)
    Q_PROPERTY(QStringList capabilities READ capabilities NOTIFY stateChanged)

  public:
    // Throws std::invalid_argument unless policy.maxAttempts >= 1 and policy.interval > 0ms:
    // a policy that would retry without bound is refused before any request.
    ConnectionModel(NegotiateTransport &transport, QStringList requiredCapabilities,
                    RetryPolicy policy, Clock &clock, QObject *parent = nullptr);

    ConnectionState state() const;
    std::optional<IncompatibleReason> reason() const;
    bool hasReason() const;
    IncompatibleReason reasonValue() const;
    QStringList capabilities() const;

    // True only while Connected and the server advertised `id` (features are hidden otherwise).
    Q_INVOKABLE bool hasCapability(const QString &id) const;

    Q_INVOKABLE void start();
    Q_INVOKABLE void retry();
    void transportLost();

  signals:
    void stateChanged(subathon::desktop::ConnectionState state);

  private:
    // Reconnecting -> one negotiation -> the outcome's state; a failure continues the cycle.
    void renegotiate();
    void apply(const NegotiateOutcome &outcome);
    void scheduleAttempt();
    void setState(ConnectionState state, std::optional<IncompatibleReason> reason = std::nullopt,
                  QStringList capabilities = {});

    NegotiateClient client_;
    RetryPolicy policy_;
    Clock &clock_;
    ConnectionState state_ = ConnectionState::Connecting;
    std::optional<IncompatibleReason> reason_;
    QStringList capabilities_;
    bool started_ = false;
    int attemptsUsed_ = 0; // automatic attempts in the current cycle
};

} // namespace subathon::desktop
