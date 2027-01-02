// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rules_setup_model.hpp"
#include "guided_setup_json.hpp"
#include "rules_setup_json.hpp"
#include "subathon/desktop/guided_setup_model.hpp"
#include "subathon/desktop/time_setup_model.hpp"
#include "subathon/desktop/timer_view_model.hpp"

#include <QJsonArray>
#include <QUuid>

namespace subathon::desktop {
using namespace std::chrono_literals;

namespace {
const QString kChanged = QStringLiteral("rules.changed");
const QString kConflict = QStringLiteral("rules.draft_conflict");
const QString kSaving = QStringLiteral("time.saving");
const QString kSaved = QStringLiteral("time.saved");
const QString kUnsure = QStringLiteral("time.unsure");
const QString kSaveConflict = QStringLiteral("rules.save_conflict");
const QString kLiveConflict = QStringLiteral("rules.live_conflict");
const QString kInForce = QStringLiteral("rules.in_force");
const QString kSelection = QStringLiteral("rules.edit_selection");
const QString kTriggers = QStringLiteral("rules.edit_triggers");
const QString kConditions = QStringLiteral("rules.edit_conditions");
const QString kGroup = QStringLiteral("exclusive_group_ref");
const QString kExcluded = QStringLiteral("excluded_rule_refs");
const QString kTriggerList = QStringLiteral("triggers");

// Whether `trigger`, or a new one, can be of this kind.
bool isChoice(const rules_json::Trigger &trigger, const QString &kind) {
    return std::ranges::any_of(rules_json::choices(trigger), [&](const auto &one) {
        return one.kind == kind && one.fieldId.isEmpty();
    });
}
// What is wrong with the name or the description of a rule, a catalog ID.
QString textProblem(const QString &text, bool name) {
    return name && text.isEmpty() ? "rules.name_required" : rules_json::textProblem(text);
}
} // namespace

struct RulesSetupModel::Draft {
    rules_json::Rules base;
    rules_json::Edit edit;    // what submit() tries, with what is typed
    Phase phase;              // it was begun in, and only counts in
    QString changeId;         // of beginChange()
    bool amounts = false;     // it is about these
    bool stale = false;       // the settings are others now, or were in between
    QString problems[2] = {}; // of the name and the description, or of the priority
    // For the amounts: what is typed for each action, nothing while that is the text shown for
    // `change`.
    struct Entry {
        rules_json::Change change;
        std::optional<QString> typed = {};
        QString problem = {};
    };
    QList<Entry> entries = {};
    // The one change of their list or of the triggers, a catalog ID, with the old and the new
    // number of the action or the trigger, from 1 or 0 for none, the only entry that can be edited
    // then, or -1, and the names of the trigger at both.
    struct ListChange {
        QString id;
        int from = 0, to = 0, editable = -1;
        QString fromId = {}, toId = {};
    } list = {};
    std::optional<rules_json::Condition> condition = {}; // the one that is changed
    // The accepted trial that the last save was sent for, with its change and its ID. The same save
    // has the ID again.
    std::optional<rules_json::Trial> sent = {};
    std::optional<rules_json::Edit> sentEdit = {};
    QString operation = {};
    bool unsure = false; // that save can have been stored without an answer that says so
    bool out = false;    // the save that is said to run was sent
    std::optional<rules_json::Trial> refused = {}; // why the last save was not stored

    bool selects() const { return changeId == kSelection; }
    bool hasTriggers() const { return changeId == kTriggers; }
    bool hasConditions() const { return changeId == kConditions; }
    bool hasTexts() const {
        return !changeId.isEmpty() && edit.rule && !selects() && !hasTriggers() && !hasConditions();
    }
    bool hasList() const { return amounts && !base.definitions[edit.index].changes.isEmpty(); }
    // The list can be changed: this was not done yet, and no amount is edited.
    bool listOpen() const {
        return hasList() && list.id.isEmpty() &&
               std::ranges::none_of(entries,
                                    [](const Entry &one) { return one.typed.has_value(); });
    }

    // Nothing is chosen yet: what the first action changes, or the one change of the triggers. Or
    // the condition is not complete, wrong or as it was.
    bool isOpen() const {
        return hasConditions() ? edit.rule == base.definitions[edit.index]
               : amounts       ? !hasList() && entries.isEmpty()
                               : hasTriggers() && list.id.isEmpty();
    }

    // Makes the rule of the amounts typed. Says whether all that is typed is right, and with
    // `check` also on the page.
    bool amend(const QLocale &locale, bool check = false) {
        QList<rules_json::Change> changes;
        bool right = true;
        if (check && hasTexts()) {
            problems[0] = textProblem(edit.rule->name, true);
            problems[1] = textProblem(edit.rule->description, false);
            right = problems[0].isEmpty() && problems[1].isEmpty();
        }
        if (check && selects()) {
            right = rules_json::isPriority(edit.rule->priority);
            problems[0] = right ? "" : "rules.bad_priority";
        }
        for (auto &[change, typed, problem] : entries) {
            if (!change.fixed.isEmpty() && typed == rules_json::amountText(change, locale)) {
                typed.reset();
                problem.clear();
            }
            changes << change;
            if (!typed)
                continue;
            auto [fixed, why] = rules_json::typedAmount(change.unit == u"milliseconds", *typed);
            changes.last().fixed = fixed;
            right &= why.isEmpty();
            if (check)
                problem = why;
        }
        if (amounts)
            edit.rule = rules_json::withChanges(base.definitions[edit.index], changes);
        return right;
    }
};

RulesSetupModel::RulesSetupModel(Clock &wake, std::function<Time()> now,
                                 std::function<QTimeZone()> zone)
    : wake_(wake), now_(std::move(now)), askZone_(std::move(zone)) {}

RulesSetupModel::~RulesSetupModel() { clear(); }

void RulesSetupModel::setLanguageModel(LanguageModel &language) {
    const auto refresh = [this, &language] {
        locale_ = QLocale(language.language());
        if (draft_)
            draft_->amend(locale_);
        tell();
    };
    connect(&language, &LanguageModel::languageChanged, this, refresh);
    connect(&language, &LanguageModel::formatChanged, this, [this, &language] {
        format_ = language.formatLocale();
        emit changed(); // not tell(), which can end a trial
    });
    format_ = language.formatLocale();
    refresh();
}

void RulesSetupModel::bind(ConnectionModel &connection, LoginModel &login,
                           RulesSetupTransport &transport, TimeSetupModel *time,
                           GuidedSetupModel *guided, TimerViewModel *timer) {
    detach();
    connection_ = &connection;
    login_ = &login;
    transport_ = &transport;
    time_ = time;
    guided_ = guided;
    timer_ = timer;
    if (time)
        connect(time, &TimeSetupModel::changed, this, &RulesSetupModel::startChanged);
    if (guided)
        connect(guided, &GuidedSetupModel::changed, this, &RulesSetupModel::startChanged);
    if (timer)
        connect(timer, &TimerViewModel::observed, this, &RulesSetupModel::startChanged);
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
        endSave();
        dropTrial();
    } else {
        selected_.clear();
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

bool RulesSetupModel::saving() const { return saveId_ == kSaving; }

void RulesSetupModel::lapse() {
    dropTrial();
    nextPoll_ = now_();
    update(true);
}

void RulesSetupModel::endSave() {
    ++saveGeneration_;
    if (!saving())
        return;
    saveId_.clear();
    if (!draft_->out)
        return;
    saveId_ = kUnsure;
    draft_->unsure = true;
    transport_->cancelSave();
}

void RulesSetupModel::beginTrial() {
    endSave();
    draft_.reset();
    saveId_.clear();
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
    if (timer_)
        disconnect(timer_, nullptr, this, nullptr);
    time_.clear();
    guided_.clear();
    timer_.clear();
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

bool RulesSetupModel::offersLive() const {
    return available() && connection_->hasCapability("api.live-rules.v1");
}

bool RulesSetupModel::unstarted() const {
    if (started_ || !available())
        return false;
    // The time settings say it for this purpose; the guided setup only where there are none.
    if (connection_->hasCapability("api.setup-time.v1"))
        return time_ && time_->display().value("editable").toBool();
    return guided_ && guided_->status().value("start") == "guided.open";
}

// A timer that is waiting for a review or has no clock gives no read at all.
RulesSetupModel::Phase RulesSetupModel::phase() const {
    if (unstarted())
        return Phase::Before;
    if (!started_ || !offersLive())
        return Phase::Unknown;
    const auto timer = timer_ ? timer_->lifecycleOf(login_->session()) : std::nullopt;
    if (timer == TimerLifecycle::Finished)
        return Phase::Finished;
    // Nothing more is begun during a sign-out.
    return timer == TimerLifecycle::Active && login_->signOutId() != u"overlay.running"
               ? Phase::Live
               : Phase::Waiting;
}

QVariantMap RulesSetupModel::said(const rules_json::Trigger &trigger) const {
    return {{"nameId", trigger.nameId},
            {"condition", rules_json::display(trigger.condition, locale_, format_)}};
}

bool RulesSetupModel::ready() const {
    return draft_ && fresh() && !draft_->stale && told_ == draft_->phase;
}
bool RulesSetupModel::readyNow() const { return ready() && phase() == told_; }

void RulesSetupModel::tell() {
    told_ = phase();
    if (draft_ && told_ != draft_->phase)
        dropTrial();
    emit changed();
}

// Both pages read on their own and say it more often than it changes. The timer counts only where
// it lets the owner change something.
void RulesSetupModel::startChanged() {
    const auto editable = time_ ? time_->display().value("editable") : QVariant();
    const auto timer =
        timer_ && offersLive() ? timer_->lifecycleOf(login_->session()) : std::nullopt;
    const bool started = started_ || (editable.isValid() && !editable.toBool()) ||
                         (guided_ && guided_->status().value("start") == "guided.done") ||
                         (timer && *timer != TimerLifecycle::Ready);
    const bool before = std::exchange(started_, started);
    if (started && offersLive() && !std::exchange(crossed_, true))
        return cross();
    if (told_ != phase() || before != started)
        tell();
}

// Ends all that was read and tried before, also with the same settings. A change stays to be looked
// at and discarded, never to be sent. Only a save that was sent still gets its answer, for which
// the new read waits.
void RulesSetupModel::cross() {
    if (saving() && !draft_->out)
        endSave();
    bits_.clear();
    ++entry_;
    ++generation_;
    rules_.reset();
    status_ = open_ ? "time.loading" : "";
    nextPoll_ = now_();
    trialId_.clear();
    dropTrial();
    if (std::exchange(pending_, false))
        transport_->cancelRules();
    update(true);
}

void RulesSetupModel::sessionChanged() {
    if (!login_ || login_->state() != LoginModel::State::SignedIn)
        started_ = crossed_ = false;
    const bool connected = available();
    // Without the offer a change for the running event is over, also once the offer is back.
    if (connected && draft_ && draft_->phase == Phase::Live && !offersLive())
        draft_->stale = true;
    const auto session = login_ ? login_->session() : 0;
    const bool renewed = std::exchange(trySession_, session) != session;
    if (std::exchange(connected_, connected) && connected) {
        const QPointer self(this);
        // The same owner signed in again: the rules stay, but a trial does not go on.
        if (renewed) {
            beginTrial();
            update(true); // since a save holds the reads back
        }
        // A sign-out began or failed, or the timer counts for another session now.
        if (self)
            startChanged();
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
    // With another offer what is known of the event can mean something else.
    if (self && available())
        startChanged();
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
    const bool active = open_ && connected_ && !saving();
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
        tell();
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
    if (rules && saveId_ == kSaved && rules->configuration != saved_)
        saveId_.clear();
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
    tell();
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
            changes << rules_json::display(change, reading());
        QVariantMap all{{"name", rule.name},       {"description", rule.description},
                        {"enabled", rule.enabled}, {"priority", rule.priority},
                        {"group", rule.group},     {"excludes", excludes},
                        {"changes", changes}};
        if (shown.size() == chosen) {
            QVariantList triggers;
            for (const auto &trigger : rule.triggers)
                triggers << said(trigger);
            all["common"] = rules_json::display(rule.common, locale_, format_);
            all["triggers"] = triggers;
        }
        shown << all;
    }
    return shown;
}

QString RulesSetupModel::trialId() const {
    if (draft_ && fresh() && !ready())
        return started_ && !live()                          ? "time.locked"
               : started_ && draft_->phase == Phase::Before ? "rules.live_start"
               : saveId() == kInForce                       ? ""
               : draft_->stale                              ? "rules.draft_stale"
               : live()                                     ? waitId()
                                                            : "time.unavailable";
    if (!fresh() && (rules_ || (trialId_ != kChanged && trialId_ != kConflict)))
        return {};
    return trialId_ == kConflict && draft_ && draft_->phase == Phase::Live ? kLiveConflict
                                                                           : trialId_;
}

QVariantMap RulesSetupModel::trial() const {
    if (fresh() && draft_ && draft_->refused && !draft_->stale)
        return rules_json::display(*draft_->refused, reading());
    return fresh() && trial_ && (!draft_ || ready()) ? rules_json::display(*trial_, reading())
                                                     : QVariantMap();
}

bool RulesSetupModel::live() const { return told_ >= Phase::Live; }
QString RulesSetupModel::waitId() const {
    return told_ == Phase::Waiting    ? "rules.live_wait"
           : told_ == Phase::Finished ? "timer.status.finished"
                                      : "";
}

bool RulesSetupModel::canInsert() const {
    return !draft_ && fresh() && (told_ == Phase::Before || told_ == Phase::Live);
}
bool RulesSetupModel::canSwitch() const { return canInsert() && place() >= 0; }

QVariantMap RulesSetupModel::draft() const {
    if (!draft_ || !fresh())
        return {};
    const auto &edit = draft_->edit;
    const auto &rule = edit.rule ? *edit.rule : draft_->base.definitions[edit.index];
    QVariantMap shown{{"index", edit.index},
                      {"name", rule.name},
                      {"enabled", rule.enabled != (edit.kind == rules_json::Edit::Switch)},
                      {"ready", ready()},
                      {"frozen", draft_->stale || told_ == Phase::Finished ||
                                     (started_ && (!live() || draft_->phase == Phase::Before))},
                      {"live", draft_->phase == Phase::Live}};
    if (!draft_->changeId.isEmpty()) {
        QStringList names;
        const auto proposed = rules_json::proposed(draft_->base, edit);
        for (const auto &one : proposed.definitions)
            names << one.name;
        shown.insert({{"changeId", draft_->changeId}, {"names", names}});
    }
    if (edit.kind == rules_json::Edit::Move)
        shown["to"] = edit.to;
    if (draft_->hasTexts()) {
        const auto text = [this](const char *nameId, const QString &typed, int index) {
            return QVariantMap{
                {"nameId", nameId}, {"text", typed}, {"problemId", draft_->problems[index]}};
        };
        shown["texts"] = QVariantList{text("rules.name", rule.name, 0),
                                      text("rules.description", rule.description, 1)};
    }
    if (draft_->selects()) {
        const auto group = rule.wire[kGroup];
        QVariantList others,
            groups{QVariantMap{{"nameId", "provider.none"}, {"on", group.isNull()}}};
        bool chosen = group.isNull();
        const auto &all = draft_->base.definitions;
        for (int i = 0; i < all.size(); ++i) {
            if (all[i].group == groups.size()) { // the first one of it
                const bool on = all[i].wire[kGroup] == group;
                groups << QVariantMap{
                    {"group", all[i].group}, {"index", i}, {"name", all[i].name}, {"on", on}};
                chosen |= on;
            }
            if (i != edit.index)
                others << QVariantMap{
                    {"index", i}, {"name", all[i].name}, {"on", rule.excludes.contains(i)}};
        }
        groups << QVariantMap{{"nameId", "rules.new_group"}, {"on", !chosen}};
        const QVariantMap priority{{"text", rule.priority}, {"problemId", draft_->problems[0]}};
        shown.insert({{"priority", priority}, {"groups", groups}, {"others", others}});
    }
    const bool free = ready() && !trying_ && !saving();
    if (draft_->hasTriggers()) {
        const auto listed = [](const QList<rules_json::Choice> &choices) {
            QVariantList all;
            for (const auto &[kind, nameId, fieldId] : choices)
                all << QVariantMap{{"kind", kind}, {"nameId", nameId}, {"fieldId", fieldId}};
            return all;
        };
        QVariantList items;
        for (const auto &trigger : rule.triggers) {
            const auto choices = rules_json::choices(trigger);
            auto item = said(trigger);
            item.insert({{"offered", !choices.isEmpty()}, {"choices", listed(choices)}});
            items << item;
        }
        const auto &done = draft_->list;
        shown["triggers"] = QVariantMap{{"open", free && draft_->isOpen()},
                                        {"changeId", done.id},
                                        {"from", done.from},
                                        {"to", done.to},
                                        {"fromId", done.fromId},
                                        {"toId", done.toId},
                                        {"items", items},
                                        {"kinds", listed(rules_json::choices())}};
    }
    if (draft_->hasConditions()) {
        const auto &condition = draft_->condition;
        auto all = rules_json::display(rule, condition, !draft_->isOpen(), locale_, format_);
        all["open"] = free && !condition;
        shown["conditions"] = all;
    }
    if (!draft_->amounts)
        return shown;
    QVariantList amounts, idle;
    for (const auto &[change, typed, problem] : std::as_const(draft_->entries))
        amounts << QVariantMap{{"nameId", rules_json::display(change, locale_)["nameId"]},
                               {"text", typed ? *typed : rules_json::amountText(change, locale_)},
                               {"problemId", problem}};
    if (trial_ && trial_->decisions)
        for (int i = 0; const auto &effect : (*trial_->decisions)[edit.index].effects)
            if (++i; !effect.applied)
                idle << i;
    shown.insert({{"amounts", amounts}, {"first", !draft_->hasList()}, {"idle", idle}});
    if (const auto &done = draft_->list; draft_->hasList())
        shown["list"] = QVariantMap{{"open", free && draft_->listOpen()},
                                    {"changeId", done.id},
                                    {"from", done.from},
                                    {"to", done.to},
                                    {"editable", done.editable}};
    return shown;
}

void RulesSetupModel::switchRule() {
    if (canSwitch())
        begin(place());
}

void RulesSetupModel::editAmounts() {
    using rules_json::Edit;
    if (canSwitch())
        begin(Edit(Edit::Replace, place(), -1, rules_->definitions[place()]));
}

void RulesSetupModel::beginChange(const QString &what) {
    using rules_json::Edit;
    if (what == u"rules.insert" && canInsert())
        return begin(Edit(Edit::New, place() + 1, -1, rules_json::addedRule(*rules_)), what);
    if (!canSwitch())
        return;
    const int at = place(), to = what == u"rules.move_up" ? at - 1 : at + 1;
    if (what == u"rules.duplicate")
        begin(Edit(Edit::New, at + 1, -1, rules_json::addedRule(*rules_, at)), what);
    else if (what == u"rules.edit_text" || what == kSelection || what == kTriggers ||
             what == kConditions)
        begin(Edit(Edit::Replace, at, -1, rules_->definitions[at]), what);
    else if (what == u"rules.remove")
        begin(Edit(Edit::Remove, at), what);
    else if ((what == u"rules.move_up" || what == u"rules.move_down") && to >= 0 &&
             to < rules_->definitions.size())
        begin(Edit(Edit::Move, at, to), what);
}

void RulesSetupModel::begin(const rules_json::Edit &edit, const QString &what) {
    const auto now = phase();
    if (trying_ || (now != Phase::Before && now != Phase::Live))
        return;
    draft_.reset(new Draft{*rules_, edit, now, what});
    if (what.isEmpty() && edit.rule) {
        draft_->amounts = true;
        for (const auto &change : std::as_const(edit.rule->changes))
            draft_->entries << Draft::Entry{change};
        draft_->amend(locale_);
    }
    saveId_.clear();
    dropTrial();
    tell();
}

bool RulesSetupModel::amending() {
    if (!draft_ || !draft_->edit.rule || trying_ || saving() || !ready())
        return false;
    if (readyNow())
        return true;
    lapse();
    return false;
}

void RulesSetupModel::chooseAction(bool time) {
    const QString unit = time ? "milliseconds" : "micro_points";
    if (!amending() || !draft_->amounts || draft_->hasList() ||
        (!draft_->entries.isEmpty() && draft_->entries.first().change.unit == unit))
        return;
    // "action/1" as the server spells a reference. The server gives the version and the target.
    draft_->entries = {Draft::Entry{{"616374696f6e2f31", {}, unit, {}, {}}, QString("")}};
    draft_->amend(locale_);
    forget();
}

bool RulesSetupModel::changesList(int index) {
    return amending() && draft_->listOpen() && index >= 0 && index < draft_->entries.size();
}

void RulesSetupModel::listChanged(const QString &id, int from, int to, int editable) {
    draft_->list = {id, from, to, editable};
    draft_->amend(locale_);
    forget();
}

void RulesSetupModel::appendAction(bool time) {
    if (!changesList(0))
        return;
    // As the first action: the server gives the version and the target.
    const auto ref = rules_json::newAction(draft_->base.definitions[draft_->edit.index]);
    draft_->entries << Draft::Entry{{ref, {}, time ? "milliseconds" : "micro_points", {}, {}},
                                    QString("")};
    const int last = int(draft_->entries.size());
    listChanged(time ? "rules.append_time" : "rules.append_points", 0, last, last - 1);
}

void RulesSetupModel::switchUnit(int index) {
    if (!changesList(index))
        return;
    auto &entry = draft_->entries[index];
    const bool time = entry.change.unit != u"milliseconds"; // from now on
    // The old amount and target mean nothing in the other unit.
    entry = {{entry.change.ref, {}, time ? "milliseconds" : "micro_points", {}, {}}, QString("")};
    listChanged(time ? "rules.to_time" : "rules.to_points", index + 1, index + 1, index);
}

void RulesSetupModel::removeAction(int index) {
    if (!changesList(index))
        return;
    draft_->entries.removeAt(index);
    listChanged("rules.remove_action", index + 1, 0, -1);
}

void RulesSetupModel::moveAction(int index, int by) {
    if ((by != -1 && by != 1) || !changesList(index) || index + by < 0 ||
        index + by >= draft_->entries.size())
        return;
    draft_->entries.move(index, index + by);
    listChanged(by < 0 ? "rules.move_up" : "rules.move_down", index + 1, index + by + 1, -1);
}

bool RulesSetupModel::changesTrigger(int index) {
    return amending() && draft_->hasTriggers() && draft_->isOpen() && index >= 0 &&
           index < draft_->edit.rule->triggers.size();
}

void RulesSetupModel::triggersChanged(const QJsonArray &triggers, const QString &id, int from,
                                      int to) {
    auto &rule = *draft_->edit.rule;
    const auto name = [&rule](int number) {
        return number ? rule.triggers[number - 1].nameId : QString();
    };
    const auto fromId = name(from);
    rule = rules_json::withTriggers(rule, triggers);
    draft_->list = {id, from, to, -1, fromId, name(to)};
    forget();
}

void RulesSetupModel::appendTrigger(const QString &kind) {
    if (!changesTrigger(0) || !isChoice({}, kind))
        return;
    auto all = draft_->edit.rule->wire[kTriggerList].toArray();
    all << QJsonObject{{"kind", kind}, {"condition", QJsonArray()}};
    triggersChanged(all, "rules.append_trigger", 0, int(all.size()));
}

void RulesSetupModel::changeTrigger(int index, const QString &kind) {
    if (!changesTrigger(index) || !isChoice(draft_->edit.rule->triggers[index], kind))
        return;
    auto all = draft_->edit.rule->wire[kTriggerList].toArray();
    auto one = all[index].toObject();
    one["kind"] = kind;
    all[index] = one;
    triggersChanged(all, "rules.change_trigger", index + 1, index + 1);
}

void RulesSetupModel::removeTrigger(int index) {
    if (!changesTrigger(index) || draft_->edit.rule->triggers.size() == 1)
        return;
    auto all = draft_->edit.rule->wire[kTriggerList].toArray();
    all.removeAt(index);
    triggersChanged(all, "rules.remove_trigger", index + 1, 0);
}

void RulesSetupModel::moveTrigger(int index, int by) {
    if ((by != -1 && by != 1) || !changesTrigger(index) || index + by < 0 ||
        index + by >= draft_->edit.rule->triggers.size())
        return;
    auto all = draft_->edit.rule->wire[kTriggerList].toArray();
    const auto one = all.takeAt(index);
    all.insert(index + by, one);
    triggersChanged(all, by < 0 ? "rules.move_up" : "rules.move_down", index + 1, index + by + 1);
}

void RulesSetupModel::startCondition(int tree, int node, const QString &operation) {
    const bool add = operation == u"rules.add_condition";
    const bool remove = operation == u"rules.remove_condition";
    const bool arrange = operation == u"rules.arrange";
    if (!amending() || !draft_->hasConditions() || draft_->condition ||
        (!add && !remove && !arrange && operation != u"rules.change_condition"))
        return;
    auto &rule = *draft_->edit.rule; // still as it was
    draft_->condition = remove    ? rules_json::removalAt(rule, tree, node)
                        : arrange ? rules_json::arrangementAt(rule, tree, node)
                                  : rules_json::conditionAt(rule, tree, node, add, askZone_());
    if (!draft_->condition)
        return;
    if (remove) // which is complete at once
        rule = rules_json::withCondition(rule, *draft_->condition).value_or(rule);
    forget();
}

void RulesSetupModel::editCondition(const QString &entry, const QString &value) {
    if (!amending() || !draft_->condition || draft_->condition->isFinal())
        return;
    const auto &base = draft_->base.definitions[draft_->edit.index];
    const auto currency = guided_ ? guided_->status().value("currency").toString() : QString();
    const auto one = rules_json::edited(base, *draft_->condition, entry, value, locale_, currency);
    if (!one || one == draft_->condition)
        return;
    draft_->condition = one;
    draft_->edit.rule = rules_json::withCondition(base, *one).value_or(base);
    forget();
}

void RulesSetupModel::editAmount(int index, const QString &text) {
    if (!amending() || index < 0 || index >= draft_->entries.size() ||
        (!draft_->list.id.isEmpty() && index != draft_->list.editable))
        return;
    draft_->entries[index].typed = text;
    draft_->entries[index].problem.clear();
    draft_->amend(locale_);
    forget();
}

void RulesSetupModel::editText(int index, const QString &text) {
    if (!amending() || !draft_->hasTexts() || (index != 0 && index != 1))
        return;
    auto &rule = *draft_->edit.rule;
    (index ? rule.description : rule.name) = text;
    rule.wire[index ? "description" : "name"] = text;
    draft_->problems[index].clear();
    forget();
}

void RulesSetupModel::editPriority(const QString &text) {
    if (!amending() || !draft_->selects())
        return;
    draft_->edit.rule->priority = text;
    draft_->edit.rule->wire["priority"] = text;
    draft_->problems[0].clear();
    forget();
}

void RulesSetupModel::choose(const QString &member, const QJsonValue &value) {
    auto &edit = draft_->edit;
    if (edit.rule->wire[member] == value)
        return;
    edit.rule->wire[member] = value;
    edit.rule = rules_json::proposed(draft_->base, edit).definitions[edit.index];
    forget();
}

void RulesSetupModel::chooseGroup(int choice) {
    if (!amending() || !draft_->selects() || choice < 0)
        return;
    const auto &all = draft_->base.definitions;
    const int groups = std::ranges::max(all, {}, &rules_json::Rule::group).group;
    if (choice <= groups)
        choose(kGroup, choice
                           ? std::ranges::find(all, choice, &rules_json::Rule::group)->wire[kGroup]
                           : QJsonValue());
    else if (choice == groups + 1)
        choose(kGroup, rules_json::newGroup(draft_->base));
}

void RulesSetupModel::exclude(int index, bool on) {
    if (!amending() || !draft_->selects() || index < 0 || index == draft_->edit.index ||
        index >= draft_->base.definitions.size() ||
        draft_->edit.rule->excludes.contains(index) == on)
        return;
    // The others stay as they are, also one that stands twice.
    const QJsonValue ref = draft_->base.definitions[index].ref;
    QJsonArray excluded;
    for (const QJsonValue one : draft_->edit.rule->wire[kExcluded].toArray())
        if (one != ref)
            excluded << one;
    if (on)
        excluded << ref;
    choose(kExcluded, excluded);
}

void RulesSetupModel::forget() {
    if (draft_)
        draft_->refused.reset();
    // Unconfirmed is only the change that was sent, also when the owner comes back to it.
    if (draft_ && draft_->unsure && draft_->sentEdit == draft_->edit)
        saveId_ = kUnsure;
    else if (saveId_ == kUnsure)
        saveId_.clear();
    trial_.reset();
    trialId_.clear();
    tell();
}

void RulesSetupModel::discard() {
    if (!draft_ || trying_ || saving())
        return;
    draft_.reset();
    saveId_.clear();
    dropTrial();
    tell();
}

void RulesSetupModel::edit(const QString &bits) {
    if (!rules_ || trying_ || saving())
        return;
    if (draft_ && !readyNow())
        return ready() ? lapse() : void();
    if (!draft_)
        saveId_.clear();
    bits_ = bits;
    forget();
}

void RulesSetupModel::submit() {
    if (!rules_ || trying_ || saving())
        return;
    if (!fresh())
        return update();
    if (draft_ && !readyNow())
        return ready() ? lapse() : void();
    if (draft_ && draft_->isOpen())
        return; // what to change is still to be chosen
    trial_.reset();
    if (draft_)
        draft_->refused.reset();
    const bool right = !draft_ || draft_->amend(locale_, true);
    rules_json::Request request;
    if (!guided::validBits(bits_))
        request.problem = "guided.bad_bits";
    else if (draft_ && right)
        request = rules_json::switchRequest(draft_->base, draft_->edit, bits_,
                                            login_->authorizationValue(), transport_->host(),
                                            draft_->phase == Phase::Live);
    trying_ = right && request.problem.isEmpty();
    if (trying_)
        saveId_.clear();
    trialId_ = trying_ ? "guided.running" : request.problem;
    const auto generation = ++tryGeneration_;
    const QPointer self(this);
    tell();
    if (!self || generation != tryGeneration_ || !trying_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    // What says that the event has not started or runs can be too old by now.
    if (draft_ && !readyNow()) {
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
    auto [trial, problem] = draft_
                                ? rules_json::trySwitched(*reply, draft_->base, draft_->edit, bits_)
                                : rules_json::tryOut(*reply, *rules_, bits_);
    if (draft_ && !denied && problem != kConflict && !readyNow()) {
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

bool RulesSetupModel::canSave() const {
    // Only a change that was accepted has a revision to start from.
    return trial_ && !trial_->revision.isEmpty() && !saving() && ready();
}

QString RulesSetupModel::saveId() const {
    // The settings that the trial named follow from all that the save would store (§6.2). They say
    // nothing of a change that was edited since.
    if (draft_ && draft_->unsure && fresh() && draft_->sentEdit == draft_->edit &&
        rules_->configuration == draft_->sent->configuration)
        return kInForce;
    if (saveId_ != kSaveConflict || !draft_)
        return saveId_;
    return draft_->phase == Phase::Live ? kLiveConflict
           : started_ && !live()        ? QString() // no more retry
                                        : saveId_;
}

void RulesSetupModel::save() {
    if (rules_ && !fresh())
        return update();
    if (!canSave())
        return;
    if (!readyNow())
        return lapse();
    const bool again = draft_->sent && draft_->sent->revision == trial_->revision &&
                       draft_->sentEdit == draft_->edit;
    const auto operation =
        again ? draft_->operation : QString::fromLatin1(QUuid::createUuid().toRfc4122().toHex());
    const auto [body, problem] = rules_json::saveRequest(
        draft_->base, draft_->edit, *trial_, operation, login_->authorizationValue(),
        transport_->host(), draft_->phase == Phase::Live);
    saveId_ = problem.isEmpty() ? kSaving : problem;
    draft_->out = false;
    if (!saving())
        return tell();
    // It overtakes a read that is out, whose answer could be from before it.
    ++generation_;
    const auto generation = ++saveGeneration_;
    const QPointer self(this);
    if (std::exchange(pending_, false))
        transport_->cancelRules();
    if (self && generation == saveGeneration_)
        update(true);
    if (!self || generation != saveGeneration_)
        return;
    const auto authorization = login_->authorizationValue();
    if (authorization.isEmpty())
        return login_->invalidateSession();
    // The event can have started or ended by now, or what the trial was accepted with is too old.
    if (!trial_ || !readyNow()) {
        saveId_.clear();
        return lapse();
    }
    // Only now, since until here it could end without a request. The answer can come at once.
    draft_->operation = operation;
    draft_->sent = *trial_;
    draft_->sentEdit = draft_->edit;
    draft_->unsure &= again;
    draft_->out = true;
    transport_->saveDraft(authorization, body, [self, generation](TransportResult result) {
        if (self && self->saveGeneration_ == generation && self->saving())
            self->completeSave(result);
    });
}

void RulesSetupModel::completeSave(const TransportResult &result) {
    if (trySession_ != login_->session())
        return; // about to be dropped
    const auto *reply = std::get_if<HttpReply>(&result);
    if (!reply || reply->status == 0) {
        saveId_ = kUnsure;
        draft_->unsure = true;
        return connection_->transportLost();
    }
    if (reply->status == 401 && login_->denied(trySession_))
        return;
    auto [refused, problem] =
        rules_json::trySaved(*reply, draft_->base, draft_->edit, *draft_->sent);
    dropTrial();
    saveId_ = problem;
    draft_->refused = std::move(refused);
    draft_->unsure |= problem == kUnsure;
    nextPoll_ = now_();
    const bool denied = reply->status == 403;
    // Only a new read tells what is in force, unless the answer says that nothing changed.
    if (denied || QStringList{kSaved, kSaveConflict, kUnsure}.contains(problem)) {
        rules_.reset();
        status_ = denied ? std::exchange(saveId_, {}) : "time.loading";
    }
    if (denied)
        nextPoll_ += 1s;
    if (problem == kSaved) {
        saved_ = draft_->sent->configuration;
        if (draft_->edit.kind == rules_json::Edit::New)
            selected_ = draft_->edit.rule->ref;
        draft_.reset();
    }
    update(true);
}

} // namespace subathon::desktop
