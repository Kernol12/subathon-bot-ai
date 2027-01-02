// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/guided_setup_model.hpp"
#include "guided_setup_json.hpp"

#include <QPointer>

namespace subathon::desktop {
using namespace std::chrono_literals;

GuidedSetupModel::GuidedSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

GuidedSetupModel::~GuidedSetupModel() { clear(); }

void GuidedSetupModel::setLanguageModel(LanguageModel &language) {
    disconnect(languageConnection_);
    auto refresh = [this, &language] {
        locale_ = language.formatLocale().value_or(QLocale(language.language()));
        emit changed();
    };
    languageConnection_ = connect(&language, &LanguageModel::languageChanged, this, refresh);
    refresh();
}

void GuidedSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                            GuidedSetupTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    connect(login_, &LoginModel::changed, this, &GuidedSetupModel::sessionChanged);
    sessionChanged();
}

void GuidedSetupModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    login_ = nullptr;
    connection_ = nullptr;
    sessionChanged();
}

// Invalidate both callbacks before cancellation, including synchronous delivery on abort.
void GuidedSetupModel::clear() {
    ++readGeneration_;
    ++trialGeneration_;
    wake_.cancel();
    status_.reset();
    trial_.reset();
    bits_.clear();
    statusId_.clear();
    trialId_.clear();
    if (std::exchange(reading_, false))
        transport_->cancelSetup();
    if (std::exchange(running_, false))
        transport_->cancelTrial();
}

void GuidedSetupModel::sessionChanged() {
    const bool signedIn = login_ && login_->state() == LoginModel::State::SignedIn;
    if (!signedIn || connection_->state() != ConnectionState::Connected) {
        active_ = offered_ = false;
        if (!signedIn)
            answered_ = chosen_ = expanded_ = false;
        clear();
        if (!login_)
            transport_ = nullptr;
        emit changed();
        return;
    }
    const bool status = connection_->hasCapability("api.setup-status.v1");
    const bool trial = connection_->hasCapability("api.setup-trial.v1");
    if (active_ == status && offered_ == trial && (active_ || !statusId_.isEmpty()))
        return;
    // ConnectionModel passes through Reconnecting before any new capability set.
    active_ = status;
    offered_ = trial;
    if (offered_ && !answered_)
        bits_ = "100";
    if (!active_) {
        statusId_ = "guided.absent";
        answer();
    } else {
        if (!answered_)
            statusId_ = "guided.checking";
        next_ = now_();
    }
    poll();
}

void GuidedSetupModel::answer() {
    if (!chosen_ && (status_ || !answered_))
        expanded_ = status_ ? !status_->started : offered_;
    answered_ = true;
}

void GuidedSetupModel::toggle() {
    if (!answered_ || (!active_ && !offered_))
        return;
    chosen_ = true;
    expanded_ = !expanded_;
    emit changed();
}

bool GuidedSetupModel::expired() const { return status_ && now_() >= expires_; }

QVariantMap GuidedSetupModel::status() const {
    return status_ && !expired() ? status_->display(locale_) : QVariantMap{};
}

QStringList GuidedSetupModel::blockerIds() const {
    return status_ && !expired() ? status_->blockers : QStringList{};
}

QString GuidedSetupModel::statusId() const {
    return expired() ? QStringLiteral("guided.unavailable") : statusId_;
}

QVariantMap GuidedSetupModel::result() const {
    return trial_ ? trial_->display(locale_) : QVariantMap{};
}

QString GuidedSetupModel::trialId() const {
    if (!offered_ && status_ && !expired())
        return "guided.no_trial";
    return trialId_;
}

void GuidedSetupModel::poll() {
    const auto now = now_();
    if (expired()) {
        status_.reset();
        statusId_ = "guided.unavailable";
    }
    const bool send = active_ && !reading_ && now >= next_;
    if (send) {
        ++readGeneration_;
        reading_ = true;
        next_ = now + 1s;
    }
    wake_.cancel();
    const auto generation = readGeneration_;
    QPointer<GuidedSetupModel> self(this);
    std::optional<Time> due;
    if (active_ && !reading_)
        due = next_;
    if (status_ && (!due || expires_ < *due))
        due = expires_;
    if (due) {
        wake_.singleShot(*due - now, [self, generation] {
            if (self && generation == self->readGeneration_)
                self->poll();
        });
    }
    emit changed();
    if (!self || !send || generation != readGeneration_)
        return;
    const auto auth = login_->authorizationValue();
    if (auth.isEmpty())
        return login_->invalidateSession();
    readSession_ = login_->session();
    transport_->readSetup(auth, [self, generation](TransportResult result) {
        if (self && self->reading_ && self->readGeneration_ == generation)
            self->complete(false, result);
    });
}

void GuidedSetupModel::edit(const QString &bits) {
    if (!offered_ || running_)
        return;
    bits_ = bits;
    trial_.reset();
    if (trialId_ != "guided.trial_denied")
        trialId_.clear();
    emit changed();
}

void GuidedSetupModel::submit() {
    if (!offered_ || running_)
        return;
    trial_.reset();
    if (!guided::validBits(bits_)) {
        trialId_ = "guided.bad_bits";
        emit changed();
        return;
    }
    trialId_ = "guided.running";
    running_ = true;
    const auto generation = ++trialGeneration_;
    QPointer<GuidedSetupModel> self(this);
    emit changed();
    if (!self || generation != trialGeneration_)
        return;
    const auto auth = login_->authorizationValue();
    if (auth.isEmpty())
        return login_->invalidateSession();
    trialSession_ = login_->session();
    transport_->runTrial(auth, bits_, [self, generation](TransportResult result) {
        if (self && self->running_ && self->trialGeneration_ == generation)
            self->complete(true, result);
    });
}

void GuidedSetupModel::complete(bool trial, const TransportResult &result) {
    (trial ? running_ : reading_) = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(trial ? trialSession_ : readSession_))
        return;
    if (reply->status == 403) {
        clear();
        statusId_ = active_ ? "guided.denied" : "guided.absent";
        if (offered_)
            trialId_ = "guided.trial_denied";
        answer();
    } else if (trial) {
        trial_ = guided::trial(*reply, bits_);
        if (trial_)
            trialId_ = trial_->reason;
        else if (guided::failure(*reply, 400, "invalid_primitive"))
            trialId_ = "guided.refused";
        else if (reply->status == 401 || guided::failure(*reply, 503, "unavailable"))
            trialId_ = "guided.trial_unavailable";
        else
            trialId_ = "guided.trial_invalid";
        emit changed();
        return;
    } else if (reply->status != 401) { // that one is for an earlier session
        const auto received = now_();
        status_ = guided::status(*reply);
        if (status_) {
            statusId_.clear();
            expires_ = received + 3001ms;
        } else {
            statusId_ = guided::failure(*reply, 503, "unavailable") ? "guided.unavailable"
                                                                    : "guided.invalid";
        }
        answer();
    }
    if (now_() >= next_)
        next_ = now_() + 1s;
    poll();
}
} // namespace subathon::desktop
