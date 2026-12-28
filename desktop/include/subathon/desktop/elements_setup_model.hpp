// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/login_model.hpp"

namespace subathon::desktop {

// The server's state of the StreamElements token, as it reports it.
struct ElementsState {
    bool configured = false; // the server has a channel ID
    qint64 revision = 0;     // 0 without one
    QString token;           // none, stored, unreadable or unknown
    bool enterable() const { return token != u"unreadable"; }
};

// One operation at a time, completed on the owning event loop. The names are this port's own,
// so that one object can serve it beside the other ports.
struct ElementsSetupTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~ElementsSetupTransport() = default;
    // Reads the state, or sends the command `body` for the check of a token when there is one.
    virtual void requestElements(const QByteArray &authorization, const QByteArray &body,
                                 Completion completion) = 0;
    virtual void cancelElements() = 0;
};

// The StreamElements token (http-api-streamelements-setup-v1). It reads the server's state every
// second. When the owner saves a token, the server first asks StreamElements for its channel, and
// then the token is sent once more with that channel to be saved. Another channel than the one in
// force needs the owner's yes. The token is kept only for this one attempt and wiped at its every
// end, and only the owner begins another. After a save whose answer proves nothing it keeps the
// revision that was sent, and every later read judges it.
class ElementsSetupModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool offered READ offered NOTIFY changed)
    // The state in words, or why there is none; empty until the first answer.
    Q_PROPERTY(QString stateId READ stateId NOTIFY changed)
    // What became of the last action, in the order to show it.
    Q_PROPERTY(QStringList messageIds READ messageIds NOTIFY changed)
    // In the present state a token can be entered; `ready`: and no check or save runs.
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
    bool asking() const { return step_ == Step::Ask && !busy_; }
    QString currentId() const { return asking() ? current_ : QString(); }
    QString channelId() const { return busy_ || asking() || known() ? channel_ : QString(); }
    bool confirming() const { return confirm_ == Confirm::Open || confirm_ == Confirm::Sent; }
    QString confirmId() const { return confirming() ? confirmId_ : QString(); }

    // Opens the form, or first the question for the password when the sign-in is too old for it.
    Q_INVOKABLE void enter();
    // Cancel, and leaving the page: closes the form, ends a check, answers its question with no,
    // and drops what is settled. What a running command still brings waits for the next visit.
    Q_INVOKABLE void dismiss();
    // Answers the open question once. The form opens after an accepted password.
    Q_INVOKABLE void confirm(QString password);
    // Has the token of the open form checked and saved, or says that it cannot be used.
    Q_INVOKABLE void save(QString token);
    // Answers the question for the channel with yes. dismiss() is the no.
    Q_INVOKABLE void useChannel();

  signals:
    void changed();

  private:
    // The question for the password. Wanted: it opens with the first state that allows an entry.
    // Sent: the answer is out. Passed: the form opens with the first state that is ready.
    enum class Confirm { None, Wanted, Open, Sent, Passed };
    // An attempt: the token is checked, the owner is asked for its channel, the token is saved
    // with it. Cancel: the server is told to end a check that was given up.
    enum class Step { None, Check, Ask, Save, Cancel };
    // Bytes that are wiped and never copied.
    struct Secret {
        Secret() = default;
        ~Secret() { wipe(); }
        Q_DISABLE_COPY_MOVE(Secret)
        void wipe() {
            bytes.fill('\0');
            bytes.clear();
        }
        QByteArray bytes;
    };

    void sessionChanged();
    void renewed();
    void begin();
    void cancel();
    void forget();
    void start(Step step);
    void stop();
    void giveUp();
    void end();
    QByteArray command() const;
    void update();
    void request(const QByteArray &body);
    void complete(bool command, const HttpReply *reply);
    void settle(const HttpReply &reply);
    void acceptRead(const HttpReply &reply);
    // While a command runs, the last state stays, marked as running; otherwise for 3,001 ms.
    bool known() const { return state_ && (busy_ || now_() < expires_); }
    // The step has a limit, and it is not yet over.
    bool limited() const { return !stopped_ && step_ != Step::None && step_ != Step::Cancel; }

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
    bool busy_ = false; // from a command to the outcome of the read after the last one
    bool open_ = false;
    Confirm confirm_ = Confirm::None;
    QString confirmId_; // what became of the last answer to the question
    Time next_{};
    Time expires_{};
    std::optional<ElementsState> state_;
    QString status_;               // why there is no state
    std::optional<qint64> unsure_; // the revision sent, while no answer has settled the save
    qint64 revision_ = 0;          // of the open form, the accepted check or the stored token
    QStringList messages_;         // what is settled
    Step step_ = Step::None;
    bool stopped_ = false; // Only the answer that is out still counts.
    bool first_ = false;   // The next read says whether there is still no channel to replace.
    Secret token_;
    Secret digest_;     // of the token, until the attempt ends: no handle may be the token itself
    QByteArray handle_; // of the check that has begun
    QString channel_;   // the one that StreamElements named, kept after its save
    QString current_;   // the one in force then
    Time deadline_{};   // of the step
};

} // namespace subathon::desktop
