// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

#include <QUrl>

namespace subathon::desktop {

// The link of the broadcaster in the words of the contract; empty for null.
struct TwitchLink {
    QString state, reason, login;
};
// What the server reports about the Twitch application, the link and the last command of the setup.
// An attempt at the link is checked when it is read, but not kept.
struct TwitchState {
    qint64 revision = 0;
    QString application; // none, checking, ready, unreadable or unknown
    QString callback;    // the return address; empty when the server file has none
    QString command;     // application, start or complete; empty before the first one
    bool running = false;
    QString refusal; // of a command that is done; empty after a success
    TwitchLink link;
    bool enterable() const {
        return !callback.isEmpty() && (application == u"none" || application == u"ready");
    }
};

enum class TwitchRequest { Read, Application, Start, Complete };

// One operation at a time, completed on the owning event loop. The names are this port's own,
// so that one object can serve it beside the other ports.
struct TwitchSetupTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~TwitchSetupTransport() = default;
    // Reads the state, which takes no `body`, or sends one of the three commands.
    virtual void requestTwitch(TwitchRequest kind, const QByteArray &authorization,
                               const QByteArray &body, Completion completion) = 0;
    virtual void cancelTwitch() = 0;
};

// Shows Twitch's address of an attempt outside of the program; false when that fails.
struct TwitchBrowser {
    virtual ~TwitchBrowser() = default;
    virtual bool open(const QUrl &address) = 0;
};

// The Twitch application (http-api-twitch-setup-v1). It reads the server's state every second and
// sends an ID and a secret only when the owner saves them, never a second time by itself. The
// answer only says that the command was accepted; its result comes with a later read. Until then
// the model keeps the revision of the command, never the ID or the secret.
class TwitchSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    // The state in words, or why there is none; empty until the first answer.
    Q_PROPERTY(QString stateId READ stateId NOTIFY changed)
    // The link in words, the reason if there is one and the stored login; empty with `callback`.
    Q_PROPERTY(QString linkId READ linkId NOTIFY changed)
    Q_PROPERTY(QString reasonId READ reasonId NOTIFY changed)
    Q_PROPERTY(QString linkLogin READ linkLogin NOTIFY changed)
    // What became of the last action, in the order to show it, without repeating the state.
    Q_PROPERTY(QStringList messageIds READ messageIds NOTIFY changed)
    // The exact return address, while there is a state that has one.
    Q_PROPERTY(QString callback READ callback NOTIFY changed)
    // It is current, and no own command can be changing it.
    Q_PROPERTY(bool copyable READ copyable NOTIFY changed)
    // In the present state an application can be entered; `ready`: and no command runs.
    Q_PROPERTY(bool enterable READ enterable NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    // The form is open. It closes by itself when the state it was opened for is gone.
    Q_PROPERTY(bool open READ open NOTIFY changed)
    // An entry replaces an application: the one of the open form, otherwise the present one.
    Q_PROPERTY(bool replaces READ replaces NOTIFY changed)
    // The attempt at the link in words; empty without one and without a return address.
    Q_PROPERTY(QString attemptId READ attemptId NOTIFY changed)
    // Twitch's address is here and current, and no own command can be using it up.
    Q_PROPERTY(bool attemptUsable READ attemptUsable NOTIFY changed)
    // The last press could not open it.
    Q_PROPERTY(bool browserFailed READ browserFailed NOTIFY changed)
    // There is an application to link with, and no form or question in the way.
    Q_PROPERTY(bool linkable READ linkable NOTIFY changed)
    // The other two editors: the form for the pasted address, and the question about the account.
    Q_PROPERTY(bool pasting READ pasting NOTIFY changed)
    Q_PROPERTY(bool asking READ asking NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    TwitchSetupModel(Clock &wake, std::function<Time()> now);
    ~TwitchSetupModel() override;
    // Without a `browser` opening always fails.
    void bind(ConnectionModel &connection, LoginModel &login, TwitchSetupTransport &transport,
              TwitchBrowser *browser = nullptr);
    void detach();
    bool offered() const { return offered_; }
    QString stateId() const;
    QString linkId() const;
    QString reasonId() const;
    QString linkLogin() const { return callback().isEmpty() ? QString() : state_->link.login; }
    QStringList messageIds() const;
    QString callback() const { return known() ? state_->callback : QString(); }
    bool copyable() const { return !busy_ && !callback().isEmpty(); }
    bool enterable() const { return known() && state_->enterable(); }
    bool ready() const { return enterable() && !running(); }
    bool open() const { return form_.has_value(); }
    bool replaces() const;
    QString attemptId() const;
    bool attemptUsable() const;
    bool browserFailed() const;
    bool linkable() const;
    bool pasting() const;
    bool asking() const;

    // Opens the form, or says that the sign-in is too old for it.
    Q_INVOKABLE void enter();
    // Cancel, and leaving the page: closes the form and drops what is settled, but not while a
    // command runs. Its result waits for the next visit.
    Q_INVOKABLE void dismiss();
    // Sends the ID and the secret of the open form once, or says that they cannot be used.
    Q_INVOKABLE void save(QString id, QString secret);
    // Starts an attempt at the link. An account that is linked already stays.
    Q_INVOKABLE void start();
    // Opens the form for the address that the browser shows after the approval.
    Q_INVOKABLE void paste();
    // Sends this address once, or says that it cannot be used.
    Q_INVOKABLE void finish(QString address);
    // Yes to the open question: starts an attempt that may replace the linked account.
    Q_INVOKABLE void replaceAccount();
    Q_INVOKABLE void openAttempt();
    // Twitch's address for Copy, empty while it is not usable. No property holds it.
    Q_INVOKABLE QString attemptAddress() const;

  signals:
    void changed();

  private:
    // The own command until its result is known. Only an accepted one can be recognised in a read,
    // by its revision and kind; once another took its place, it never can again.
    struct Command {
        enum class Phase { Unconfirmed, Accepted, Superseded };
        qint64 revision; // the one sent, or the accepted one
        Phase phase = Phase::Unconfirmed;
    };

    void sessionChanged();
    void cancel();
    void forget();
    void update();
    void request(const QByteArray &body);
    void complete(bool command, HttpReply *reply);
    void settle(const HttpReply &reply);
    void acceptRead(HttpReply &reply);
    void checkForm();
    void checkCommand();
    // While the own request is out, the last state stays, marked as running; otherwise for
    // 3,001 ms.
    bool known() const { return state_ && (busy_ || now_() < expires_); }
    bool running() const { return busy_ || (state_ && state_->running); }

    Clock &wake_;
    std::function<Time()> now_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    TwitchSetupTransport *transport_ = nullptr;
    quint64 operation_ = 0; // a late answer carries an older one
    bool offered_ = false;
    bool active_ = false; // offered, and the server can be asked
    bool pending_ = false;
    bool busy_ = false;            // from a command to the outcome of the read after it
    std::optional<Time> signedIn_; // when this session was first seen
    Time next_{};
    Time expires_{};
    std::optional<TwitchState> state_;
    QString status_;                  // why there is no state
    std::optional<TwitchState> form_; // what the open form was opened for
    std::optional<Command> command_;
    qint64 checked_ = 0;   // the revision that "checked" speaks of
    QStringList messages_; // what is settled
};

} // namespace subathon::desktop
