// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/connection_model.hpp"

#include <QPointer>

#include <stdexcept>

namespace subathon::desktop {

// The pending callback is moved out before it runs, so it may schedule the next one.
QTimerClock::QTimerClock() {
    timer_.setSingleShot(true);
    QObject::connect(&timer_, &QTimer::timeout, &timer_, [this] {
        std::function<void()> callback = std::move(callback_);
        callback_ = nullptr;
        if (callback)
            callback();
    });
}

void QTimerClock::singleShot(std::chrono::milliseconds delay, std::function<void()> callback) {
    callback_ = std::move(callback);
    timer_.start(delay); // restarts a running timer, replacing the pending callback
}

void QTimerClock::cancel() {
    timer_.stop();
    callback_ = nullptr;
}

RetryPolicy default_retry_policy() { return {std::chrono::milliseconds(2000), 15}; }

ConnectionModel::ConnectionModel(NegotiateTransport &transport, QStringList requiredCapabilities,
                                 RetryPolicy policy, Clock &clock, QObject *parent)
    : QObject(parent), client_(transport, std::move(requiredCapabilities)), policy_(policy),
      clock_(clock) {
    if (policy.maxAttempts < 1 || policy.interval <= std::chrono::milliseconds::zero())
        throw std::invalid_argument("RetryPolicy must have maxAttempts >= 1 and interval > 0");
}

ConnectionState ConnectionModel::state() const { return state_; }
std::optional<IncompatibleReason> ConnectionModel::reason() const { return reason_; }
bool ConnectionModel::hasReason() const { return reason_.has_value(); }
IncompatibleReason ConnectionModel::reasonValue() const {
    return reason_.value_or(IncompatibleReason::UnrecognizedResponse);
}
QStringList ConnectionModel::capabilities() const { return capabilities_; }

bool ConnectionModel::hasCapability(const QString &id) const {
    return state_ == ConnectionState::Connected && capabilities_.contains(id);
}

void ConnectionModel::start() {
    if (started_)
        return;
    started_ = true;
    apply(client_.negotiate());
    if (state_ == ConnectionState::Offline)
        scheduleAttempt();
}

void ConnectionModel::retry() {
    if (state_ != ConnectionState::Offline)
        return;
    clock_.cancel();
    attemptsUsed_ = 0;
    renegotiate();
}

void ConnectionModel::transportLost() {
    if (state_ != ConnectionState::Connected)
        return;
    attemptsUsed_ = 0;
    renegotiate();
}

void ConnectionModel::renegotiate() {
    setState(ConnectionState::Reconnecting);
    apply(client_.negotiate());
    if (state_ == ConnectionState::Offline)
        scheduleAttempt();
}

// Shows one outcome; Connected also restores the full automatic attempt budget.
void ConnectionModel::apply(const NegotiateOutcome &outcome) {
    if (outcome.state == ConnectionState::Connected)
        attemptsUsed_ = 0;
    setState(outcome.state, outcome.reason, outcome.capabilities);
}

// Waits one interval, then makes the next automatic attempt. A failed attempt with attempts
// left stays Reconnecting; the last failed attempt ends Offline with nothing scheduled.
void ConnectionModel::scheduleAttempt() {
    clock_.singleShot(policy_.interval, [self = QPointer(this)] {
        if (!self)
            return;
        ++self->attemptsUsed_;
        self->setState(ConnectionState::Reconnecting);
        const NegotiateOutcome outcome = self->client_.negotiate();
        if (outcome.state != ConnectionState::Offline) {
            self->apply(outcome);
        } else if (self->attemptsUsed_ < self->policy_.maxAttempts) {
            self->scheduleAttempt();
        } else {
            self->setState(ConnectionState::Offline);
        }
    });
}

void ConnectionModel::setState(ConnectionState state, std::optional<IncompatibleReason> reason,
                               QStringList capabilities) {
    if (state_ == state && reason_ == reason && capabilities_ == capabilities)
        return;
    state_ = state;
    reason_ = state == ConnectionState::Incompatible ? reason : std::nullopt;
    capabilities_ = state == ConnectionState::Connected ? std::move(capabilities) : QStringList{};
    emit stateChanged(state_);
}

} // namespace subathon::desktop
