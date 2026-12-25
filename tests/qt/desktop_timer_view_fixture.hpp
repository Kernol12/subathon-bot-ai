// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "desktop_client_fake_server.hpp"
#include "subathon/desktop/timer_view_model.hpp"

#include <QRegularExpression>

#include <algorithm>

namespace subathon::desktop::test {

inline HttpReply timerCapabilities(const QString &id = QStringLiteral("api.timer-lifecycle.v1")) {
    return negotiatedWith({"api.login.v1", id});
}

inline QByteArray timerAuthorization() {
    const auto login = QJsonDocument::fromJson(loginSuccess().body).object();
    return "Bearer " + login.value("session_token").toString().toLatin1();
}

// #1723: the answer to a second sign-in, whose token has other digits, and the bearer after it.
inline HttpReply loginAgain(char digit = '1') {
    auto answer = loginSuccess();
    answer.body.replace(QByteArray(64, '0'), QByteArray(64, digit));
    return answer;
}
inline QByteArray bearerAgain(char digit = '1') { return "Bearer " + QByteArray(64, digit); }
// "403", "503", "400", "unusable", "lost" or "accepted".
inline TransportResult loginAnswer(const QString &text) {
    if (text == u"lost")
        return TransportFailure{};
    return text == u"403"        ? loginRefused()
           : text == u"503"      ? reply(503, compactExample("failure-unavailable.json"))
           : text == u"400"      ? reply(400, compactExample("failure-invalid-json.json"))
           : text == u"unusable" ? reply(200, "{}")
                                 : loginAgain();
}
inline int logins(const FakeServer &server) {
    return int(std::ranges::count(server.calls, "/api/v1/login", &FakeServer::Call::path));
}

inline HttpReply ready() { return reply(200, example("timer-lifecycle-state-ready.json")); }
inline HttpReply paused() { return reply(200, example("timer-lifecycle-state-paused.json")); }

// TL §7 L02 with explicit overrides for the other observations.
inline HttpReply active(const QJsonObject &changes = {}) {
    QJsonObject state{{"lifecycle", "active"}, {"phase", "main"}, {"main_ms", "3600000"},
                      {"grace_ms", "120000"}, {"awaiting_confirmation", false},
                      {"pause_reasons", QJsonArray{}}, {"observed_utc_ms", "1000"}};
    for (auto it = changes.begin(); it != changes.end(); ++it)
        state.insert(it.key(), it.value());
    return reply(200, QJsonDocument(state).toJson(QJsonDocument::Compact));
}

inline HttpReply resumed() {
    return active({{"main_ms", "3598000"}, {"observed_utc_ms", "13000"}});
}

inline HttpReply finished() {
    return active({{"lifecycle", "finished"}, {"phase", "grace"}, {"main_ms", "0"},
                   {"grace_ms", "0"}, {"observed_utc_ms", "4000000"}});
}

inline HttpReply disposition(const QString &value) {
    return reply(200, QJsonDocument(QJsonObject{{"disposition", value}}).toJson());
}

inline HttpReply unknownOutcome() { return reply(503, example("failure-outcome-unknown.json")); }
inline HttpReply unavailable() { return reply(503, example("failure-unavailable.json")); }

// The only allowed strings (keys and hex) cannot include colons. Count separators
// too, since parsing into a QJsonObject alone would collapse duplicate keys.
inline QString operationId(const QByteArray &body, std::optional<bool> target = {}) {
    const auto object = QJsonDocument::fromJson(body).object();
    const auto id = object.value("operation_id").toString();
    static const QRegularExpression hex(QRegularExpression::anchoredPattern("([0-9a-f]{2}){1,256}"));
    QJsonObject expected{{"operation_id", id}};
    if (target)
        expected.insert("paused", *target);
    if (body.count(':') != expected.size() || object != expected || !hex.match(id).hasMatch())
        return {};
    return id;
}

class TimerPeer final : public TimerTransport {
  public:
    struct Call {
        Kind kind;
        bool authorized;
        QByteArray body;
    };
    QList<Call> calls;
    Completion pending;
    Completion late;
    bool overlap = false;
    QByteArray bearer = timerAuthorization();

    void request(Kind kind, const QByteArray &authorization, const QByteArray &body,
                 Completion completion) override {
        if (pending)
            overlap = true;
        calls.append({kind, authorization == bearer, body});
        pending = std::move(completion);
    }
    void cancel() override {
        if (pending)
            late = std::exchange(pending, {});
    }

    bool reading() const {
        return pending && !overlap && calls.last().kind == Kind::Read && calls.last().authorized &&
               calls.last().body.isEmpty();
    }

    QString command(std::optional<bool> target = {}) const {
        const auto kind = target ? Kind::ManualPause : Kind::Start;
        if (!pending || overlap || calls.last().kind != kind || !calls.last().authorized)
            return {};
        return operationId(calls.last().body, target);
    }

    bool answer(TransportResult result) {
        if (!pending)
            return false;
        std::exchange(pending, {})(std::move(result));
        return true;
    }
    bool read(TransportResult result) { return reading() && answer(std::move(result)); }
};

struct TimerRig {
    FakeServer server;
    FakeClock reconnect;
    FakeClock wake;
    TimerPeer wire;
    ConnectionModel connection{server, {}, default_retry_policy(), reconnect};
    FakeClock session; // wakes the login; its time can be the one of a card
    std::function<std::chrono::milliseconds()> sessionTime = [this] { return session.now(); };
    LoginModel login{connection, server, session, [this] { return sessionTime(); }};
    TimerViewModel timer{connection, login, wire, wake, [this] { return wake.now(); }};

    explicit TimerRig(HttpReply capabilities = timerCapabilities()) {
        server.replies = {std::move(capabilities)};
        server.loginReplies = {loginSuccess()};
        connection.start();
    }

    void signIn() { login.signIn(QString(8, 'u'), QString(8, 'p')); }
    bool observe(HttpReply sample) {
        signIn();
        return wire.read(std::move(sample));
    }
    bool noCommands() const {
        return !timer.canStart() && !timer.canPause() && !timer.canResume() && !timer.canRetry();
    }
};

} // namespace subathon::desktop::test
