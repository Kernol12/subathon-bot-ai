// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/connection_model.hpp"

namespace subathon::desktop {

// Memory only. The sole consumer of the token is a native protected request.
class SessionToken final {
  public:
    SessionToken() = default;
    ~SessionToken();
    SessionToken(const SessionToken &) = delete;
    SessionToken &operator=(const SessionToken &) = delete;

    void clear();
    void set(QByteArray token);
    void swap(SessionToken &other) { token_.swap(other.token_); }
    bool isEmpty() const { return token_.isEmpty(); }
    QByteArray authorizationValue() const;

  private:
    QByteArray token_;
};

// Ends the session on the server. One operation at a time; the names are this port's own, so that
// one object can serve it beside the other ports.
struct SignOutTransport {
    using Completion = std::function<void(TransportResult)>;
    virtual ~SignOutTransport() = default;
    virtual void endSession(const QByteArray &authorization, Completion completion) = 0;
    virtual void cancelEndSession() = 0;
};

class LoginModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY changed)
    Q_PROPERTY(bool canSignIn READ canSignIn NOTIFY changed)
    Q_PROPERTY(QString labelId READ labelId NOTIFY changed)
    Q_PROPERTY(bool twitchUnavailable READ twitchUnavailable NOTIFY changed)
    // What a sign-out that has not ended the session has to say, or empty.
    Q_PROPERTY(QString signOutId READ signOutId NOTIFY changed)
    // False only while a connected server does not offer the sign-in and with it the sign-out.
    Q_PROPERTY(bool offered READ offered NOTIFY changed)

  public:
    enum class State { SignedOut, SignedIn, Refused, Unavailable, Failed };
    Q_ENUM(State)

    // What became of a password that was entered while signed in.
    enum class Renewal { Renewed, Refused, Unavailable, Failed, NotSent };
    Q_ENUM(Renewal)
    // What a card says about it, or empty.
    static QString renewalId(Renewal outcome);
    using Time = std::chrono::milliseconds;

    LoginModel(ConnectionModel &connection, NegotiateTransport &transport, Clock &wake,
               std::function<Time()> now, QObject *parent = nullptr);
    ~LoginModel() override;

    State state() const;
    bool canSignIn() const;
    QString labelId() const;
    bool twitchUnavailable() const;
    QString signOutId() const;
    bool offered() const;
    QByteArray authorizationValue() const;

    // The transport must outlive the model.
    void bindSignOut(SignOutTransport &transport) { signOutTransport_ = &transport; }

    // Native protected requests only, when there is no token to send; for a 401 see denied().
    void invalidateSession();
    // The number of the present session; every accepted sign-in makes a new one. A protected
    // request keeps the number it was sent with.
    quint64 session() const { return sessions_; }
    // A request of this session got a 401. True when it was the present one, which ends with that.
    // After a renewal the answer is about the earlier session and proves nothing.
    bool denied(quint64 session);

    // The server wants a sign-in younger than five minutes for some commands. Later than four
    // nobody starts typing for one.
    bool fresh() const;
    // After a refusal because of an old sign-in: not fresh until the next password.
    void requirePassword() { signedIn_.reset(); }
    // Signs in again for the owner who is signed in: one request, never repeated by itself. Only an
    // accepted password changes the session. The earlier one is ended on the server a minute later,
    // when no request with its token can be out any more; if that fails, it ends by itself.
    Renewal renew(QString password);

    Q_INVOKABLE void signIn(const QString &username, QString password);
    Q_INVOKABLE void signInWithTwitch();
    // The session ends here once the server has ended it. Until then the token stays, and a
    // refused or lost answer is never repeated by itself.
    Q_INVOKABLE void signOut();

  signals:
    void changed();
    // A new session has replaced the one before, which goes on being signed in for the owner.
    void renewed();

  private:
    // Done outlasts the session until the next attempt to sign in.
    enum class SignOut { None, Offline, Running, Unsure, Done };
    void answerSignOut(const TransportResult &result);
    void endSession(SignOut outcome);
    void endEarlier();

    ConnectionModel &connection_;
    NegotiateTransport &transport_;
    Clock &wake_;
    std::function<Time()> now_;
    SessionToken token_;
    quint64 sessions_ = 0;
    QString username_; // of this session, never shared, since only then can it be wiped
    std::optional<Time> signedIn_;
    SessionToken earlier_; // waits for its end on the server; nothing else is sent with it
    Time earlierDue_{};
    quint64 ending_ = 0; // the number of that request while it is out
    quint64 endings_ = 0;
    State state_ = State::SignedOut;
    SignOutTransport *signOutTransport_ = nullptr;
    SignOut signOut_ = SignOut::None;
    quint64 signOuts_ = 0; // a late answer carries an older one
    bool busy_ = false;
    bool twitchUnavailable_ = false;
};

} // namespace subathon::desktop
