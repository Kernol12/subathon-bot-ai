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

// Ends the session on the server too. One operation at a time, completed on the owning event loop.
// The names are this port's own, so that one object can serve it beside the other ports.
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

  public:
    enum class State { SignedOut, SignedIn, Refused, Unavailable, Failed };
    Q_ENUM(State)

    LoginModel(ConnectionModel &connection, NegotiateTransport &transport,
               QObject *parent = nullptr);

    State state() const;
    bool canSignIn() const;
    QString labelId() const;
    bool twitchUnavailable() const;
    QString signOutId() const;
    QByteArray authorizationValue() const;

    // The transport must outlive the model.
    void bindSignOut(SignOutTransport &transport);

    // Native protected requests only, on a 401 for the current session.
    void invalidateSession();

    Q_INVOKABLE void signIn(const QString &username, QString password);
    Q_INVOKABLE void signInWithTwitch();
    Q_INVOKABLE void signOut();

  signals:
    void changed();

  private:
    ConnectionModel &connection_;
    NegotiateTransport &transport_;
    SessionToken token_;
    State state_ = State::SignedOut;
    bool busy_ = false;
    bool twitchUnavailable_ = false;
};

} // namespace subathon::desktop
