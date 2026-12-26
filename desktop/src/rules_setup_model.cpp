// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rules_setup_model.hpp"
#include "rules_setup_json.hpp"

#include <QPointer>

namespace subathon::desktop {
using namespace std::chrono_literals;

RulesSetupModel::RulesSetupModel(Clock &wake, std::function<Time()> now)
    : wake_(wake), now_(std::move(now)) {}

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
                           RulesSetupTransport &transport) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    // Login forwards each connection change, including renegotiation.
    connect(login_, &LoginModel::changed, this, &RulesSetupModel::sessionChanged);
    sessionChanged();
}

// The generation goes first, since a port may answer while it cancels.
void RulesSetupModel::clear() {
    ++generation_;
    wake_.cancel();
    rules_.reset();
    status_.clear();
    selected_.clear();
    if (std::exchange(pending_, false))
        transport_->cancelRules();
}

void RulesSetupModel::detach() {
    if (!login_)
        return;
    disconnect(login_, nullptr, this, nullptr);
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

void RulesSetupModel::sessionChanged() {
    const bool connected = available();
    if (std::exchange(connected_, connected) && connected)
        return;
    // Without the server the page stays as long as the same session can come back.
    const bool offered =
        connected || (offered_ && login_ && login_->state() == LoginModel::State::SignedIn &&
                      QList{ConnectionState::Reconnecting, ConnectionState::Offline}.contains(
                          connection_->state()));
    if (!offered && !offered_)
        return;
    open_ = open_ && offered;
    clear();
    const QPointer self(this);
    const auto generation = generation_;
    if (std::exchange(offered_, offered) != offered)
        emit offeredChanged(); // which can open the page
    if (self && generation == generation_)
        start();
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
void RulesSetupModel::start() {
    clear();
    if (open_)
        status_ = connected_ ? "time.loading" : "time.unavailable";
    nextPoll_ = now_();
    update(true);
}

// Drops what is too old, tells the page, sends the read that is due and sets the next wake.
void RulesSetupModel::update(bool news) {
    const auto now = now_();
    if (rules_ && !fresh()) {
        rules_.reset();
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
    const bool equal = rules && fresh() && *rules == *rules_;
    expires_ = received + 3001ms;
    if (!equal) {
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

QString RulesSetupModel::trialId() const { return {}; }
QVariantMap RulesSetupModel::trial() const { return {}; }
void RulesSetupModel::edit(const QString &) {}
void RulesSetupModel::submit() {}

} // namespace subathon::desktop
