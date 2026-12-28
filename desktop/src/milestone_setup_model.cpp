// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_setup_model.hpp"
#include "milestone_progress_json.hpp"
#include "rules_setup_json.hpp"
#include "subathon/desktop/guided_setup_model.hpp"
#include "subathon/desktop/time_setup_model.hpp"
#include "subathon/desktop/timer_view_model.hpp"

#include <algorithm>

namespace subathon::desktop {
using namespace std::chrono_literals;

MilestoneSetupModel::MilestoneSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

MilestoneSetupModel::~MilestoneSetupModel() { clear(); }

void MilestoneSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                               MilestoneSetupTransport &transport, const Sources &sources) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    timer_ = sources.timer;
    progress_ = sources.progress;
    time_ = sources.time;
    guided_ = sources.guided;
    links_ = std::make_unique<QObject>();
    const auto learn = [this](auto *source, auto signal) {
        if (source)
            connect(source, signal, links_.get(), [this] { learnStart(); });
    };
    learn(sources.timer, &TimerViewModel::changed);
    learn(sources.progress, &MilestoneViewModel::changed);
    learn(sources.time, &TimeSetupModel::changed);
    learn(sources.guided, &GuidedSetupModel::changed);
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, links_.get(), [this] { sessionChanged(); });
    sessionChanged();
}

void MilestoneSetupModel::detach() {
    links_.reset();
    login_ = nullptr;
    sessionChanged();
}

// The generation goes first, since a port may answer while it cancels.
void MilestoneSetupModel::clear() {
    ++generation_;
    wake_.cancel();
    saved_.reset();
    status_.clear();
    chosen_.clear();
    if (std::exchange(pending_, false))
        transport_->cancelTargets();
}

bool MilestoneSetupModel::signedIn() const {
    return login_ && login_->state() == LoginModel::State::SignedIn;
}

// The other reads say it more often than it changes. A missing one says nothing.
void MilestoneSetupModel::learnStart() {
    if (started_ || !signedIn())
        return;
    const auto status = timer_ ? timer_->view().status : std::nullopt;
    const auto editable = time_ ? time_->display().value("editable") : QVariant();
    started_ = (status && *status != TimerStatus::Ready) || (progress_ && progress_->view()) ||
               (editable.isValid() && !editable.toBool()) ||
               (guided_ && guided_->status().value("start") == "guided.done");
    if (started_)
        emit changed();
}

void MilestoneSetupModel::sessionChanged() {
    if (!signedIn())
        started_ = false;
    const bool connected = signedIn() && connection_->hasCapability("api.setup-milestones.v1");
    if (std::exchange(connected_, connected) && connected)
        return;
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && signedIn() &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (!offered && !offered_)
        return;
    clear();
    const QPointer self(this);
    const auto generation = generation_;
    if (std::exchange(offered_, offered) != offered)
        emit offeredChanged(); // which can open the page
    if (self && generation == generation_)
        start();
}

void MilestoneSetupModel::enter() {
    if (!std::exchange(open_, true) && offered_)
        start();
}

void MilestoneSetupModel::leave() {
    if (std::exchange(open_, false) && offered_)
        start();
}

// Begins anew: with a read if the page is open and there is a server, otherwise with nothing.
void MilestoneSetupModel::start() {
    clear();
    if (open_ && offered_)
        status_ = connected_ ? "time.loading" : "time.unavailable";
    nextPoll_ = now_();
    update(true);
}

// Drops what is too old, tells the page, sends the read that is due and sets the next wake.
void MilestoneSetupModel::update(bool news) {
    const auto now = now_();
    if (saved_ && !fresh()) {
        saved_.reset();
        status_ = "time.unavailable";
        news = true;
    }
    const bool active = open_ && connected_;
    const bool dispatch = active && !pending_ && now >= nextPoll_;
    if (dispatch) {
        ++generation_;
        pending_ = true;
        nextPoll_ = now + 1s;
    }
    // While a read is out only the end of the milestones still needs a wake.
    std::optional<Time> due;
    if (active && !pending_)
        due = nextPoll_;
    if (saved_)
        due = std::min(due.value_or(expires_), expires_);
    wake_.cancel();
    const auto generation = generation_;
    const QPointer self(this);
    if (due)
        wake_.singleShot(*due - now, [self, generation] {
            if (self && self->generation_ == generation)
                self->update();
        });
    if (news)
        emit changed();
    if (dispatch && self && generation == generation_)
        request();
}

void MilestoneSetupModel::request() {
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    transport_->readTargets(
        authorization, [self = QPointer(this), generation = generation_](TransportResult result) {
            if (self && self->generation_ == generation && self->pending_)
                self->complete(result);
        });
}

void MilestoneSetupModel::complete(const TransportResult &result) {
    pending_ = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply || reply->status == 0)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(session_))
        return;
    const auto received = now_();
    if (session_ != login_->session()) { // tells nothing about the present session
        nextPoll_ = received;
        return update();
    }
    if (received >= nextPoll_)
        nextPoll_ = received + 1s;
    auto saved = milestone_json::decodeSaved(*reply, QLocale());
    // An equal read is only younger, so that nothing on the page moves.
    const bool equal = saved && fresh() && *saved == *saved_;
    expires_ = received + 3001ms;
    if (!equal) {
        status_ = saved ? QString() : rules_json::refusal(*reply);
        started_ |= saved && !saved->editable;
        if (saved && !saved->refs.contains(chosen_))
            chosen_ = saved->refs.value(0);
        saved_ = saved ? std::make_unique<milestone_json::Saved>(*std::move(saved)) : nullptr;
    }
    update(!equal);
}

QString MilestoneSetupModel::statusId() const {
    if (!saved_)
        return status_;
    return !fresh()                 ? "time.unavailable"
           : saved_->refs.isEmpty() ? "scene.track.position.empty"
                                    : "";
}

QString MilestoneSetupModel::stateId() const {
    return started_ ? "time.locked" : fresh() ? "milestone.before" : "";
}

QVariantMap MilestoneSetupModel::display() const {
    if (!fresh() || saved_->refs.isEmpty())
        return {};
    return {{"targets", saved_->targets}, {"names", saved_->names}};
}

int MilestoneSetupModel::selected() const {
    return fresh() ? int(saved_->refs.indexOf(chosen_)) : -1;
}

void MilestoneSetupModel::select(int index) {
    if (!fresh() || index < 0 || index >= saved_->refs.size() || index == selected())
        return;
    chosen_ = saved_->refs[index];
    emit changed();
}

} // namespace subathon::desktop
