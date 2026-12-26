// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/login_model.hpp"

#include <QLocale>
#include <QVariantMap>
#include <memory>

namespace subathon::desktop {

namespace rules_json {
struct Rules;
struct Trial;
} // namespace rules_json

class RulesSetupTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~RulesSetupTransport() = default;
    // One read and one trial at a time, which do not wait for each other.
    virtual void readRules(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelRules() = 0;
    virtual void tryRules(const QByteArray &authorization, const QString &bits,
                          Completion completion) = 0;
    virtual void cancelTry() = 0;
};

// The rules in force (http-api-setup-rules-v1), only to be shown. They are read once a second, but
// only while their page is open, since every read is work for the server's one writer. The owner
// can try them with a number of Bits (#418): each trial is sent once, and its outcome goes with the
// rules it was made with. Detach before replacing a borrowed session or port.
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
    // applied and for a time limitedId) unless none were selected, and ties (lists of indices).
    Q_PROPERTY(QVariantMap trial READ trial NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    RulesSetupModel(Clock &wake, std::function<Time()> now);
    ~RulesSetupModel() override;
    void setLanguageModel(LanguageModel &language);
    void bind(ConnectionModel &connection, LoginModel &login, RulesSetupTransport &transport);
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

    // The page was opened: reads at once and then every second. Nothing if it is open already.
    Q_INVOKABLE void enter();
    // The page was left: ends the read that is out and forgets everything.
    Q_INVOKABLE void leave();
    Q_INVOKABLE void select(int index);
    // Not while a trial is out.
    Q_INVOKABLE void edit(const QString &bits);
    Q_INVOKABLE void submit();

  signals:
    void changed();
    void offeredChanged();

  private:
    bool available() const;
    bool fresh() const; // there are rules, and they are young enough to be shown
    int place() const;  // of the selected rule, or -1
    void sessionChanged();
    // Ends the requests and the wake, and forgets all but whether the page is offered and open.
    void clear();
    // Ends the trial and forgets what was said of it. With `changed` settings the page says so, if
    // there was a trial or it says so already.
    void dropTrial(bool changed = false);
    bool expire();     // drops the rules once they are too old, and says whether it did
    void beginTrial(); // drops it and what was typed
    void start();
    void update(bool news = false);
    void request();
    void complete(const TransportResult &result);
    void completeTry(const TransportResult &result);

    Clock &wake_;
    std::function<Time()> now_;
    QLocale locale_{QLocale::English};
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
};

} // namespace subathon::desktop
