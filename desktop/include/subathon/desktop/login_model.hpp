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

    // Native protected requests only, on a 401 for the current session.
    void invalidateSession();

    bool fresh() const;
    Renewal renew(QString password);

    Q_INVOKABLE void signIn(const QString &username, QString password);
    Q_INVOKABLE void signInWithTwitch();
    // The session ends here once the server has ended it. Until then the token stays, and a
    // refused or lost answer is never repeated by itself.
    Q_INVOKABLE void signOut();

  signals:
    void changed();
    void renewed();

  private:
    // Done outlasts the session until the next attempt to sign in.
    enum class SignOut { None, Offline, Running, Unsure, Done };
    void answerSignOut(const TransportResult &result);
    void endSession(SignOut outcome);

    ConnectionModel &connection_;
    NegotiateTransport &transport_;
    Clock &wake_;
    std::function<Time()> now_;
    SessionToken token_;
    State state_ = State::SignedOut;
    SignOutTransport *signOutTransport_ = nullptr;
    SignOut signOut_ = SignOut::None;
    quint64 signOuts_ = 0; // a late answer carries an older one
    bool busy_ = false;
    bool twitchUnavailable_ = false;
};

} // namespace subathon::desktop
