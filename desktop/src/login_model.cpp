// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/login_model.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>

#include <algorithm>

namespace subathon::desktop {
namespace {

using namespace std::chrono_literals;
using State = LoginModel::State;

// The wire limits apply both before and after JSON escaping (§2). Reject invalid
// UTF-16 instead of silently changing the password during UTF-8 conversion.
QByteArray loginRequest(const QString &username, const QString &password) {
    if (username.size() > 512 || password.size() > 1024 || !username.isValidUtf16() ||
        !password.isValidUtf16() || username.toUtf8().size() > 512)
        return {};
    auto bytes = password.toUtf8();
    const bool tooLong = bytes.size() > 1024;
    bytes.fill('\0');
    if (tooLong)
        return {};

    const auto user = QJsonValue(username).toJson(QJsonValue::JsonFormat::Compact);
    auto secret = QJsonValue(password).toJson(QJsonValue::JsonFormat::Compact);
    constexpr QByteArrayView userKey = R"({"username":)";
    constexpr QByteArrayView passwordKey = R"(,"password":)";
    const auto size = userKey.size() + user.size() + passwordKey.size() + secret.size() + 1;
    QByteArray body;
    if (user.size() <= 1024 && secret.size() <= 3074 && size <= 4096) {
        body.reserve(size);
        body.append(userKey).append(user);
        body.append(passwordKey).append(secret).append('}');
    }
    secret.fill('\0');
    return body;
}

bool jsonReply(const HttpReply &reply) {
    bool found = false;
    for (const auto &[name, value] : reply.headers) {
        if (name.compare("Content-Type", Qt::CaseInsensitive) != 0)
            continue;
        if (found || value.trimmed().compare("application/json", Qt::CaseInsensitive) != 0)
            return false;
        found = true;
    }
    return found;
}

// We send no correlation. The refusal has one fixed representation (§4).
// Allow either member order and JSON whitespace in a general 503 CommonFailure.
State classify(const HttpReply &reply, SessionToken &token) {
    if (!jsonReply(reply))
        return State::Failed;
    const QByteArray &body = reply.body;
    if (reply.status == 403 && body == R"({"code":"not_authorized","correlation_id":null})")
        return State::Refused;
    // Neither of these two keys or values can contain a colon. An extra
    // separator would mean an extra member, even if Qt folded a duplicate.
    if (reply.status == 503 && body.size() <= 1024 && !body.startsWith("\xEF\xBB\xBF") &&
        body.count(':') == 2) {
        const auto failure = QJsonDocument::fromJson(body).object();
        if (failure.value("code").toString() == u"unavailable" &&
            failure.value("correlation_id").isNull())
            return State::Unavailable;
    }

    // LoginResult is byte-exact (§3). Parsing into a map would lose duplicate
    // members and accept other encodings of the token.
    constexpr QByteArrayView prefix = R"({"session_token":")";
    constexpr qsizetype length = 64;
    if (reply.status != 200 || body.size() != prefix.size() + length + 2 ||
        !QByteArrayView(body).startsWith(prefix) || !body.endsWith("\"}"))
        return State::Failed;
    const auto value = QByteArrayView(body).sliced(prefix.size(), length);
    if (!std::all_of(value.begin(), value.end(),
                     [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
        return State::Failed;
    token.set(value.toByteArray());
    return State::SignedIn;
}

} // namespace

SessionToken::~SessionToken() { clear(); }

void SessionToken::clear() {
    token_.fill('\0');
    token_.clear();
}

void SessionToken::set(QByteArray token) {
    clear();
    token_ = std::move(token);
}

QByteArray SessionToken::authorizationValue() const {
    return token_.isEmpty() ? QByteArray{} : "Bearer " + token_;
}

LoginModel::LoginModel(ConnectionModel &connection, NegotiateTransport &transport, Clock &wake,
                       std::function<Time()> now, QObject *parent)
    : QObject(parent), connection_(connection), transport_(transport), wake_(wake),
      now_(std::move(now)) {
    connect(&connection_, &ConnectionModel::stateChanged, this, [this](ConnectionState state) {
        if (state == ConnectionState::Connected && signOut_ == SignOut::Offline)
            signOut_ = SignOut::None;
        emit changed();
    });
}

LoginModel::~LoginModel() {
    wake_.cancel();
    if (signOut_ == SignOut::Running || ending_)
        signOutTransport_->cancelEndSession();
    username_.fill(QChar::Null);
}

LoginModel::State LoginModel::state() const { return state_; }

bool LoginModel::canSignIn() const {
    return !busy_ && state_ != State::SignedIn && connection_.hasCapability("api.login.v1");
}

QString LoginModel::labelId() const {
    switch (state_) {
    case State::SignedIn:
        return QStringLiteral("login.signed_in");
    case State::Refused:
        return QStringLiteral("login.refused");
    case State::Failed:
        return QStringLiteral("login.failed");
    case State::SignedOut:
        if (offered())
            return signOut_ == SignOut::Done ? QStringLiteral("login.signed_out") : QString();
        break;
    case State::Unavailable:
        break;
    }
    return QStringLiteral("login.unavailable");
}

bool LoginModel::twitchUnavailable() const { return twitchUnavailable_; }
QByteArray LoginModel::authorizationValue() const { return token_.authorizationValue(); }

void LoginModel::invalidateSession() {
    if (state_ != State::SignedIn)
        return;
    if (signOut_ == SignOut::Running)
        signOutTransport_->cancelEndSession();
    const bool asked = signOut_ == SignOut::Running || signOut_ == SignOut::Unsure;
    endSession(asked ? SignOut::Done : SignOut::None);
}

bool LoginModel::denied(quint64 session) {
    if (session != sessions_)
        return false;
    invalidateSession();
    return true;
}

void LoginModel::endSession(SignOut outcome) {
    token_.clear();
    username_.fill(QChar::Null);
    username_.clear();
    signedIn_.reset();
    state_ = State::SignedOut;
    signOut_ = outcome;
    earlierDue_ = now_();
    QPointer self(this);
    emit changed();
    if (self)
        endEarlier();
}

// Ends the session before the last password once its minute is over and the port is free. It is
// tried once, and whatever becomes of it says nothing about the present session.
void LoginModel::endEarlier() {
    if (earlier_.isEmpty() || signOut_ == SignOut::Running || ending_)
        return;
    const auto rest = earlierDue_ - now_();
    if (rest > 0ms)
        return wake_.singleShot(rest, [this] { endEarlier(); });
    const auto authorization = earlier_.authorizationValue();
    earlier_.clear();
    if (!signOutTransport_)
        return;
    const auto number = ending_ = ++endings_;
    signOutTransport_->endSession(authorization, [self = QPointer(this), number](TransportResult) {
        if (!self || self->ending_ != number)
            return;
        self->ending_ = 0;
        self->endEarlier();
    });
}

// Only a connected server can tell us that sign-in is unavailable.
bool LoginModel::offered() const {
    return connection_.state() != ConnectionState::Connected ||
           connection_.hasCapability("api.login.v1");
}

QString LoginModel::signOutId() const {
    return signOut_ == SignOut::Offline   ? QStringLiteral("login.sign_out_offline")
           : signOut_ == SignOut::Running ? QStringLiteral("overlay.running")
           : signOut_ == SignOut::Unsure  ? QStringLiteral("login.sign_out_unsure")
                                          : QString();
}

void LoginModel::signOut() {
    if (!signOutTransport_ || state_ != State::SignedIn || signOut_ == SignOut::Running || busy_ ||
        !offered())
        return;
    const bool connected = connection_.state() == ConnectionState::Connected;
    // Without a connection nothing is sent, now or later. An unconfirmed sign-out weighs more.
    if (!connected && signOut_ == SignOut::Unsure)
        return;
    // The owner's goes first. The end of an earlier session that is out is not tried again.
    if (connected && std::exchange(ending_, 0))
        signOutTransport_->cancelEndSession();
    signOut_ = connected ? SignOut::Running : SignOut::Offline;
    const auto number = ++signOuts_;
    QPointer self(this);
    emit changed();
    if (!connected || !self || signOut_ != SignOut::Running)
        return;
    signOutTransport_->endSession(authorizationValue(), [self, number](TransportResult result) {
        if (self && self->signOut_ == SignOut::Running && self->signOuts_ == number)
            self->answerSignOut(result);
    });
}

// Only the exact LogoutResult (§3) and a 401 prove that the session is over.
void LoginModel::answerSignOut(const TransportResult &result) {
    const auto *reply = std::get_if<HttpReply>(&result);
    if (reply && (reply->status == 401 ||
                  (reply->status == 200 && jsonReply(*reply) && reply->body == "{}")))
        return endSession(SignOut::Done);
    signOut_ = SignOut::Unsure;
    QPointer self(this);
    emit changed();
    if (self)
        endEarlier();
    // Last, because it can run a nested event loop. The next reads tell whether the session lives.
    if (self && (!reply || reply->status == 0))
        connection_.transportLost();
}

void LoginModel::signIn(const QString &username, QString password) {
    if (!canSignIn())
        return;
    signOut_ = SignOut::None;

    auto body = loginRequest(username, password);
    password.fill(QChar::Null);
    if (body.isEmpty()) {
        state_ = State::Failed;
        emit changed();
        return;
    }

    // Both notifications and the transport can re-enter the event loop. Keep
    // the attempt gated until recovery finishes and never retain its password.
    QPointer<LoginModel> self(this);
    busy_ = true;
    emit changed();
    if (!self) {
        body.fill('\0');
        return;
    }
    auto result = transport_.post(QStringLiteral("/api/v1/login"), body);
    body.fill('\0');
    if (auto *reply = std::get_if<HttpReply>(&result)) {
        if (self) {
            state_ = classify(*reply, token_);
            if (state_ == State::SignedIn) {
                username_ = QString(username.constData(), username.size());
                signedIn_ = now_();
                ++sessions_;
            }
        }
        reply->body.fill('\0');
    } else if (self) {
        state_ = State::Failed;
        connection_.transportLost();
    }
    if (self) {
        busy_ = false;
        emit changed();
    }
}

bool LoginModel::fresh() const { return signedIn_ && now_() - *signedIn_ < 4min; }

QString LoginModel::renewalId(Renewal outcome) {
    return outcome == Renewal::Renewed   ? QString()
           : outcome == Renewal::Refused ? QStringLiteral("confirm.refused")
           : outcome == Renewal::Failed  ? QStringLiteral("confirm.lost")
                                         : QStringLiteral("confirm.unavailable");
}

LoginModel::Renewal LoginModel::renew(QString password) {
    const bool possible = state_ == State::SignedIn && !busy_ && signOut_ != SignOut::Running &&
                          connection_.hasCapability("api.login.v1") && !username_.isEmpty() &&
                          !password.isEmpty();
    auto body = possible ? loginRequest(username_, password) : QByteArray();
    password.fill(QChar::Null);
    if (body.isEmpty())
        return possible ? Renewal::Refused : Renewal::NotSent;

    // The call runs the event loop, in which the session can end and wipe its name. A password that
    // is accepted all the same is a new sign-in of the same owner.
    auto username = std::exchange(username_, {});
    SessionToken token;
    auto answer = State::Failed;
    QPointer self(this);
    busy_ = true;
    auto result = transport_.post(QStringLiteral("/api/v1/login"), body);
    body.fill('\0');
    if (auto *reply = std::get_if<HttpReply>(&result)) {
        answer = classify(*reply, token);
        reply->body.fill('\0');
    }
    if (!self) {
        username.fill(QChar::Null);
        return Renewal::Failed;
    }

    busy_ = false;
    const bool ended = state_ != State::SignedIn;
    const bool accepted = answer == State::SignedIn;
    if (accepted) {
        if (ended) {
            signOut_ = SignOut::None;
        } else {
            earlier_.clear(); // Only one waits. The one before it ends by itself.
            earlier_.swap(token_);
            earlierDue_ = now_() + 60s;
            endEarlier();
        }
        token_.swap(token);
        signedIn_ = now_();
        ++sessions_;
        state_ = State::SignedIn;
    }
    if (state_ == State::SignedIn)
        username_ = std::move(username);
    else
        username.fill(QChar::Null);
    if (accepted || ended)
        emit changed();
    if (self && accepted && !ended)
        emit renewed();
    return accepted                       ? Renewal::Renewed
           : answer == State::Refused     ? Renewal::Refused
           : answer == State::Unavailable ? Renewal::Unavailable
                                          : Renewal::Failed;
}

void LoginModel::signInWithTwitch() {
    twitchUnavailable_ = true;
    emit changed();
}

} // namespace subathon::desktop
