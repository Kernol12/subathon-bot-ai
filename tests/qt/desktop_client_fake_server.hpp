// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/negotiate_client.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtGlobal>

#include <functional>

// In-process fake api.v1 server. Only the exact negotiate, login and owner-setup paths are served.
// Other paths get 404/invalid_primitive from the committed example.
namespace subathon::desktop::test {

// Reads one committed api.v1 example; a missing fixture is a setup failure, not red evidence.
inline QByteArray example(const char *name) {
    QFile file(QStringLiteral(SUBATHON_API_V1_EXAMPLES "/") + QString::fromLatin1(name));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("missing api.v1 example %s", name);
    return file.readAll();
}

// A reply with the reference §1 response headers; an empty contentType omits that header.
inline HttpReply reply(int status, QByteArray body, QByteArray contentType = "application/json",
                       const QByteArrayList &extraHeaders = {}) {
    HttpReply result{status,
                     {{"Cache-Control", "no-store"}, {"X-Content-Type-Options", "nosniff"}},
                     std::move(body)};
    if (!contentType.isEmpty())
        result.headers.append({"Content-Type", contentType});
    for (const QByteArray &line : extraHeaders) {
        const qsizetype colon = line.indexOf(':');
        result.headers.append({line.left(colon), line.mid(colon + 1).trimmed()});
    }
    return result;
}

inline HttpReply negotiatedEmpty() { return reply(200, example("negotiated-empty.json")); }

inline HttpReply negotiatedLogin(const QString &capability = QStringLiteral("api.login.v1")) {
    auto body = QJsonDocument::fromJson(example("negotiated-empty.json")).object();
    body.insert("capabilities", QJsonArray{capability});
    return reply(200, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

// The schema examples are indented. HTTP login §3 requires compact bytes on the wire.
inline QByteArray compactExample(const char *name) {
    const auto document = QJsonDocument::fromJson(example(name));
    if (!document.isObject())
        qFatal("invalid api.v1 example %s", name);
    return document.toJson(QJsonDocument::Compact);
}

inline HttpReply loginSuccess() { return reply(200, compactExample("login-result.json")); }
inline HttpReply loginRefused() { return reply(403, compactExample("login-refused.json")); }

// #1187: a negotiated reply that lists exactly `capabilities`.
inline HttpReply negotiatedWith(const QStringList &capabilities) {
    auto body = QJsonDocument::fromJson(example("negotiated-empty.json")).object();
    body.insert("capabilities", QJsonArray::fromStringList(capabilities));
    return reply(200, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

// Synthetic recovery codes 26 x '0' ... 26 x '7' (owner-setup §7), built at run time.
inline QList<QByteArray> recoveryCodes() {
    QList<QByteArray> codes;
    for (char symbol = '0'; symbol <= '7'; ++symbol)
        codes.append(QByteArray(26, symbol));
    return codes;
}

// Compact OwnerSetupResult bytes for the given codes, in order.
inline QByteArray setupResult(const QList<QByteArray> &codes) {
    QJsonArray list;
    for (const auto &code : codes)
        list.append(QString::fromLatin1(code));
    return QJsonDocument(QJsonObject{{"recovery_codes", list}}).toJson(QJsonDocument::Compact);
}

inline HttpReply setupSuccess() { return reply(200, setupResult(recoveryCodes())); }
inline HttpReply setupRefused() { return reply(503, compactExample("owner-setup-refused.json")); }

class FakeServer : public NegotiateTransport {
  public:
    struct Call {
        QString path;
        QByteArray body;
    };

    // Answers in order; the last queued reply repeats. An empty queue is a transport failure.
    QList<TransportResult> replies;
    QList<TransportResult> loginReplies;
    QList<TransportResult> setupReplies; // #1187: answers for /api/v1/owner-setup
    QList<Call> calls;
    std::function<void()> onPost; // runs inside post(), e.g. to observe the caller's state

    TransportResult post(const QString &path, const QByteArray &body) override {
        calls.append({path, body});
        if (onPost)
            onPost();
        if (path == QStringLiteral("/api/v1/login")) {
            if (loginReplies.isEmpty())
                return TransportFailure{};
            return loginReplies.size() > 1 ? loginReplies.takeFirst() : loginReplies.first();
        }
        if (path == QStringLiteral("/api/v1/owner-setup")) {
            if (setupReplies.isEmpty())
                return TransportFailure{};
            return setupReplies.size() > 1 ? setupReplies.takeFirst() : setupReplies.first();
        }
        if (path != QStringLiteral("/api/v1/negotiate"))
            return reply(404, example("failure-not-found.json"));
        if (replies.isEmpty())
            return TransportFailure{};
        return replies.size() > 1 ? replies.takeFirst() : replies.first();
    }
};

// Manually advanced clock: advance() fires the pending callback once its due time is reached.
class FakeClock : public Clock {
  public:
    std::chrono::milliseconds now() const { return now_; }
    bool scheduled() const { return static_cast<bool>(pending_); }
    void singleShot(std::chrono::milliseconds delay, std::function<void()> callback) override {
        due_ = now_ + delay;
        pending_ = std::move(callback);
    }
    void cancel() override { pending_ = nullptr; }
    void advance(std::chrono::milliseconds by) {
        now_ += by;
        if (pending_ && due_ <= now_)
            std::exchange(pending_, nullptr)();
    }

  private:
    std::chrono::milliseconds now_{0};
    std::chrono::milliseconds due_{0};
    std::function<void()> pending_;
};

} // namespace subathon::desktop::test
