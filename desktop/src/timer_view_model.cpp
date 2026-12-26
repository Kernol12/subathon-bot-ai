// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/timer_view_model.hpp"
#include "timer_lifecycle_json.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QUuid>

#include <algorithm>

namespace subathon::desktop {
namespace {
using namespace std::chrono_literals;
constexpr auto kPoll = 1000ms;
constexpr auto kFresh = 3000ms;
constexpr auto kFrame = 50ms;
} // namespace

TimerViewModel::TimerViewModel(ConnectionModel &connection, LoginModel &login,
                               TimerTransport &transport, Clock &wake, TimerStatusModel::Clock now,
                               QObject *parent)
    : QObject(parent), connection_(connection), login_(login), transport_(transport), wake_(wake),
      now_(std::move(now)), projector_(now_) {
    // Login also forwards every connection state change.
    connect(&login_, &LoginModel::changed, this, &TimerViewModel::sessionChanged);
    sessionChanged();
}

TimerViewModel::~TimerViewModel() { cancel(); }

void TimerViewModel::cancel() {
    ++generation_;
    wake_.cancel();
    if (pending_) {
        pending_.reset();
        transport_.cancel();
    }
}

void TimerViewModel::sessionChanged() {
    const bool signedIn = login_.state() == LoginModel::State::SignedIn;
    const bool enabled = signedIn && connection_.hasCapability("api.timer-lifecycle.v1");
    if (enabled) {
        if (connected_)
            return;
        connected_ = visible_ = true;
        update();
        return;
    }
    if (!visible_)
        return;

    const bool interruptedWrite = pending_ && *pending_ != Kind::Read;
    cancel();
    connected_ = false;
    const auto state = connection_.state();
    if (signedIn && (state == ConnectionState::Reconnecting || state == ConnectionState::Offline)) {
        // A transient loss can keep the animation, but never permits a write before a read.
        needsRead_ = true;
        if (interruptedWrite) {
            commandMessage_ = QStringLiteral("timer.command.unconfirmed");
            nextPoll_ = now_();
        }
        update();
        return;
    }

    visible_ = needsRead_ = false;
    lastGood_.reset();
    observationUtcMs_.reset();
    projector_.acceptSnapshot({});
    reasons_.clear();
    readError_.clear();
    commandMessage_.clear();
    attempt_.reset();
    nextPoll_ = now_();
    emit changed();
}

bool TimerViewModel::fresh() const { return lastGood_ && now_() - *lastGood_ <= kFresh; }

// One wake covers animation, expiry and polling. A delayed wake skips missed intervals.
void TimerViewModel::update() {
    const auto now = now_();
    if (connected_ && !pending_ && now >= nextPoll_)
        return dispatch(Kind::Read);

    std::optional<TimerDuration> delay;
    if (connected_ && !pending_)
        delay = nextPoll_ - now;
    if (lastGood_ && now - *lastGood_ <= kFresh) {
        const auto expiry = kFresh + 1ms - (now - *lastGood_);
        delay = std::min(delay.value_or(expiry), expiry);
        const auto status = projector_.view().status;
        if (status == TimerStatus::Running || status == TimerStatus::Grace)
            delay = std::min(*delay, kFrame);
    }
    wake_.cancel();
    if (delay) {
        wake_.singleShot(*delay, [self = QPointer(this), generation = generation_] {
            if (self && self->generation_ == generation)
                self->update();
        });
    }
    emit changed();
}

void TimerViewModel::dispatch(Kind kind) {
    cancel(); // A new user intent may supersede an ordinary poll.
    const auto authorization = login_.authorizationValue();
    if (authorization.isEmpty())
        return login_.invalidateSession();
    session_ = login_.session();
    pending_ = kind;
    if (kind == Kind::Read)
        nextPoll_ = now_() + kPoll;
    else {
        needsRead_ = true;
        commandMessage_.clear();
    }
    const auto body = kind == Kind::Read ? QByteArray{} : attempt_->body;
    const auto generation = generation_;
    QPointer<TimerViewModel> self(this);
    transport_.request(kind, authorization, body, [self, generation, kind](TransportResult result) {
        if (self && self->generation_ == generation && self->pending_ == kind) {
            self->pending_.reset();
            self->complete(kind, result);
        }
    });
    if (self && generation_ == generation && pending_)
        update();
}

void TimerViewModel::complete(Kind kind, const TransportResult &result) {
    const auto *reply = std::get_if<HttpReply>(&result);
    if (reply && reply->status == 401 && login_.denied(session_))
        return;

    if (kind != Kind::Read) {
        commandMessage_ = reply ? timer_json::commandMessage(kind, *reply) : QString{};
        if (commandMessage_.isEmpty())
            commandMessage_ = QStringLiteral("timer.command.unconfirmed");
        else
            attempt_.reset();
        // A disposition never supplies state. Reconcile even after a refusal or lost reply.
        nextPoll_ = now_();
    } else if (reply) {
        if (reply->status != 401) // that one is for an earlier session
            acceptRead(*reply);
        if (now_() >= nextPoll_)
            nextPoll_ = now_() + kPoll;
    }
    if (!reply)
        return connection_.transportLost();
    update();
}

void TimerViewModel::acceptRead(const HttpReply &reply) {
    const auto observation = timer_json::observation(reply);
    if (!observation) {
        lastGood_.reset();
        readError_ = timer_json::readError(reply);
        return;
    }

    // Freshness follows receipt. The local projection follows the first identical observation.
    lastGood_ = now_();
    if (observationUtcMs_ != observation->utcMs ||
        projector_.view().sample != observation->sample) {
        observationUtcMs_ = observation->utcMs;
        projector_.acceptSnapshot(observation->sample);
        reasons_ = observation->reasons;
    }
    readError_.clear();
    needsRead_ = false;
    if (attempt_ && availableIntent() != attempt_->intent)
        attempt_.reset(); // already satisfied or obsolete, regardless of who changed it
}

TimerStatusView TimerViewModel::view() const {
    if (!fresh())
        return {};
    projector_.refresh();
    return projector_.view();
}

bool TimerViewModel::visible() const { return visible_; }

QString TimerViewModel::statusId() const {
    const auto state = view();
    if (!state.status)
        return {};
    if (state.sample->waitingForFinishConfirmation == true && state.status == TimerStatus::Paused)
        return QStringLiteral("timer.status.awaiting_confirmation");
    switch (*state.status) {
    case TimerStatus::Ready:
        return QStringLiteral("timer.status.ready");
    case TimerStatus::Running:
        return QStringLiteral("timer.status.running");
    case TimerStatus::Paused:
        return QStringLiteral("timer.status.paused");
    case TimerStatus::Grace:
        return QStringLiteral("timer.status.grace");
    case TimerStatus::AwaitingConfirmation:
        return QStringLiteral("timer.status.awaiting_confirmation");
    case TimerStatus::Finished:
        return QStringLiteral("timer.status.finished");
    }
    return {};
}

QString TimerViewModel::phaseId() const {
    const auto sample = view().sample;
    if (!sample || !sample->phase)
        return {};
    return sample->phase == TimerPhase::Main ? QStringLiteral("timer.phase.main")
                                             : QStringLiteral("timer.phase.grace");
}

QStringList TimerViewModel::reasonIds() const { return fresh() ? reasons_ : QStringList{}; }

QString TimerViewModel::countdownText() const {
    const auto state = view();
    if (!state.sample || !state.sample->phase)
        return {};
    const auto remaining =
        state.sample->phase == TimerPhase::Main ? state.displayedMain : state.displayedGrace;
    const auto seconds = remaining->count() / 1000;
    return QStringLiteral("%1:%2:%3")
        .arg(seconds / 3600)
        .arg(seconds / 60 % 60, 2, 10, QChar('0'))
        .arg(seconds % 60, 2, 10, QChar('0'));
}

int TimerViewModel::sweepOf(const QString &maximumMs) const {
    const auto main = view().displayedMain;
    const qint64 maximum = maximumMs.toLongLong(); // 0 if it is not a number
    if (!main || maximum <= 0)
        return -1;
    // 270 * part / whole by addition, since the product can overflow and `rest + part` cannot.
    const quint64 whole = maximum, part = std::min<qint64>(main->count(), maximum);
    quint64 rest = 0;
    int degrees = 0;
    for (int i = 0; i < 270; ++i) {
        rest += part;
        degrees += rest >= whole;
        rest %= whole;
    }
    return part ? std::max(1, degrees) : 0;
}

QString TimerViewModel::readErrorId() const {
    if ((lastGood_ && !fresh()) || (visible_ && !connected_ && !lastGood_))
        return QStringLiteral("timer.error.unavailable");
    return readError_;
}

QString TimerViewModel::commandMessageId() const { return commandMessage_; }
bool TimerViewModel::busy() const { return pending_.has_value(); }

std::optional<TimerViewModel::Intent> TimerViewModel::availableIntent() const {
    if (!connected_ || needsRead_ || login_.state() != LoginModel::State::SignedIn ||
        !connection_.hasCapability("api.timer-lifecycle.v1"))
        return std::nullopt;
    const auto sample = view().sample;
    if (!sample || sample->lifecycle == TimerLifecycle::Finished)
        return std::nullopt;
    if (sample->lifecycle == TimerLifecycle::Ready)
        return Intent::Start;
    return sample->holds->contains(TimerHold::Manual) ? Intent::Resume : Intent::Pause;
}

bool TimerViewModel::canStart() const { return !attempt_ && availableIntent() == Intent::Start; }
bool TimerViewModel::canPause() const { return !attempt_ && availableIntent() == Intent::Pause; }
bool TimerViewModel::canResume() const { return !attempt_ && availableIntent() == Intent::Resume; }
bool TimerViewModel::canRetry() const { return attempt_ && availableIntent() == attempt_->intent; }

void TimerViewModel::submit(Intent intent) {
    if (attempt_ || availableIntent() != intent)
        return;
    QJsonObject object{
        {"operation_id", QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex())}};
    if (intent != Intent::Start)
        object.insert("paused", intent == Intent::Pause);
    attempt_ = Attempt{intent, QJsonDocument(object).toJson(QJsonDocument::Compact)};
    dispatch(intent == Intent::Start ? Kind::Start : Kind::ManualPause);
}

void TimerViewModel::start() { submit(Intent::Start); }
void TimerViewModel::pause() { submit(Intent::Pause); }
void TimerViewModel::resume() { submit(Intent::Resume); }
void TimerViewModel::retry() {
    if (canRetry())
        dispatch(attempt_->intent == Intent::Start ? Kind::Start : Kind::ManualPause);
}

} // namespace subathon::desktop
