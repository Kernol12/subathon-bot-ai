// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rules_setup_model.hpp"
#include "guided_setup_json.hpp"
#include "rules_setup_json.hpp"
#include "subathon/desktop/guided_setup_model.hpp"
#include "subathon/desktop/time_setup_model.hpp"

namespace subathon::desktop {
using namespace std::chrono_literals;

namespace {
const QString kChanged = QStringLiteral("rules.changed");
const QString kConflict = QStringLiteral("rules.draft_conflict");
} // namespace

struct RulesSetupModel::Draft {
    rules_json::Rules base;
    int place;
    bool stale; // the settings are others now, or were in between
};

RulesSetupModel::RulesSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {
    // The first connection, so that the page hears it after this.
    connect(this, &RulesSetupModel::changed, this, &RulesSetupModel::recordStart);
}

RulesSetupModel::~RulesSetupModel() { clear(); }

void RulesSetupModel::setLanguageModel(LanguageModel &language) {
    const auto refresh = [this, &language] {
        locale_ = QLocale(language.language());
        emit changed();
    };
    connect(&language, &LanguageModel::languageChanged, this, refresh);
    refresh();
}

void RulesSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                           RulesSetupTransport &transport, TimeSetupModel *time,
                           GuidedSetupModel *guided) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    time_ = time;
    guided_ = guided;
    if (time)
        connect(time, &TimeSetupModel::changed, this, &RulesSetupModel::startChanged);
    if (guided)
        connect(guided, &GuidedSetupModel::changed, this, &RulesSetupModel::startChanged);
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, this, &RulesSetupModel::sessionChanged);
    sessionChanged();
}

// The generation goes first, since a port may answer while it cancels.
void RulesSetupModel::clear(bool keep) {
    ++generation_;
    wake_.cancel();
    rules_.reset();
    status_.clear();
    if (keep) {
        dropTrial();
    } else {
        selected_.clear();
        draft_.reset();
        beginTrial();
    }
    if (std::exchange(pending_, false))
        transport_->cancelRules();
}

void RulesSetupModel::dropTrial(bool changed) {
    ++tryGeneration_;
    const bool said = trial_ || trying_ || trialId_ == kChanged;
    if (!draft_ || trialId_ != kConflict)
        trialId_ = changed && said && !draft_ ? kChanged : QString();
    trial_.reset();
    if (std::exchange(trying_, false))
        transport_->cancelTry();
}

bool RulesSetupModel::expire() {
    if (!rules_ || fresh())
        return false;
    rules_.reset();
    status_ = "time.unavailable";
    dropTrial();
    return true;
}

void RulesSetupModel::beginTrial() {
    ++entry_;
    bits_.clear();
    dropTrial();
}

void RulesSetupModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
    if (time_)
        disconnect(time_, nullptr, this, nullptr);
    if (guided_)
        disconnect(guided_, nullptr, this, nullptr);
    time_.clear();
    guided_.clear();
    login_ = nullptr;
    const QPointer self(this);
    sessionChanged();
    if (self && !login_)
        transport_ = nullptr;
}

bool RulesSetupModel::available() const {
    return login_ && login_->state() == LoginModel::State::SignedIn &&
           connection_->hasCapability("api.setup-rules.v1");
}

bool RulesSetupModel::unstarted() const {
    if (started_ || !available())
        return false;
    // The time settings say it for this purpose; the guided setup only where there are none.
    if (connection_->hasCapability("api.setup-time.v1"))
        return time_ && time_->display().value("editable").toBool();
    return guided_ && guided_->status().value("start") == "guided.open";
}

bool RulesSetupModel::ready() const { return draft_ && fresh() && !draft_->stale && unstarted(); }

void RulesSetupModel::recordStart() {
    noStart_ = unstarted();
    if (draft_ && !noStart_)
        dropTrial();
}

// Both pages read on their own and say it more often than it changes.
void RulesSetupModel::startChanged() {
    const auto editable = time_ ? time_->display().value("editable") : QVariant();
    const bool started = started_ || (editable.isValid() && !editable.toBool()) ||
                         (guided_ && guided_->status().value("start") == "guided.done");
    const bool before = std::exchange(started_, started);
    if (noStart_ != unstarted() || before != started)
        emit changed();
}

void RulesSetupModel::sessionChanged() {
    if (!login_ || login_->state() != LoginModel::State::SignedIn)
        started_ = false;
    const bool connected = available();
    const auto session = login_ ? login_->session() : 0;
    const bool renewed = std::exchange(trySession_, session) != session;
    if (std::exchange(connected_, connected) && connected) {
        // The same owner signed in again: the rules stay, but a trial does not go on.
        if (renewed) {
            draft_.reset();
            beginTrial();
            emit changed();
        }
        return;
    }
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && login_ && login_->state() == LoginModel::State::SignedIn &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (!offered && !offered_)
        return;
    open_ = open_ && offered;
    const bool keep = draft_ && open_ && !renewed;
    clear(keep);
    const QPointer self(this);
    const auto generation = generation_;
    if (std::exchange(offered_, offered) != offered)
        emit offeredChanged(); // which can open the page
    if (self && generation == generation_)
        start(keep);
}

void RulesSetupModel::enter() {
    if (offered_ && !std::exchange(open_, true))
        start();
}

void RulesSetupModel::leave() {
    if (std::exchange(open_, false))
        start();
}

// Begins anew: with a read if the page is open and there is a server, otherwise with nothing.
void RulesSetupModel::start(bool keep) {
    clear(keep);
    if (open_)
        status_ = connected_ ? "time.loading" : "time.unavailable";
    nextPoll_ = now_();
    update(true);
}

// Drops what is too old, tells the page, sends the read that is due and sets the next wake.
void RulesSetupModel::update(bool news) {
    const auto now = now_();
    news |= expire();
    const bool active = open_ && connected_;
    const bool dispatch = active && !pending_ && now >= nextPoll_;
    if (dispatch) {
        ++generation_;
        pending_ = true;
        nextPoll_ = now + 1s;
    }
    // While a read is out only the end of the rules still needs a wake.
    std::optional<Time> due;
    if (active && !pending_)
        due = nextPoll_;
    if (rules_)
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

void RulesSetupModel::request() {
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    session_ = login_->session();
    transport_->readRules(
        authorization, [self = QPointer(this), generation = generation_](TransportResult result) {
            if (self && self->generation_ == generation && self->pending_)
                self->complete(result);
        });
}

void RulesSetupModel::complete(const TransportResult &result) {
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
    auto [rules, problem] = rules_json::decode(*reply);
    // An equal read is only younger, so that nothing on the page moves.
    expire();
    const bool equal = rules && rules_ && *rules == *rules_;
    expires_ = received + 3001ms;
    if (!equal) {
        if (draft_ && rules && *rules != draft_->base)
            draft_->stale = true;
        dropTrial(rules.has_value());
        status_ = problem;
        rules_ = rules ? std::make_unique<rules_json::Rules>(*std::move(rules)) : nullptr;
        if (rules_ && !rules_->definitions.isEmpty() && place() < 0)
            selected_ = rules_->definitions.first().ref;
    }
    update(!equal);
}

bool RulesSetupModel::fresh() const { return rules_ && now_() < expires_; }

int RulesSetupModel::place() const {
    const auto &all = rules_->definitions;
    const auto at = std::ranges::find(all, selected_, &rules_json::Rule::ref);
    return at == all.end() ? -1 : int(at - all.begin());
}

QString RulesSetupModel::statusId() const {
    if (!rules_)
        return status_;
    return !fresh() ? "time.unavailable" : rules_->definitions.isEmpty() ? "rules.empty" : "";
}

int RulesSetupModel::selected() const { return fresh() ? place() : -1; }

void RulesSetupModel::select(int index) {
    if (!fresh() || index < 0 || index >= rules_->definitions.size() || index == place())
        return;
    selected_ = rules_->definitions[index].ref;
    emit changed();
}

QVariantList RulesSetupModel::rules() const {
    QVariantList shown;
    if (!fresh())
        return shown;
    const int chosen = place();
    for (const auto &rule : std::as_const(rules_->definitions)) {
        QVariantList excludes, changes;
        for (const int index : rule.excludes)
            excludes << index;
        for (const auto &change : rule.changes)
            changes << rules_json::display(change, locale_);
        QVariantMap all{{"name", rule.name},       {"description", rule.description},
                        {"enabled", rule.enabled}, {"priority", rule.priority},
                        {"group", rule.group},     {"excludes", excludes},
                        {"changes", changes}};
        if (shown.size() == chosen) {
            QVariantList triggers;
            for (const auto &trigger : rule.triggers)
                triggers << QVariantMap{
                    {"nameId", trigger.nameId},
                    {"condition", rules_json::display(trigger.condition, locale_)}};
            all["common"] = rules_json::display(rule.common, locale_);
            all["triggers"] = triggers;
        }
        shown << all;
    }
    return shown;
}

QString RulesSetupModel::trialId() const {
    if (draft_ && fresh() && !ready())
        return started_ ? "time.locked" : draft_->stale ? "rules.draft_stale" : "time.unavailable";
    return fresh() || (!rules_ && (trialId_ == kChanged || trialId_ == kConflict)) ? trialId_
                                                                                   : QString();
}

QVariantMap RulesSetupModel::trial() const {
    return fresh() && trial_ && (!draft_ || ready()) ? rules_json::display(*trial_, locale_)
                                                     : QVariantMap();
}

bool RulesSetupModel::canSwitch() const {
    return !draft_ && fresh() && place() >= 0 && unstarted();
}

QVariantMap RulesSetupModel::draft() const {
    if (!draft_ || !fresh())
        return {};
    const auto &rule = draft_->base.definitions[draft_->place];
    return {{"index", draft_->place},
            {"name", rule.name},
            {"enabled", !rule.enabled},
            {"ready", ready()},
            {"frozen", started_ || draft_->stale}};
}

void RulesSetupModel::switchRule() {
    if (!canSwitch() || trying_)
        return;
    draft_.reset(new Draft{*rules_, place(), false});
    dropTrial();
    emit changed();
}

void RulesSetupModel::discard() {
    if (!draft_ || trying_)
        return;
    draft_.reset();
    dropTrial();
    emit changed();
}

void RulesSetupModel::edit(const QString &bits) {
    if (!rules_ || trying_ || (draft_ && (started_ || draft_->stale)))
        return;
    bits_ = bits;
    trial_.reset();
    trialId_.clear();
    emit changed();
}

void RulesSetupModel::submit() {
    if (!rules_ || trying_)
        return;
    if (!fresh())
        return update();
    if (draft_ && !ready())
        return;
    trial_.reset();
    rules_json::Request request;
    if (!guided::validBits(bits_))
        request.problem = "guided.bad_bits";
    else if (draft_)
        request = rules_json::switchRequest(draft_->base, draft_->place, bits_,
                                            login_->authorizationValue(), transport_->host());
    trying_ = request.problem.isEmpty();
    trialId_ = trying_ ? "guided.running" : request.problem;
    const auto generation = ++tryGeneration_;
    const QPointer self(this);
    emit changed();
    if (!self || generation != tryGeneration_ || !trying_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    // What says that the event has not started can be too old by now.
    if (draft_ && !ready()) {
        dropTrial();
        return update(true);
    }
    auto completion = [self, generation](TransportResult result) {
        if (self && self->tryGeneration_ == generation && self->trying_)
            self->completeTry(result);
    };
    if (draft_)
        transport_->tryDraft(authorization, request.body, std::move(completion));
    else
        transport_->tryRules(authorization, bits_, std::move(completion));
}

void RulesSetupModel::completeTry(const TransportResult &result) {
    if (trySession_ != login_->session())
        return; // about to be dropped
    trying_ = false;
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply || reply->status == 0)
        return connection_->transportLost();
    if (reply->status == 401 && login_->denied(trySession_))
        return;
    // A refusal is said also when the rules are too old by now, since a read from before it could
    // bring them back.
    const bool denied = reply->status == 403;
    if (!denied && !fresh())
        return update();
    auto [trial, problem] =
        draft_ ? rules_json::trySwitched(*reply, draft_->base, draft_->place, bits_)
               : rules_json::tryOut(*reply, *rules_, bits_);
    if (draft_ && !denied && problem != kConflict && !ready()) {
        dropTrial();
        return update(true);
    }
    trial_ = trial ? std::make_unique<rules_json::Trial>(*std::move(trial)) : nullptr;
    trialId_ = trial_ ? trial_->reason : problem;
    // The rules on the page are not for this account, or no longer those in force.
    if (denied || problem == kChanged || problem == kConflict) {
        rules_.reset();
        status_ = denied ? std::exchange(trialId_, {}) : "time.loading";
        const auto now = now_();
        nextPoll_ = denied ? std::max(nextPoll_, now + 1s) : now;
        ++generation_;
        if (std::exchange(pending_, false))
            transport_->cancelRules();
    }
    update(true);
}

} // namespace subathon::desktop
