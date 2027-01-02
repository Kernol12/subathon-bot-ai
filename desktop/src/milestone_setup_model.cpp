// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_setup_model.hpp"
#include "milestone_progress_json.hpp"
#include "rules_setup_json.hpp"
#include "subathon/desktop/guided_setup_model.hpp"
#include "subathon/desktop/time_setup_model.hpp"
#include "subathon/desktop/timer_view_model.hpp"

#include <QJsonDocument>
#include <QUuid>

#include <algorithm>

namespace subathon::desktop {
using namespace std::chrono_literals;

// One milestone that is edited, added or removed, and its save.
struct MilestoneSetupModel::Draft {
    QString kind, ref, points, name; // the last two as typed
    milestone_json::Saved base;      // the settings that it is a change of
    std::pair<QString, QString> first = {points, name};
    bool moved = false;                   // the settings are others by now
    bool sending = false, unsure = false; // the request is out, or its outcome is unknown
    QJsonObject request = {};             // the last one, without its ID
    QByteArray body = {};                 // the same as sent
    milestone_json::Outcome refusal = {}; // of the last save, also without a request
};

MilestoneSetupModel::MilestoneSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

MilestoneSetupModel::~MilestoneSetupModel() { clear(); }

void MilestoneSetupModel::setLanguageModel(LanguageModel &language) {
    const auto refresh = [this, &language] {
        numbers_ = language.formatLocale();
        emit changed();
    };
    connect(&language, &LanguageModel::formatChanged, this, refresh);
    refresh();
}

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
    if (sending()) {
        draft_->sending = false;
        draft_->unsure = true;
    }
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
    if (!offered) {
        draft_.reset();
        confirmed_ = {};
    }
    const QPointer self(this);
    const auto generation = generation_;
    if (std::exchange(offered_, offered) != offered)
        emit offeredChanged(); // which can open the page
    if (self && generation == generation_)
        start();
}

void MilestoneSetupModel::enter() {
    if (!std::exchange(open_, true) && offered_ && !sending())
        start();
}

void MilestoneSetupModel::leave() {
    if (std::exchange(open_, false) && offered_ && !sending())
        start();
}

// Begins anew: with a read if the page is open and there is a server, otherwise with nothing. The
// milestone of a draft stays the chosen one.
void MilestoneSetupModel::start(const QString &chosen) {
    clear();
    chosen_ = chosen.isEmpty() && draft_ ? draft_->ref : chosen;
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
    transport_->readTargets(authorization, answer());
}

MilestoneSetupTransport::Completion MilestoneSetupModel::answer() {
    return [self = QPointer(this), generation = generation_](TransportResult result) {
        if (self && self->generation_ == generation && self->pending_)
            self->complete(result);
    };
}

void MilestoneSetupModel::complete(const TransportResult &result) {
    pending_ = false;
    const bool save = sending();
    const auto *reply = std::get_if<HttpReply>(&result);
    if (save) {
        draft_->sending = false;
        draft_->unsure = !reply || reply->status == 0;
    }
    if (!reply || reply->status == 0)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(session_))
        return;
    if (save)
        return settle(*reply);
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
    if (saved && draft_)
        draft_->moved |= *saved != draft_->base;
    if (saved && confirmed_ != std::pair(saved->configuration, saved->revision))
        confirmed_ = {};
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
    auto targets = saved_->targets;
    for (qsizetype i = 0; numbers_ && i < targets.size(); ++i)
        targets[i] = milestone_json::signedPoints(saved_->micro[i].toLongLong(), *numbers_);
    return {{"targets", targets}, {"names", saved_->names}};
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

bool MilestoneSetupModel::sending() const { return draft_ && draft_->sending; }
bool MilestoneSetupModel::compared() const { return draft_ && (draft_->moved || started_); }
bool MilestoneSetupModel::matching() const {
    return draft_ && !sending() && !compared() && fresh() && *saved_ == draft_->base;
}
bool MilestoneSetupModel::canEdit() const {
    return !draft_ && fresh() && saved_->editable && !started_;
}
bool MilestoneSetupModel::canAdd() const { return canEdit() && saved_->refs.size() < 64; }
bool MilestoneSetupModel::canSave() const {
    return matching() &&
           (draft_->kind != u"edit" || draft_->first != std::pair(draft_->points, draft_->name));
}

QVariantMap MilestoneSetupModel::draft() const {
    if (!draft_)
        return {};
    const auto &d = *draft_;
    const auto &problem = d.refusal.problem, &place = d.refusal.place;
    const bool wrong = !place.isEmpty() && !compared();
    auto points = d.points; // as typed, but what a removal takes away is only read
    if (const auto at = d.base.refs.indexOf(d.ref); numbers_ && d.kind == u"remove")
        points = milestone_json::signedPoints(d.base.micro[at].toLongLong(), *numbers_);
    return {{"kind", d.kind},
            {"points", points},
            {"name", d.name},
            {"index", fresh() ? int(saved_->refs.indexOf(d.ref)) : -1},
            {"saving", d.sending},
            {"compared", compared()},
            {"matching", matching()},
            {"canSave", canSave()},
            {"field", !wrong             ? ""
                      : place == u"name" ? "milestoneName"
                                         : "milestonePoints"},
            {"problem", wrong ? problem : QString()}};
}

// What the settings are now says more than why an earlier save of them was refused.
QStringList MilestoneSetupModel::messageIds() const {
    QStringList ids{draft_ && draft_->unsure ? "time.unsure" : "",
                    draft_ && !compared() && draft_->refusal.place.isEmpty()
                        ? draft_->refusal.problem
                        : QString(),
                    draft_ && draft_->moved && !started_ ? "time.changed" : "",
                    confirmed_.first.isEmpty() ? "" : "time.saved"};
    ids.removeAll("");
    return ids;
}

void MilestoneSetupModel::begin(const QString &kind) {
    const QPointer self(this);
    learnStart();
    if (!self)
        return;
    // Looked up once: the read can expire between two looks.
    const int at = kind == u"add" ? 0 : selected();
    if (at < 0 || !(kind == u"add" ? canAdd() : canEdit()))
        return;
    confirmed_ = {};
    const auto &now = *saved_;
    if (kind == u"add") {
        const auto ref =
            rules_json::freeReference("milestone/" + now.revision.toLatin1(), now.refs);
        draft_.reset(new Draft{kind, ref, {}, {}, now});
    } else {
        // Another sign than these two is shown, but not read.
        const auto sign = QLocale().decimalPoint();
        auto points = now.targets[at];
        if (sign != u"." && sign != u",")
            points.replace(sign, ".");
        draft_.reset(new Draft{kind, chosen_, points, now.names[at], now});
    }
    emit changed();
}

// Also taken while no settings are shown, so that nothing typed is lost before the inputs lock.
void MilestoneSetupModel::change(const QString &points, const QString &name) {
    if (!draft_ || sending() || compared() || draft_->kind == u"remove" ||
        std::pair(points, name) == std::pair(draft_->points, draft_->name))
        return;
    draft_->points = points;
    draft_->name = name;
    draft_->refusal = {};
    emit changed();
}

void MilestoneSetupModel::discard() {
    if (!draft_ || sending())
        return;
    draft_.reset();
    emit changed();
}

void MilestoneSetupModel::save() {
    const QPointer self(this);
    learnStart();
    if (!self || !canSave())
        return;
    auto &d = *draft_;
    const auto refuse = [&](const QString &problem, const QString &place = {}) {
        d.refusal = {.problem = problem, .place = place};
        emit changed();
    };
    const bool removes = d.kind == u"remove";
    QJsonObject request{{"configuration_ref", d.base.configuration},
                        {"expected_revision", d.base.revision},
                        {"kind", removes ? "remove" : "set"},
                        {"milestone_ref", d.ref}};
    if (!removes) {
        const auto points = rules_json::typedAmount(false, d.points).fixed;
        if (points.toLongLong() <= 0)
            return refuse("rules.invalid_value", "target_micro_points");
        const auto same = d.base.micro.indexOf(points);
        if (same >= 0 && d.base.refs[same] != d.ref)
            return refuse("milestone.duplicate", "target_micro_points");
        if (!d.name.isEmpty() && !milestone_json::isName(d.name))
            return refuse("rules.invalid_value", "name");
        request["target_micro_points"] = points;
        request["name"] = d.name.isEmpty() ? QJsonValue() : QJsonValue(d.name);
    }
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    // The same save after an unconfirmed one is sent as it was, with its ID.
    auto body = d.body;
    if (!d.unsure || request != d.request) {
        auto whole = request;
        whole["operation_id"] = QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
        const auto fits = rules_json::sized(whole, "/api/v1/setup/milestones/save", authorization,
                                            transport_->targetsHost());
        if (d.base.configuration.size() > 512 || !fits.problem.isEmpty())
            return refuse("time.large");
        body = fits.body;
    }
    if (!canSave()) // The read can have expired meanwhile.
        return;
    const auto chosen = chosen_;
    clear(); // A read that is out goes first.
    chosen_ = chosen;
    d.refusal = {};
    d.request = request;
    d.body = body;
    d.unsure = false;
    d.sending = pending_ = true;
    status_ = "time.saving";
    session_ = login_->session();
    transport_->saveTargets(authorization, body, answer());
    if (self)
        emit changed();
}

// Takes what the answer proves about the save, and reads anew. After a renewal it proves nothing:
// it is about the earlier session.
void MilestoneSetupModel::settle(const HttpReply &reply) {
    auto &d = *draft_;
    const auto outcome = session_ != login_->session()
                             ? milestone_json::Outcome()
                             : milestone_json::decodeOutcome(reply, d.base, d.kind == u"remove");
    auto chosen = chosen_;
    if (!outcome.configuration.isEmpty()) {
        confirmed_ = {outcome.configuration, outcome.revision};
        chosen = d.ref;
        draft_.reset();
    } else {
        d.unsure = outcome.problem.isEmpty();
        d.refusal = outcome;
    }
    start(chosen);
}

} // namespace subathon::desktop
