// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/login_model.hpp"

namespace subathon::desktop {

SessionToken::~SessionToken() = default;
void SessionToken::clear() {}
void SessionToken::set(QByteArray) {}
QByteArray SessionToken::authorizationValue() const { return {}; }

LoginModel::LoginModel(ConnectionModel &connection, NegotiateTransport &transport, QObject *parent)
    : QObject(parent), connection_(connection), transport_(transport) {}

LoginModel::State LoginModel::state() const { return state_; }
bool LoginModel::canSignIn() const { return false; }
QString LoginModel::labelId() const { return QStringLiteral("login.unavailable"); }
bool LoginModel::twitchUnavailable() const { return false; }
QByteArray LoginModel::authorizationValue() const { return {}; }

void LoginModel::signIn(const QString &, QString) {}
void LoginModel::signInWithTwitch() {}

} // namespace subathon::desktop
