// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/timer_view_model.hpp"
#include "guided_setup_json.hpp"
#include "rules_setup_json.hpp"
#include "timer_lifecycle_json.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>

namespace subathon::desktop {
namespace {
using namespace std::chrono_literals;
constexpr auto kPoll = 1000ms;
constexpr auto kFresh = 3000ms;
constexpr auto kFrame = 50ms;

bool isRead(TimerTransport::Kind kind) {
    return kind == TimerTransport::Kind::Read || kind == TimerTransport::Kind::AdjustmentRead ||
           kind == TimerTransport::Kind::DebtRead;
}
QString newOperation() { return QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex()); }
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

void TimerViewModel::setLanguageModel(LanguageModel &language) {
    disconnect(languageConnection_);
    const auto refresh = [this, &language] {
        format_ = language.formatLocale();
        emit changed();
    };
    languageConnection_ = connect(&language, &LanguageModel::formatChanged, this, refresh);
    refresh();
}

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
    // A correction and what became of it belong to the sign-in they were made in.
    const auto session = signedIn ? login_.session() : quint64{0};
    const bool forgotten = std::exchange(correctionSession_, session) != session &&
                           correctionState_ != CorrectionState::None;
    if (forgotten) {
        if (pending_ == Kind::Correction) {
            cancel();
            nextPoll_ = now_();
        }
        forgetCorrection();
    }
    if (enabled) {
        // The answer to a read of an earlier sign-in must not count under this one.
        const bool outdated = pending_ && isRead(*pending_) && session_ != session;
        if (outdated) {
            cancel();
            nextPoll_ = now_();
        }
        if (connected_ && !forgotten && !outdated)
            return;
        connected_ = visible_ = true;
        update();
        return;
    }
    if (!visible_) {
        if (forgotten)
            emit changed();
        return;
    }

    const bool interruptedWrite = pending_ && !isRead(*pending_);
    const bool interruptedCorrection = pending_ == Kind::Correction;
    if (interruptedCorrection)
        settleCorrection(nullptr);
    else if (correctionState_ == CorrectionState::Question)
        forgetCorrection();
    cancel();
    connected_ = false;
    revision_.clear();
    const auto state = connection_.state();
    if (signedIn && (state == ConnectionState::Reconnecting || state == ConnectionState::Offline)) {
        // A transient loss can keep the animation, but never permits a write before a read.
        needsRead_ = true;
        if (interruptedWrite) {
            if (!interruptedCorrection)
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
    const QPointer self(this);
    observe();
    if (self)
        emit changed();
}

bool TimerViewModel::fresh() const { return lastGood_ && now_() - *lastGood_ <= kFresh; }

// Whether the last read may be the basis of a command.
bool TimerViewModel::current() const {
    return connected_ && !needsRead_ && login_.state() == LoginModel::State::SignedIn &&
           connection_.hasCapability("api.timer-lifecycle.v1") && fresh();
}

std::optional<TimerLifecycle> TimerViewModel::lifecycleOf(quint64 session) const {
    if (!current() || goodSession_ != session)
        return std::nullopt;
    return projector_.view().sample->lifecycle;
}

void TimerViewModel::observe() {
    std::optional<std::pair<TimerLifecycle, quint64>> now;
    if (const auto lifecycle = lifecycleOf(goodSession_))
        now.emplace(*lifecycle, goodSession_);
    if (std::exchange(observation_, now) != now)
        emit observed();
}

// One wake covers animation, expiry and polling. A delayed wake skips missed intervals.
void TimerViewModel::update() {
    const auto now = now_();
    if (connected_ && !pending_ && now >= nextPoll_)
        return dispatch(connection_.hasCapability("api.timer-debt.v1") ? Kind::DebtRead
                        : correctionOffered()                          ? Kind::AdjustmentRead
                                                                       : Kind::Read);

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
    const QPointer self(this);
    observe();
    if (self)
        emit changed();
}

void TimerViewModel::dispatch(Kind kind) {
    cancel(); // A new user intent may supersede an ordinary poll.
    const auto authorization = login_.authorizationValue();
    if (authorization.isEmpty())
        return login_.invalidateSession();
    session_ = login_.session();
    pending_ = kind;
    QByteArray body;
    needsRead_ = needsRead_ || !isRead(kind);
    if (isRead(kind)) {
        nextPoll_ = now_() + kPoll;
    } else if (kind == Kind::Correction) {
        correctionState_ = CorrectionState::Sending;
        correctionMessage_.clear();
        body = correction_->body;
    } else {
        commandMessage_.clear();
        body = attempt_->body;
    }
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

    if (kind == Kind::Correction) {
        settleCorrection(reply);
        nextPoll_ = now_();
    } else if (!isRead(kind)) {
        commandMessage_ = reply ? timer_json::commandMessage(kind, *reply) : QString{};
        if (commandMessage_.isEmpty())
            commandMessage_ = QStringLiteral("timer.command.unconfirmed");
        else
            attempt_.reset();
        // A disposition never supplies state. Reconcile even after a refusal or lost reply.
        nextPoll_ = now_();
    } else if (reply) {
        // The last read can have run out without a wake. That is told before the new one hides it.
        const QPointer self(this);
        const auto generation = generation_;
        observe();
        if (!self || generation != generation_)
            return;
        if (reply->status != 401) // that one is for an earlier session
            acceptRead(*reply, kind);
        if (now_() >= nextPoll_)
            nextPoll_ = now_() + kPoll;
    }
    if (!reply)
        return connection_.transportLost();
    update();
}

void TimerViewModel::acceptRead(const HttpReply &reply, Kind kind) {
    const auto observation = timer_json::observation(reply, kind);
    // Both can change while the timer and its time stay the same.
    revision_ = observation ? observation->revision : QString();
    debtMs_ = observation ? observation->debtMs : std::nullopt;
    if (!observation) {
        lastGood_.reset();
        readError_ = timer_json::readError(reply);
        return;
    }

    // Freshness follows receipt. The local projection follows the first identical observation.
    lastGood_ = now_();
    goodSession_ = session_;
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

// As fresh as the time above it. An older server never means that there is no debt.
QVariantMap TimerViewModel::debt() const {
    const auto sample = view().sample;
    if (!sample || sample->lifecycle == TimerLifecycle::Ready || debtMs_ == 0)
        return {};
    const auto format = format_.value_or(QLocale());
    return {{"duration", debtMs_ ? guided::duration(*debtMs_, format) : QString()},
            {"unknown", !debtMs_},
            {"finished", sample->lifecycle == TimerLifecycle::Finished}};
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
    if (!current())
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
    QJsonObject object{{"operation_id", newOperation()}};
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

bool TimerViewModel::correctionOffered() const {
    return connected_ && connection_.hasCapability("api.timer-lifecycle.v1") &&
           connection_.hasCapability("api.timer-adjustment.v1");
}

// Active includes every pause, Grace and the wait for a confirmation.
bool TimerViewModel::canCorrect() const {
    return (!correction_ || correctionState_ == CorrectionState::Question) && current() &&
           correctionOffered() && !revision_.isEmpty() &&
           projector_.view().sample->lifecycle == TimerLifecycle::Active;
}

// Any good read will do, also of another revision or after the finish.
bool TimerViewModel::canRetryCorrection() const {
    return correctionState_ == CorrectionState::Unconfirmed && current() && correctionOffered() &&
           !revision_.isEmpty();
}

void TimerViewModel::forgetCorrection() {
    correction_.reset();
    correctionState_ = CorrectionState::None;
    correctionMessage_.clear();
    correctionAmounts_.clear();
}

QVariantMap TimerViewModel::correctionAmounts() const {
    QVariantMap shown;
    for (const auto &[name, ms, sign, usual] : correctionAmounts_)
        shown[name] = guided::duration(ms, format_.value_or(usual), sign);
    return shown;
}

void TimerViewModel::correct(const QString &duration, const QString &reason, bool removal) {
    if (!canCorrect())
        return;
    forgetCorrection();
    static const QRegularExpression form(QRegularExpression::anchoredPattern(
        "[0-9]{1,13}:[0-5][0-9](:[0-5][0-9](?:[.,][0-9]{3})?)?"));
    const auto match = form.match(duration);
    const auto amount = rules_json::typedAmount(
        true, (removal ? "-" : "") + duration + (match.capturedLength(1) > 0 ? "" : ":00"));
    const auto requestedMs = amount.fixed.toLongLong();
    if (!match.hasMatch())
        correctionMessage_ = QStringLiteral("time.grace_format");
    else if (!amount.problem.isEmpty())
        correctionMessage_ = amount.problem;
    else if (requestedMs && (!reason.isValidUtf16() || reason.toUtf8().size() > 256))
        correctionMessage_ = QStringLiteral("review.reason_invalid");
    if (!correctionMessage_.isEmpty() || !requestedMs) {
        correctionState_ =
            correctionMessage_.isEmpty() ? CorrectionState::NotPositive : CorrectionState::Invalid;
        emit changed();
        return;
    }

    QJsonObject payload{{"kind", "signed_delta"}, {"requested_ms", amount.fixed}};
    QJsonObject object{
        {"operation_id", newOperation()}, {"expected_revision", revision_}, {"payload", payload}};
    if (!reason.isEmpty())
        object.insert("reason", QString::fromLatin1(reason.toUtf8().toHex()));
    correction_ = {object, requestedMs};
    correctionAmounts_ = {Amount{"requested", requestedMs, true, QLocale()}};
    correctionState_ = CorrectionState::Question;
    if (!removal)
        return sendCorrection();
    emit changed();
}

// The first sending. A repeat takes the bytes that are made here.
void TimerViewModel::sendCorrection() {
    correction_->body = QJsonDocument(correction_->request).toJson(QJsonDocument::Compact);
    dispatch(Kind::Correction);
}

// Null for a lost answer. Only Conflict, Refused and Recorded let go of the bytes.
void TimerViewModel::settleCorrection(const HttpReply *reply) {
    const auto answer =
        reply ? timer_json::correction(*reply, correction_->requestedMs, correction_->policy)
              : timer_json::Correction{};
    correctionMessage_ = answer.message;
    correctionState_ = answer.state;
    // The server looks for a stored result before it compares the revision, so a conflict or a full
    // answer settles a repeat too. Any other refusal says nothing about the earlier sending.
    if (correction_->uncertain && answer.state == CorrectionState::Refused && reply->status != 200)
        correctionState_ = CorrectionState::Unconfirmed;
    if (correctionState_ == CorrectionState::Unconfirmed) {
        correction_->uncertain = true;
        return;
    }
    correction_.reset();
    if (correctionState_ != CorrectionState::Recorded)
        return correctionAmounts_.clear();
    const QLocale locale;
    correctionAmounts_ << Amount{"main", answer.main, true, locale};
    for (const auto &[name, ms] : {std::pair("repaid", answer.repaid),
                                   {"added", answer.added},
                                   {"limited", answer.limited},
                                   {"unapplied", answer.unapplied}})
        if (ms)
            correctionAmounts_ << Amount{name, ms, false, locale};
}

void TimerViewModel::addTime(const QString &duration, const QString &reason) {
    correct(duration, reason, false);
}
void TimerViewModel::removeTime(const QString &duration, const QString &reason) {
    correct(duration, reason, true);
}
void TimerViewModel::confirmRemoval(RemovalPolicy policy) {
    const bool carries = policy == RemovalPolicy::CarryTimeDebt;
    if (correctionState_ != CorrectionState::Question || !canCorrect() ||
        (!carries && policy != RemovalPolicy::StopAtZero))
        return;
    auto payload = correction_->request["payload"].toObject();
    payload.insert("negative_policy", carries ? "carry_time_debt" : "stop_at_zero");
    correction_->request.insert("payload", payload);
    correction_->policy = policy;
    sendCorrection();
}
void TimerViewModel::cancelRemoval() {
    if (correctionState_ != CorrectionState::Question)
        return;
    forgetCorrection();
    emit changed();
}
void TimerViewModel::retryCorrection() {
    if (canRetryCorrection())
        dispatch(Kind::Correction);
}

} // namespace subathon::desktop
