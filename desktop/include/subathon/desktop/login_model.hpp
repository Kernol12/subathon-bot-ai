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

class LoginModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY changed)
    Q_PROPERTY(bool canSignIn READ canSignIn NOTIFY changed)
    Q_PROPERTY(QString labelId READ labelId NOTIFY changed)
    Q_PROPERTY(bool twitchUnavailable READ twitchUnavailable NOTIFY changed)

  public:
    enum class State { SignedOut, SignedIn, Refused, Unavailable, Failed };
    Q_ENUM(State)

    LoginModel(ConnectionModel &connection, NegotiateTransport &transport,
               QObject *parent = nullptr);

    State state() const;
    bool canSignIn() const;
    QString labelId() const;
    bool twitchUnavailable() const;
    QByteArray authorizationValue() const;

    // Native protected requests only, on a 401 for the current session.
    void invalidateSession();

    Q_INVOKABLE void signIn(const QString &username, QString password);
    Q_INVOKABLE void signInWithTwitch();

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
