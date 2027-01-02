// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QLocale>
#include <QPointer>
#include <QTimeZone>
#include <QVariantMap>
#include <memory>

namespace subathon::desktop {
class GuidedSetupModel;
class TimerViewModel;
class TimeSetupModel;

namespace rules_json {
struct Edit;
struct Rules;
struct Trial;
struct Trigger;
} // namespace rules_json

class RulesSetupTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~RulesSetupTransport() = default;
    // One read and one trial at a time, which do not wait for each other. A trial is of the rules
    // in force or, with the whole request in `body`, of one change of them.
    virtual void readRules(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelRules() = 0;
    virtual void tryRules(const QByteArray &authorization, const QString &bits,
                          Completion completion) = 0;
    virtual QByteArray host() const = 0; // as the field of a request names the server
    virtual void tryDraft(const QByteArray &authorization, const QByteArray &body,
                          Completion completion) = 0;
    virtual void cancelTry() = 0;
    // Saves one change, with the whole request in `body`. Never beside a read or a trial.
    virtual void saveDraft(const QByteArray &authorization, const QByteArray &body,
                           Completion completion) = 0;
    virtual void cancelSave() = 0;
};

// The rules in force (http-api-setup-rules-v1), only to be shown. They are read once a second, but
// only while their page is open, since every read is work for the server's one writer. The owner
// can try them with a number of Bits (#418): each trial is sent once, and its outcome goes with the
// rules it was made with. Before the first Start the owner can also try them with one rule switched
// on or off (#1826), with other amounts or with its first action (#1837), with one change of the
// list of its actions (#1891) or of its triggers (#1901), with one rule inserted, copied, renamed,
// described, removed or moved (#1838), or with another priority, group or other exclusions of one
// rule (#1839), and then save what was tried (#1827): each press sends one save, and only a new
// read tells what is in force then. That draft stays with the settings it was begun with and ends
// with the page or the session. Detach before replacing a borrowed session or port.
// #1911 adds one more such change: one condition of a rule, added or with other entries, or since
// #1912 removed.
// Since #1944 all of this is also there while the event runs, paused or not, if the server offers
// api.live-rules.v1 and a current read of the timer says that it does. The Start parts both: what
// was read, tried or typed before it never counts after it.
class RulesSetupModel final : public QObject {
    Q_OBJECT
    // With a signal of its own: the menu is built from it, also while a page is being entered.
    Q_PROPERTY(bool offered READ offered NOTIFY offeredChanged)
    // Why there are no rules to show, also when the server has none.
    Q_PROPERTY(QString statusId READ statusId NOTIFY changed)
    // Every rule in the order of the server, all of one read: name, description, enabled, priority,
    // group (from 1, or 0), excludes (indices into this list) and changes (nameId, amount, unitId).
    // The selected one also has when it applies: common (the lines of a condition, each with path,
    // person and parts, a part being an id, the owner's text or a value) and triggers (nameId,
    // condition).
    Q_PROPERTY(QVariantList rules READ rules NOTIFY changed)
    Q_PROPERTY(int selected READ selected NOTIFY changed) // an index, or -1
    Q_PROPERTY(bool canTry READ canTry NOTIFY changed)    // there are rules, or none are in use
    Q_PROPERTY(QString bits READ bits NOTIFY changed)     // as typed
    // Another number each time the input begins anew, also without what could be undone.
    Q_PROPERTY(int entry READ entry NOTIFY changed)
    Q_PROPERTY(bool trying READ trying NOTIFY changed)
    // What is said of the trial: a wrong input, that it runs, why it has no figures or no outcome,
    // or that the settings changed. Only the last one also stands while new rules load.
    Q_PROPERTY(QString trialId READ trialId NOTIFY changed)
    // The outcome, or empty: totals (as the setup's trial has them) unless there is a reason, rules
    // in the order of the list (nameId, blocker as an index or -1, changes with nameId, requested,
    // applied and for a time limitedId) unless none were selected, and ties (lists of indices). Of
    // a change that cannot be saved only refusal: nameId, rule (an index, or -1 for the whole
    // list), action and trigger (from 1, or 0), for a condition common (it is for all events), path
    // and entryId (what is wrong there, or empty) and, for a rule that this one may not exclude any
    // more, target (an index, for a removed rule its old one) and targetName. All indices are those
    // of the draft's names, if it has them.
    Q_PROPERTY(QVariantMap trial READ trial NOTIFY changed)
    // The event has started, and this server takes changes for it. Then why there can be none now,
    // a catalog ID, or empty.
    Q_PROPERTY(bool live READ live NOTIFY changed)
    Q_PROPERTY(QString waitId READ waitId NOTIFY changed)
    // A rule can be inserted, since the event is known not to have started or to run.
    Q_PROPERTY(bool canInsert READ canInsert NOTIFY changed)
    // And there is a selected one, which can be changed in every other way.
    Q_PROPERTY(bool canSwitch READ canSwitch NOTIFY changed)
    // The one changed rule that submit() tries, or empty: index, name, enabled (what it would be),
    // ready (it can be tried) and frozen (it can only be discarded, now that the settings changed
    // or the event started). With other amounts also amounts, one for each action (nameId, text as
    // typed or read, and after a try problemId), first (the rule had no action, so that amounts is
    // empty until chooseAction) and idle (the actions, from 1, that added nothing in the trial).
    // Unless first also list: open (the list of the actions can be changed now) and, once it was,
    // changeId (a catalog ID), from and to (the old and the new number of the action, from 1, or 0
    // for a new or a removed one) and editable (the index of the only amount to edit, or -1).
    // After beginChange changeId (its `what`) and names (of all rules with this change); for a move
    // also to (its new index), and if they can be edited texts, the name and the description
    // (nameId, text, and after a try problemId). The index of an added rule is the one it gets.
    // For "rules.edit_selection" priority (text, and after a try problemId), groups and others: the
    // choices of a group (nameId for none and for a new one, otherwise group, its number, with
    // index and name of its first rule) and every other rule (index, name), each with on. All but
    // on is that of the saved rules.
    // For "rules.edit_triggers" triggers: open (they can be changed now) and, once they were,
    // changeId, from and to as in list, with fromId and toId, the names of the trigger there;
    // items, one for each trigger now (nameId, condition, offered: this server receives it) with
    // choices, all other kinds it could be; and kinds, those of a new one. A kind has kind, nameId
    // and, if a condition stands in its way, the name of the first such field, fieldId.
    // For "rules.edit_conditions" conditions: open (one can begin now), trees, the condition for
    // all events and that of each trigger (nameId, add: a first one can begin, full, lines as above
    // with node, what can begin there, add, change and remove, and readonly), and form, empty until
    // one begins: changeId, tree (from 1, or 0 for all events), path, fields, comparisons and
    // values, the choices (word, on, and nameId or for a saved value that is none the text), count
    // (it is a number, the text as typed with problemId), texts, the inputs of a name, a person, an
    // arrival or a tip (word, nameId, text, problemId), empty, the choice of the empty text
    // (nameId, on), provider, that of a person (id or text), hintId, moment, the arrival in words
    // or, with momentId, as a number that the inputs cannot show, removed (the lines that go, at
    // their old places; then there are no choices), and done (it can be tried). The trees are the
    // saved ones until then. "rules.arrange" can begin at a line with arrange, which is then in
    // removed. It has ways, what can be done (word, nameId, path and kindId of the group that it
    // moves into, to, the new place) and limitId, why another way is not there, or instead of both
    // way, the chosen one.
    // And live: it is for the running event, and frozen also once that ended.
    Q_PROPERTY(QVariantMap draft READ draft NOTIFY changed)
    // The server accepted the draft as it is now, so that save() can send it.
    Q_PROPERTY(bool canSave READ canSave NOTIFY changed)
    // What is said of the save, a catalog ID, also without rules to show.
    Q_PROPERTY(QString saveId READ saveId NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    RulesSetupModel(Clock &wake, std::function<Time()> now,
                    std::function<QTimeZone()> zone = &QTimeZone::systemTimeZone);
    ~RulesSetupModel() override;
    void setLanguageModel(LanguageModel &language);
    // `time` and `guided` say whether the event has started. Without them no rule can be switched
    // before that, and without `timer` none after it.
    void bind(ConnectionModel &connection, LoginModel &login, RulesSetupTransport &transport,
              TimeSetupModel *time = nullptr, GuidedSetupModel *guided = nullptr,
              TimerViewModel *timer = nullptr);
    void detach();
    bool offered() const { return offered_; }
    QString statusId() const;
    QVariantList rules() const;
    int selected() const;
    bool canTry() const { return fresh(); }
    QString bits() const { return bits_; }
    int entry() const { return entry_; }
    bool trying() const { return trying_; }
    QString trialId() const;
    QVariantMap trial() const;
    bool live() const;
    QString waitId() const;
    bool canInsert() const;
    bool canSwitch() const;
    QVariantMap draft() const;
    bool canSave() const;
    QString saveId() const;

    // The page was opened: reads at once and then every second. Nothing if it is open already.
    Q_INVOKABLE void enter();
    // The page was left: ends the read that is out and forgets everything.
    Q_INVOKABLE void leave();
    Q_INVOKABLE void select(int index);
    // Not while a trial or a save is out.
    Q_INVOKABLE void edit(const QString &bits);
    Q_INVOKABLE void submit();
    // The first three begin the draft and the last ends it, not while either is out. The Bits stay
    // as they are. `what` is "rules.insert", "rules.duplicate", "rules.edit_text",
    // "rules.edit_selection", "rules.edit_triggers", "rules.edit_conditions", "rules.remove",
    // "rules.move_up" or "rules.move_down". A new rule comes after the selected one.
    Q_INVOKABLE void switchRule();
    Q_INVOKABLE void editAmounts();
    Q_INVOKABLE void beginChange(const QString &what);
    // What the first action changes, the text of an amount, and the name (0) or the description
    // (1). All need a draft that is ready.
    Q_INVOKABLE void chooseAction(bool time);
    Q_INVOKABLE void editAmount(int index, const QString &text);
    // Change the list of the actions, only once and while no amount is edited: a blank action at
    // the end, the other unit with a blank amount, or one place up (-1) or down (1).
    Q_INVOKABLE void appendAction(bool time);
    Q_INVOKABLE void switchUnit(int index);
    Q_INVOKABLE void removeAction(int index);
    Q_INVOKABLE void moveAction(int index, int by);
    // Change the triggers, only once: one of `kind` without a condition at the end, another kind
    // for the one at `index`, or one place up (-1) or down (1).
    Q_INVOKABLE void appendTrigger(const QString &kind);
    Q_INVOKABLE void changeTrigger(int index, const QString &kind);
    Q_INVOKABLE void removeTrigger(int index);
    Q_INVOKABLE void moveTrigger(int index, int by);
    // Begins the one change of a condition, "rules.add_condition", "rules.change_condition",
    // "rules.remove_condition" or "rules.arrange", at the `node` of a line of the trigger at
    // `tree`. -1 is the tree for all events and an empty one. A removal is complete with that.
    Q_INVOKABLE void startCondition(int tree, int node, const QString &operation);
    // Gives it another "field", "comparison", "value", the word of a choice or a number or name as
    // typed, "source_account" or "actor_id" of a person, "date" or "clock" of an arrival, in the
    // zone that the computer had at the start of the change, "amount" or "currency" of a tip, or
    // with "true" the "empty" text as value. Or arranges it, once: "arrange" with a word of `ways`.
    Q_INVOKABLE void editCondition(const QString &entry, const QString &value);
    Q_INVOKABLE void editText(int index, const QString &text);
    // The text of the priority, the group by its place in `groups`, and whether the rule at `index`
    // is excluded. All need a draft of these that is ready.
    Q_INVOKABLE void editPriority(const QString &text);
    Q_INVOKABLE void chooseGroup(int choice);
    Q_INVOKABLE void exclude(int index, bool on);
    Q_INVOKABLE void discard();
    // Nothing without canSave(). Once it is out, a Start does not end it, and of the later answers
    // only its own does.
    Q_INVOKABLE void save();

  signals:
    void changed();
    void offeredChanged();

  private:
    // Who can change what: nobody, the owner before the Start or while the event runs, or nobody
    // during it, because the timer is not known or because it is over.
    enum class Phase { Unknown, Before, Live, Waiting, Finished };
    bool available() const;
    bool offersLive() const;
    bool fresh() const;     // there are rules, and they are young enough to be shown
    int place() const;      // of the selected rule, or -1
    bool unstarted() const; // the server says so, as far as is known now
    // As far as is known now. The page shows what tell() recorded of it, and every action asks
    // again when it runs.
    Phase phase() const;
    bool ready() const;    // the draft can be tried, as the page was told
    bool readyNow() const; // and it still can
    // The way to tell the page of all but a format: records the phase first, since the page reads
    // everything during it. In another one than its own the trial of the draft ends first, and an
    // outcome from before does not come back.
    void tell();
    void startChanged();
    void cross(); // the event has started, on a server that takes changes for it
    void sessionChanged();
    // Ends the requests and the wake, and forgets all but whether the page is offered and open.
    // With `keep` the draft and what was typed stay until the same session is back.
    void clear(bool keep = false);
    // Ends the trial and forgets what was said of it. With `changed` settings the page says so, if
    // there was a trial or it says so already. That the server refused a draft as out of date stays
    // until the owner goes on.
    void dropTrial(bool changed = false);
    bool expire(); // drops the rules once they are too old, and says whether it did
    void begin(const rules_json::Edit &edit, const QString &what = {});
    bool amending();             // what the draft is about can be edited now
    bool changesList(int index); // the action there can be changed as part of the list
    void listChanged(const QString &id, int from, int to, int editable);
    bool changesTrigger(int index); // the same for the trigger there
    void triggersChanged(const QJsonArray &triggers, const QString &id, int from, int to);
    QVariantMap said(const rules_json::Trigger &trigger) const; // its nameId and condition
    // Gives the changed rule another value for one member of its group and exclusions.
    void choose(const QString &member, const QJsonValue &value);
    void forget();     // an edit: nothing is said of the last trial any more
    void lapse();      // an action finds that the draft is no longer ready: it needs a new trial
    void beginTrial(); // drops it, the draft with its save and what was typed
    bool saving() const;
    void endSave(); // nobody waits for its answer any more, so that its outcome is not known
    void start(bool keep = false);
    void update(bool news = false);
    void request();
    void complete(const TransportResult &result);
    void completeTry(const TransportResult &result);
    void completeSave(const TransportResult &result);

    Clock &wake_;
    std::function<Time()> now_;
    std::function<QTimeZone()> askZone_;
    const QLocale &reading() const { return format_ ? *format_ : locale_; }
    QLocale locale_{QLocale::English}; // of the inputs
    std::optional<QLocale> format_;    // instead of it for what is only read
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    RulesSetupTransport *transport_ = nullptr;
    quint64 generation_ = 0;
    quint64 session_ = 0; // the one the last read was sent with
    bool offered_ = false, connected_ = false, open_ = false, pending_ = false;
    Time nextPoll_{0}, expires_{0};
    QString status_, selected_; // the selected rule by its reference, which never leaves the model
    std::unique_ptr<rules_json::Rules> rules_;

    quint64 tryGeneration_ = 0; // apart from the reads, which go on during a trial
    quint64 trySession_ = 0;    // the present one; a trial ends with it
    int entry_ = 0;
    bool trying_ = false;
    QString bits_, trialId_;
    std::unique_ptr<rules_json::Trial> trial_;

    QPointer<TimeSetupModel> time_;
    QPointer<GuidedSetupModel> guided_;
    QPointer<TimerViewModel> timer_;
    bool started_ = false, crossed_ = false; // seen once, it stays so for the session
    Phase told_ = Phase::Unknown;            // phase() when the page was last told
    struct Draft; // the settings it was begun with, the change, what is typed and its save
    std::unique_ptr<Draft> draft_;
    quint64 saveGeneration_ = 0;
    QString saveId_, saved_; // the latter: the settings that the confirmed save made
};

} // namespace subathon::desktop
