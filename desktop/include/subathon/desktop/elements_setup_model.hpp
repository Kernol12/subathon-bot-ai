// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

namespace subathon::desktop {

// The server's state of the StreamElements token, as it reports it.
struct ElementsState {
    bool configured = false; // the server file has a channel ID
    qint64 revision = 0;
    QString token; // none, stored, unreadable or unknown
    bool enterable() const { return configured && token != u"unreadable"; }
};

// One operation at a time, completed on the owning event loop. The names are this port's own,
// so that one object can serve it beside the other ports.
struct ElementsSetupTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~ElementsSetupTransport() = default;
    // Reads the state, or stores a token when there is a `body`.
    virtual void requestElements(const QByteArray &authorization, const QByteArray &body,
                                 Completion completion) = 0;
    virtual void cancelElements() = 0;
};

// The StreamElements token (http-api-streamelements-setup-v1). It reads the server's state every
// second and sends a token only when the owner saves one, never a second time by itself. After an
// answer that proves nothing it keeps the revision that was sent, never the token, and every later
// read judges it.
class ElementsSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    // The state in words, or why there is none; empty until the first answer.
    Q_PROPERTY(QString stateId READ stateId NOTIFY changed)
    // What became of the last action, in the order to show it.
    Q_PROPERTY(QStringList messageIds READ messageIds NOTIFY changed)
    // In the present state a token can be entered; `ready`: and no command runs.
    Q_PROPERTY(bool enterable READ enterable NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    // The form is open. It closes by itself when the state it was opened for is gone.
    Q_PROPERTY(bool open READ open NOTIFY changed)
    // StreamElements named another channel than the one in force: the two IDs, the first one empty
    // when it is unknown, and the owner decides. The second one is also shown while it is saved
    // and beside the proof that it was.
    Q_PROPERTY(bool asking READ asking NOTIFY changed)
    Q_PROPERTY(QString currentId READ currentId NOTIFY changed)
    Q_PROPERTY(QString channelId READ channelId NOTIFY changed)
    // The question for the password is open, and what became of the last one.
    Q_PROPERTY(bool confirming READ confirming NOTIFY changed)
    Q_PROPERTY(QString confirmId READ confirmId NOTIFY changed)

  public:
    using Time = std::chrono::milliseconds;
    ElementsSetupModel(Clock &wake, std::function<Time()> now);
    ~ElementsSetupModel() override;
    void bind(ConnectionModel &connection, LoginModel &login, ElementsSetupTransport &transport);
    void detach();
    bool offered() const { return offered_; }
    QString stateId() const;
    QStringList messageIds() const;
    bool enterable() const { return known() && state_->enterable(); }
    bool ready() const { return enterable() && !busy_; }
    bool open() const { return open_; }
    bool asking() const { return false; }
    QString currentId() const { return {}; }
    QString channelId() const { return {}; }
    bool confirming() const { return confirm_ == Confirm::Open || confirm_ == Confirm::Sent; }
    QString confirmId() const { return confirming() ? confirmId_ : QString(); }

    // Opens the form, or first the question for the password when the sign-in is too old for it.
    Q_INVOKABLE void enter();
    // Cancel, and leaving the page: closes the form and drops what is settled, but not while a
    // command runs. Its result waits for the next visit.
    Q_INVOKABLE void dismiss();
    // Answers the open question once. The form opens after an accepted password.
    Q_INVOKABLE void confirm(QString password);
    // Sends the token of the open form once, or says that it cannot be used.
    Q_INVOKABLE void save(QString token);
    // Answers the question for the channel with yes. dismiss() is the no.
    Q_INVOKABLE void useChannel() {}

  signals:
    void changed();

  private:
    // The question for the password. Wanted: it opens with the first state that allows an entry.
    // Sent: the answer is out. Passed: the form opens with the first state that is ready.
    enum class Confirm { None, Wanted, Open, Sent, Passed };

    void sessionChanged();
    void renewed();
    void begin();
    void cancel();
    void forget();
    void update();
    void request(const QByteArray &body);
    void complete(bool command, const HttpReply *reply);
    void settle(const HttpReply &reply);
    void acceptRead(const HttpReply &reply);
    // While a command runs, the last state stays, marked as running; otherwise for 3,001 ms.
    bool known() const { return state_ && (busy_ || now_() < expires_); }

    Clock &wake_;
    std::function<Time()> now_;
    ConnectionModel *connection_ = nullptr;
    LoginModel *login_ = nullptr;
    ElementsSetupTransport *transport_ = nullptr;
    quint64 operation_ = 0; // a late answer carries an older one
    quint64 session_ = 0;   // the one the last request was sent with
    bool offered_ = false;
    bool active_ = false; // offered, and the server can be asked
    bool pending_ = false;
    bool busy_ = false; // from a command to the outcome of the read after it
    bool open_ = false;
    Confirm confirm_ = Confirm::None;
    QString confirmId_; // what became of the last answer to the question
    Time next_{};
    Time expires_{};
    std::optional<ElementsState> state_;
    QString status_;               // why there is no state
    std::optional<qint64> unsure_; // the revision sent, while no answer has settled the command
    qint64 revision_ = 0;          // of the open form, or of the stored token
    QStringList messages_;         // what is settled
};

} // namespace subathon::desktop
