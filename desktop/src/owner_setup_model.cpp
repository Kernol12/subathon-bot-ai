// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/owner_setup_model.hpp"

#include <QJsonValue>
#include <QPointer>

#include <algorithm>

namespace subathon::desktop {
namespace {

using State = OwnerSetupModel::State;

const QString kCapability = QStringLiteral("api.owner-setup.v1");
const QString kPath = QStringLiteral("/api/v1/owner-setup");
constexpr qsizetype kCodeCount = 8;    // OS §3
constexpr qsizetype kCodeLength = 26;  // IE V3
constexpr qsizetype kBodyLimit = 4096; // OS §2, the route's raw body

void wipe(QStringList &values) {
    for (auto &value : values)
        value.fill(QChar::Null);
    values.clear();
}

// True when `value` is valid UTF-16 and at most `limit` bytes as UTF-8 (OS §2 bounds).
bool fits(const QString &value, qsizetype limit) {
    if (value.size() > limit || !value.isValidUtf16())
        return false;
    auto bytes = value.toUtf8();
    const bool result = bytes.size() <= limit;
    bytes.fill('\0');
    return result;
}

// Appends `"name":value` with the value JSON-escaped; the escaped copy is wiped.
void appendMember(QByteArray &body, QByteArrayView name, const QString &value) {
    auto escaped = QJsonValue(value).toJson(QJsonValue::JsonFormat::Compact);
    body.append('"').append(name).append("\":").append(escaped);
    escaped.fill('\0');
}

// OwnerSetupRequest (OS §2): exactly the three string members, built from the arguments.
// Empty when a value cannot be sent unchanged within the bounds.
QByteArray setupRequest(const QString &setupCode, const QString &username,
                        const QString &password) {
    if (!fits(setupCode, 256) || !fits(username, 512) || !fits(password, 1024))
        return {};
    QByteArray body;
    body.reserve(kBodyLimit);
    body.append('{');
    appendMember(body, "setup_code", setupCode);
    body.append(',');
    appendMember(body, "username", username);
    body.append(',');
    appendMember(body, "password", password);
    body.append('}');
    if (body.size() <= kBodyLimit)
        return body;
    body.fill('\0');
    return {};
}

// Exactly one Content-Type, application/json (reference §1).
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

// The Crockford alphabet (IE l.52), upper case: the server sends the codes folded.
bool crockford(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'A' && c <= 'Z' && c != 'I' && c != 'L' && c != 'O' && c != 'U');
}

// OwnerSetupResult is read byte-exact (OS §3: compact, 252 bytes), like LoginResult. A map
// parse would fold duplicate members and accept other encodings. Empty on any defect.
QStringList parseCodes(QByteArrayView body) {
    constexpr QByteArrayView prefix = R"({"recovery_codes":[)";
    constexpr QByteArrayView suffix = "]}";
    constexpr qsizetype quoted = kCodeLength + 2;
    if (body.size() != prefix.size() + kCodeCount * (quoted + 1) - 1 + suffix.size() ||
        !body.startsWith(prefix) || !body.endsWith(suffix))
        return {};

    QStringList codes;
    auto rest = body.sliced(prefix.size());
    for (qsizetype i = 0; i < kCodeCount; ++i) {
        const auto code = rest.sliced(1, kCodeLength);
        const char separator = i + 1 < kCodeCount ? ',' : ']';
        const bool valid = rest.front() == '"' && rest.at(quoted - 1) == '"' &&
                           rest.at(quoted) == separator &&
                           std::all_of(code.begin(), code.end(), crockford) &&
                           !codes.contains(QString::fromLatin1(code));
        if (!valid) {
            wipe(codes);
            return {};
        }
        codes.append(QString::fromLatin1(code));
        rest = rest.sliced(quoted + 1);
    }
    return codes;
}

} // namespace

OwnerSetupModel::OwnerSetupModel(ConnectionModel &connection, NegotiateTransport &transport,
                                 QObject *parent)
    : QObject(parent), connection_(connection), transport_(transport) {
    // Codes still on screen do not outlive the connection (issue Goal, #430 boundary; 1187.4).
    // A reconnect therefore loses unacknowledged codes; the owner replaces them after sign-in.
    connect(&connection_, &ConnectionModel::stateChanged, this, [this](ConnectionState state) {
        if (state != ConnectionState::Connected)
            wipeCodes();
        emit changed();
    });
}

OwnerSetupModel::~OwnerSetupModel() { wipeCodes(); }

OwnerSetupModel::State OwnerSetupModel::state() const { return state_; }

// Offered next to login whenever the capability is advertised; the client never asks
// whether an owner exists (OS l.155-156). A completed setup is not offered again.
bool OwnerSetupModel::canSetUp() const {
    return !busy_ && state_ != State::Completed && connection_.hasCapability(kCapability);
}

QString OwnerSetupModel::labelId() const {
    switch (state_) {
    case State::Idle:
        break;
    case State::Completed:
        return codes_.isEmpty() ? QStringLiteral("owner_setup.completed")
                                : QStringLiteral("owner_setup.codes");
    case State::Unavailable:
        return QStringLiteral("owner_setup.unavailable");
    case State::Failed:
        return QStringLiteral("owner_setup.failed");
    case State::NoAnswer:
        return QStringLiteral("owner_setup.no_answer");
    }
    return {};
}

QStringList OwnerSetupModel::recoveryCodes() const { return codes_; }

void OwnerSetupModel::submit(QString setupCode, const QString &username, QString password) {
    auto body = canSetUp() ? setupRequest(setupCode, username, password) : QByteArray{};
    setupCode.fill(QChar::Null);
    password.fill(QChar::Null);
    if (!canSetUp())
        return;
    if (body.isEmpty()) {
        state_ = State::Failed;
        emit changed();
        return;
    }

    // Notifications and the transport can re-enter the event loop: keep the attempt gated
    // until it finishes. One request only; a lost answer is never retried (OS l.51-53).
    QPointer<OwnerSetupModel> self(this);
    busy_ = true;
    emit changed();
    if (!self) {
        body.fill('\0');
        return;
    }
    auto result = transport_.post(kPath, body);
    body.fill('\0');
    if (auto *reply = std::get_if<HttpReply>(&result)) {
        if (self) {
            // Every 503 is the one refusal (OS §4); any other reply but 8 valid codes fails.
            state_ = State::Failed;
            if (reply->status == 503) {
                state_ = State::Unavailable;
            } else if (reply->status == 200 && jsonReply(*reply)) {
                wipeCodes();
                codes_ = parseCodes(reply->body);
                if (!codes_.isEmpty())
                    state_ = State::Completed;
            }
        }
        reply->body.fill('\0');
    } else if (self) {
        state_ = State::NoAnswer;
        connection_.transportLost();
    }
    if (self) {
        busy_ = false;
        emit changed();
    }
}

void OwnerSetupModel::acknowledgeCodes() {
    if (codes_.isEmpty())
        return;
    wipeCodes();
    emit changed();
}

void OwnerSetupModel::wipeCodes() { wipe(codes_); }

} // namespace subathon::desktop
