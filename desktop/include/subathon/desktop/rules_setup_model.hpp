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
}

class RulesSetupTransport {
  public:
    using Completion = std::function<void(TransportResult)>;
    virtual ~RulesSetupTransport() = default;
    // One read at a time.
    virtual void readRules(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelRules() = 0;
};

// The rules in force (http-api-setup-rules-v1), only to be shown. They are read once a second, but
// only while their page is open, since every read is work for the server's one writer. Detach
// before replacing a borrowed session or port.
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

    // The page was opened: reads at once and then every second. Nothing if it is open already.
    Q_INVOKABLE void enter();
    // The page was left: ends the read that is out and forgets everything.
    Q_INVOKABLE void leave();
    Q_INVOKABLE void select(int index);

  signals:
    void changed();
    void offeredChanged();

  private:
    bool available() const;
    bool fresh() const; // there are rules, and they are young enough to be shown
    int place() const;  // of the selected rule, or -1
    void sessionChanged();
    // Ends the read and the wake, and forgets all but whether the page is offered and open.
    void clear();
    void start();
    void update(bool news = false);
    void request();
    void complete(const TransportResult &result);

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
};

} // namespace subathon::desktop
