// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001, simulated api.v1. D10 pins the advertised capability independently:
// a gated attempt must leave no token, an admitted one must also classify the reply.
#include "desktop_client_fake_server.hpp"
#include "desktop_sign_out_fixture.hpp"
#include "subathon/desktop/desktop_application.hpp"

#include <QMetaProperty>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using namespace std::chrono_literals;
using State = LoginModel::State;
using Renewal = LoginModel::Renewal;

namespace {

QString selection() { return QString(8, QLatin1Char('u')); }
QString secret() { return QString(8, QLatin1Char('a')); }
QByteArray token() { return QByteArray(64, '0'); }

struct Session {
    FakeServer server;
    SignOutPeer peer;
    FakeClock clock;
    ConnectionModel connection{server, {}, {2s, 15}, clock};
    FakeClock life; // the age of the sign-in and of an earlier session
    LoginModel login{connection, server, life, [this] { return life.now(); }};

    void start(TransportResult result) {
        server.replies = {negotiatedLogin()};
        server.loginReplies = {result};
        connection.start();
    }

    void submit() { login.signIn(selection(), secret()); }
    // #1664: signed in with `value`, and signing out says `text`.
    bool stays(const QString &text, const QByteArray &value = token()) const {
        return login.state() == State::SignedIn && login.labelId() == u"login.signed_in" &&
               login.authorizationValue() == "Bearer " + value && login.signOutId() == text;
    }
    bool ended(const QString &label = "login.signed_out") const {
        return login.state() == State::SignedOut && login.labelId() == label &&
               login.authorizationValue().isEmpty() && login.signOutId().isEmpty();
    }
    void enter() {
        login.bindSignOut(peer);
        start(loginSuccess());
        submit();
    }
    // Signed in, and one sign-out is on its way.
    bool leave() {
        enter();
        login.signOut();
        return peer.signOuts == 1 && stays("overlay.running");
    }
    // #1723: signed in, and this password is accepted for a new session.
    bool renew(char digit = '1') {
        server.loginReplies = {loginAgain(digit)};
        return login.renew(secret()) == Renewal::Renewed;
    }
    bool again() { return enter(), stays({}) && renew(); }
    // A signed-in model of its own, which a test may destroy.
    std::unique_ptr<LoginModel> own() {
        start(loginSuccess());
        auto model =
            std::make_unique<LoginModel>(connection, server, life, [this] { return life.now(); });
        model->bindSignOut(peer);
        model->signIn(selection(), secret());
        return model;
    }
    bool answer(TransportResult result) { return peer.answerSignOut(std::move(result)); }
    bool answer(int status) { return answer(peer.signOutReply(status)); }
    bool advertised() const { return connection.hasCapability("api.login.v1"); }

    void checkDenied(State expected, const QString &label) {
        QVERIFY(login.authorizationValue().isEmpty());
        QVERIFY(login.state() != State::SignedIn);
        QCOMPARE(server.calls.size(), advertised() ? 2 : 1);
        if (advertised()) {
            QCOMPARE(server.calls.last().path, QStringLiteral("/api/v1/login"));
            QCOMPARE(login.state(), expected);
            QCOMPARE(login.labelId(), label);
        }
    }
};

void checkFailure(HttpReply response) {
    Session s;
    s.start(response);
    s.submit();
    QVERIFY(s.login.authorizationValue().isEmpty());
    QCOMPARE(s.login.labelId(), QStringLiteral("login.failed"));
    QCOMPARE(s.login.state(), State::Failed);
    QCOMPARE(s.server.calls.size(), 2);
}

void checkProperties(const QObject &object) {
    const auto *meta = object.metaObject();
    for (int i = 0; i < meta->propertyCount(); ++i) {
        const auto property = meta->property(i);
        const QByteArray value = property.read(&object).toByteArray();
        QVERIFY2(!value.contains(token()) && !value.contains(secret().toUtf8()), property.name());
    }
}

QStringList messages;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    messages.append(message);
}

} // namespace

class DesktopLoginTests : public QObject {
    Q_OBJECT

  private slots:
    void D01_localLogin() {
        const auto request = QJsonDocument::fromJson(example("login-request.json")).object();
        const auto user = request.value("username").toString();
        const auto pass = request.value("password").toString();
        QVERIFY(!user.isEmpty() && pass == secret());
        const auto result = loginSuccess();
        QCOMPARE(result.body.size(), 84);
        QVERIFY(result.body == "{\"session_token\":\"" + token() + "\"}");

        Session s;
        s.start(result);
        QCOMPARE(s.connection.state(), ConnectionState::Connected);
        s.login.signIn(user, pass);
        QCOMPARE(s.login.state(), State::SignedIn);
        QCOMPARE(s.server.calls.size(), 2);
        const auto &call = s.server.calls.last();
        QCOMPARE(call.path, QStringLiteral("/api/v1/login"));
        const auto sent = QJsonDocument::fromJson(call.body).object();
        QCOMPARE(sent.keys(), (QStringList{"password", "username"}));
        QVERIFY(sent == request);
        QCOMPARE(call.body.count("\"username\""), 1);
        QCOMPARE(call.body.count("\"password\""), 1);
    }

    void D02_refusal() {
        Session s;
        s.start(loginRefused());
        s.submit();
        s.checkDenied(State::Refused, "login.refused");
    }

    void D03_indistinguishableDenials() {
        Session s;
        s.start(loginRefused());
        s.login.signIn(selection(), QString(9, QLatin1Char('b')));
        const auto state = s.login.state();
        const auto label = s.login.labelId();
        s.login.signIn(QString(9, QLatin1Char('x')), secret());
        QCOMPARE(s.server.calls.size(), s.advertised() ? 3 : 1);
        QCOMPARE(s.login.state(), state);
        QCOMPARE(s.login.labelId(), label);
        QVERIFY(s.login.authorizationValue().isEmpty());
        if (s.advertised()) {
            QCOMPARE(state, State::Refused);
            QCOMPARE(label, QStringLiteral("login.refused"));
        }
    }

    void D04_unavailable() {
        Session s;
        s.start(reply(503, example("failure-unavailable.json")));
        s.submit();
        s.clock.advance(60s);
        s.checkDenied(State::Unavailable, "login.unavailable");
    }

    void D05_invalidSuccess_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArrayList>("types");
        const auto valid = loginSuccess().body;
        const QByteArrayList json{"Content-Type: application/json"};
        QTest::newRow("short") << QByteArray(valid).replace(token(), token().left(63)) << json;
        QTest::newRow("uppercase") << QByteArray(valid).replace('0', 'A') << json;
        QTest::newRow("newline-in-token")
            << QByteArray(valid).replace(token(), token() + "\\n") << json;
        QTest::newRow("newline-after-body") << (valid + '\n') << json;
        QTest::newRow("indented") << example("login-result.json") << json;
        QTest::newRow("wrong-member")
            << QByteArray(valid).replace("session_token", "session_tokens") << json;
        QTest::newRow("extra") << (valid.chopped(1) + ",\"extra\":0}") << json;
        QTest::newRow("duplicate") << (valid.chopped(1) + "," + valid.mid(1)) << json;
        QTest::newRow("absent") << valid << QByteArrayList{};
        QTest::newRow("near-name") << valid << QByteArrayList{"Content-Types: application/json"};
        QTest::newRow("near-media") << valid << QByteArrayList{"Content-Type: application/jsonp"};
        QTest::newRow("duplicate-type")
            << valid << QByteArrayList{"Content-Type: application/json", "content-type: application/json"};
    }

    void D05_invalidSuccess() {
        QFETCH(QByteArray, body);
        QFETCH(QByteArrayList, types);
        checkFailure(reply(200, body, {}, types));
    }

    void D06_unexpectedReply_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        for (const int status : {400, 401, 404, 405, 413, 415, 431, 302}) {
            const auto *file = status == 401 ? "login-refused.json"
                               : status == 413 || status == 431 ? "failure-resource-limit.json"
                                                               : "failure-not-found.json";
            QTest::addRow("%d", status) << status << example(file);
        }
        QTest::newRow("oversize") << 200 << loginSuccess().body.leftJustified(65537, ' ');
        QTest::newRow("wrong-403-code") << 403 << example("failure-unavailable.json");
        QTest::newRow("wrong-503-code") << 503 << example("login-refused.json");
    }

    void D06_unexpectedReply() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        checkFailure(reply(status, body));
    }

    void D07_lostAnswer() {
        Session s;
        s.start(TransportFailure{});
        const bool admitted = s.advertised();
        QSignalSpy changes(&s.connection, &ConnectionModel::stateChanged);
        s.submit();
        s.clock.advance(60s);
        QVERIFY(s.login.authorizationValue().isEmpty());
        QVERIFY(s.login.state() != State::SignedIn);
        QCOMPARE(s.server.calls.size(), admitted ? 3 : 1);
        if (admitted) {
            QCOMPARE(s.server.calls[1].path, QStringLiteral("/api/v1/login"));
            QCOMPARE(s.server.calls[2].path, QStringLiteral("/api/v1/negotiate"));
            QCOMPARE(s.login.state(), State::Failed);
            QCOMPARE(s.login.labelId(), QStringLiteral("login.failed"));
            QCOMPARE(changes.size(), 2);
            QCOMPARE(changes[0][0].value<ConnectionState>(), ConnectionState::Reconnecting);
            QCOMPARE(s.connection.state(), ConnectionState::Connected);
        }
    }

    void D08_stateGate() {
        Session s;
        const auto blocked = [&](ConnectionState state) {
            QCOMPARE(s.connection.state(), state);
            const auto before = s.login.state();
            const auto calls = s.server.calls.size();
            s.submit();
            QCOMPARE(s.server.calls.size(), calls);
            QCOMPARE(s.login.state(), before);
        };
        blocked(ConnectionState::Connecting);
        s.connection.start();
        blocked(ConnectionState::Offline);
        s.clock.advance(2s);
        blocked(ConnectionState::Reconnecting);
        s.server.replies = {reply(409, example("failure-incompatible-version.json"),
                                  "application/json", {"X-Subathon-Upgrade: compatible-client-or-server"})};
        s.clock.advance(2s);
        blocked(ConnectionState::Incompatible);
        for (const auto &call : s.server.calls)
            QCOMPARE(call.path, QStringLiteral("/api/v1/negotiate"));
    }

    void D09_capabilityGate() {
        for (const auto &response : {negotiatedEmpty(), negotiatedLogin("api.login.v10")}) {
            Session s;
            s.server.replies = {response};
            s.connection.start();
            QCOMPARE(s.connection.state(), ConnectionState::Connected);
            s.submit();
            QVERIFY(!s.login.canSignIn());
            QCOMPARE(s.login.labelId(), QStringLiteral("login.unavailable"));
            QCOMPARE(s.server.calls.size(), 1);
        }
    }

    void D37_noMessageWithoutConnection() {
        Session s;
        QCOMPARE(s.connection.state(), ConnectionState::Connecting);
        QCOMPARE(s.login.state(), State::SignedOut);
        QCOMPARE(s.login.labelId(), QString{});

        s.connection.start();
        QCOMPARE(s.connection.state(), ConnectionState::Offline);
        QCOMPARE(s.login.state(), State::SignedOut);
        QCOMPARE(s.login.labelId(), QString{});

        s.clock.advance(2s);
        QCOMPARE(s.connection.state(), ConnectionState::Reconnecting);
        QCOMPARE(s.login.state(), State::SignedOut);
        QCOMPARE(s.login.labelId(), QString{});

        s.server.replies = {reply(409, example("failure-incompatible-version.json"),
                                  "application/json",
                                  {"X-Subathon-Upgrade: compatible-client-or-server"})};
        s.clock.advance(2s);
        QCOMPARE(s.connection.state(), ConnectionState::Incompatible);
        QCOMPARE(s.login.state(), State::SignedOut);
        QCOMPARE(s.login.labelId(), QString{});
    }

    void D10_loginAdvertised() {
        Session s;
        s.start(loginSuccess());
        QVERIFY(s.advertised());
        QVERIFY(s.login.canSignIn());
        QCOMPARE(s.connection.capabilities(), QStringList{"api.login.v1"});
        QVERIFY(!s.connection.hasCapability("api.login.v10"));
    }

    void D11_nativeAuthorization() {
        Session s;
        s.start(loginSuccess());
        s.submit();
        QVERIFY(s.login.authorizationValue() == "Bearer " + token());
    }

    void D12_noNestedPost() {
        Session s;
        int entered = 0;
        s.server.replies = {TransportFailure{}, negotiatedLogin()};
        s.server.loginReplies = {loginSuccess()};
        s.connection.start();
        s.server.onPost = [&] {
            if (++entered == 1) {
                s.connection.retry();
                s.connection.start();
                s.submit();
            }
        };
        s.clock.advance(2s);
        QCOMPARE(entered, 1);
        QCOMPARE(s.connection.state(), ConnectionState::Connected);
        entered = 0;
        s.submit();
        QCOMPARE(entered, s.advertised() ? 1 : 0);
        if (s.advertised())
            QCOMPARE(s.login.state(), State::SignedIn);
    }

    void D22_defaultRetryCycle() {
        FakeServer server;
        FakeClock clock;
        DesktopApplication desktop(server, clock);
        QVERIFY(desktop.connectToServer("https://example.invalid"));
        QVERIFY(desktop.connection());
        QCOMPARE(desktop.connection()->state(), ConnectionState::Offline);
        for (int i = 1; i <= 15; ++i) {
            clock.advance(1999ms);
            QCOMPARE(server.calls.size(), i);
            clock.advance(1ms);
            QCOMPARE(server.calls.size(), i + 1);
            QCOMPARE(desktop.connection()->state(),
                     i == 15 ? ConnectionState::Offline : ConnectionState::Reconnecting);
        }
        clock.advance(60s);
        QCOMPARE(server.calls.size(), 16);
    }

    void D23_productionClockAndPolicy() {
        DesktopApplication desktop;
        QVERIFY(dynamic_cast<const QTimerClock *>(desktop.clock()));
        QCOMPARE(desktop.retryPolicy().interval, 2000ms);
        QCOMPARE(desktop.retryPolicy().maxAttempts, 15);
    }

    void D31_twitchSendsNothing() {
        Session s;
        s.start(loginSuccess());
        const auto before = s.login.state();
        s.login.signInWithTwitch();
        QCOMPARE(s.server.calls.size(), 1);
        QCOMPARE(s.login.state(), before);
        QVERIFY(s.login.labelId() != u"login.signed_in");
        QVERIFY(s.login.authorizationValue().isEmpty());
    }

    void D32_noVisibleSecrets() {
        Session s;
        s.start(loginSuccess());
        s.submit();
        checkProperties(s.login);
        FakeServer server;
        FakeClock clock;
        server.replies = {negotiatedLogin()};
        server.loginReplies = {loginSuccess()};
        DesktopApplication desktop(server, clock);
        const bool accepted = desktop.connectToServer("http://127.0.0.1");
        if (accepted) {
            QVERIFY(desktop.login());
            desktop.login()->signIn(selection(), secret());
            QCOMPARE(desktop.login()->state(), State::SignedIn);
            checkProperties(*desktop.login());
        }
        checkProperties(desktop);
    }

    // #1664. G01-G09 are the rows of the states table of signing out in the pull request.
    void G01_G02_ended() {
        for (int status : {200, 401}) {
            Session s;
            QVERIFY(s.leave() && s.answer(status) && s.ended());
            // A server without sign-in goes first. The next attempt replaces the text for good.
            s.server.replies = {negotiatedEmpty(), negotiatedLogin()};
            s.connection.transportLost();
            QCOMPARE(s.login.labelId(), QStringLiteral("login.unavailable"));
            s.connection.transportLost();
            QVERIFY(s.ended());
            s.server.onPost = [&] { QCOMPARE(s.login.labelId(), QString()); };
            s.submit();
            QVERIFY(s.stays({}));
            s.login.invalidateSession();
            QVERIFY(s.ended({}));
        }
    }

    void G03_G06_notConfirmed_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArrayList>("types");
        const QByteArrayList json{"Content-Type: application/json"};
        for (int status : {403, 503, 400, 404, 413, 302, 201})
            QTest::addRow("%d", status) << status << QByteArray("{}") << json;
        for (const QByteArray body : {"", "[]", "{ }", "{} ", "{}\n", R"({"ended":true})"})
            QTest::addRow("body '%s'", QByteArray(body).replace('\n', "\\n").constData())
                << 200 << body << json;
        for (const auto &types : {QByteArrayList{}, {"Content-Type: text/plain"}, json + json})
            QTest::addRow("type %s", types.join().data()) << 200 << QByteArray("{}") << types;
    }
    void G03_G06_notConfirmed() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        QFETCH(QByteArrayList, types);
        Session s;
        QVERIFY(s.leave() && s.answer(reply(status, body, {}, types)));
        s.clock.advance(60s);
        QVERIFY(s.stays("login.sign_out_unsure"));
        QCOMPARE(s.server.calls.size(), 2); // the connection is not in doubt
        QCOMPARE(s.peer.signOuts, 1);
        s.login.signOut();
        s.login.signOut(); // G06: a second press while the first one runs
        QCOMPARE(s.peer.signOuts, 2);
        QVERIFY(s.stays("overlay.running") && s.answer(200) && s.ended());
        s.login.signOut();
        QCOMPARE(s.peer.signOuts, 2);
    }

    void G04_lostAnswer() {
        for (const auto &lost :
             {TransportResult(TransportFailure{}), TransportResult(HttpReply{})}) {
            Session s;
            QVERIFY(s.leave());
            QSignalSpy states(&s.connection, &ConnectionModel::stateChanged);
            QVERIFY(s.answer(lost));
            s.clock.advance(60s);
            QCOMPARE(states.size(), 2); // given up once, then back
            QVERIFY(s.advertised() && s.stays("login.sign_out_unsure"));
            QCOMPARE(s.peer.signOuts, 1);
            s.login.invalidateSession(); // a read gets the 401
            QVERIFY(s.ended());
        }
    }

    void G05_offline() {
        Session s;
        s.enter();
        for (const bool unsure : {false, true}) {
            const QString text = unsure ? "login.sign_out_unsure" : "login.sign_out_offline";
            s.server.replies = {TransportFailure{}, TransportFailure{}, negotiatedLogin()};
            s.connection.transportLost();
            for (auto state : {ConnectionState::Offline, ConnectionState::Reconnecting}) {
                QCOMPARE(s.connection.state(), state);
                s.login.signOut();
                QVERIFY(s.stays(text));
                s.clock.advance(2s);
            }
            QCOMPARE(s.connection.state(), ConnectionState::Connected);
            QVERIFY(s.stays(unsure ? text : QString()));
            QCOMPARE(s.peer.signOuts, unsure ? 1 : 0);
            s.login.signOut();
            QVERIFY(s.answer(503));
        }
    }

    // G07: a read ends the session first. G08: the old answer comes after the next sign-in.
    void G07_G08_late() {
        for (int status : {200, 401, 503, 0}) {
            Session s;
            QVERIFY(s.leave());
            s.login.invalidateSession();
            QCOMPARE(s.peer.signOutsCancelled, 1);
            QVERIFY(s.peer.signOutLate);
            const auto late = [&, old = s.peer.signOutLate] { old(s.peer.signOutReply(status)); };
            late();
            QVERIFY(s.ended());
            const QByteArray fresh(64, '1');
            std::get<HttpReply>(s.server.loginReplies[0]).body.replace(token(), fresh);
            s.submit();
            late();
            QVERIFY(s.stays({}, fresh));
            s.login.signOut();
            late();
            QVERIFY(s.stays("overlay.running", fresh));
            QCOMPARE(s.server.calls.size(), 3);
        }
    }

    // The model goes while a sign-out runs: another server is chosen, then the program closes.
    void G09_destroyed() {
        struct : FakeServer, SignOutPeer {
        } server;
        FakeClock clock;
        server.loginReplies = {loginSuccess()};
        auto desktop = std::make_unique<DesktopApplication>(server, clock);
        for (int round : {1, 2}) {
            server.replies = {negotiatedLogin(), TransportFailure{}};
            QVERIFY(desktop->connectToServer("http://127.0.0.1"));
            desktop->login()->signIn(selection(), secret());
            desktop->login()->signOut();
            QCOMPARE(server.signOuts, round);
            checkProperties(*desktop->login());
            desktop->connection()->transportLost();
            if (round == 2)
                desktop.reset();
            QVERIFY(!desktop || desktop->connectToServer("http://127.0.0.1"));
            QCOMPARE(server.signOutsCancelled, round);
            QVERIFY(server.signOutLate);
            std::exchange(server.signOutLate, {})(server.signOutReply(200));
            QVERIFY(!desktop || desktop->login()->labelId().isEmpty());
        }
    }

    // Connected again, but the server no longer offers the sign-in: it is asked for nothing, and
    // an unconfirmed sign-out stays in doubt. G11: one that is on its way still counts.
    void G10_withdrawn_data() {
        QTest::addColumn<bool>("unsure");
        QTest::newRow("idle") << false;
        QTest::newRow("unsure") << true;
    }
    void G10_withdrawn() {
        QFETCH(bool, unsure);
        const QString text = unsure ? "login.sign_out_unsure" : "";
        Session s;
        s.enter();
        if (unsure) {
            s.login.signOut();
            QVERIFY(s.answer(503));
        }
        s.server.replies = {negotiatedEmpty(), TransportFailure{}, negotiatedLogin()};
        s.connection.transportLost();
        QCOMPARE(s.connection.state(), ConnectionState::Connected);
        s.login.signOut();
        QCOMPARE(s.peer.signOuts, int(unsure));
        QVERIFY(!s.advertised() && s.stays(text));
        s.connection.transportLost();
        s.login.signOut();
        QVERIFY(s.stays(unsure ? text : "login.sign_out_offline"));
        s.clock.advance(2s);
        QVERIFY(s.advertised() && s.stays(text));
        QCOMPARE(s.peer.signOuts, int(unsure));
        s.login.signOut();
        QCOMPARE(s.peer.signOuts, unsure + 1);
    }

    void G11_withdrawnOnItsWay() {
        for (int status : {200, 401, 503, 0}) {
            Session s;
            QVERIFY(s.leave());
            s.server.replies = {negotiatedEmpty(), negotiatedLogin()};
            s.connection.transportLost();
            QVERIFY(!s.advertised() && s.stays("overlay.running"));
            QCOMPARE(s.peer.signOutsCancelled, 0);
            QVERIFY(s.answer(status));
            QVERIFY(status == 200 || status == 401 ? s.ended("login.unavailable")
                                                   : s.stays("login.sign_out_unsure"));
            QCOMPARE(s.peer.signOuts, 1);
        }
    }

    // #1723. P1-P13: the password is entered again while signed in. No test waits a minute.
    void P1_renewed() {
        Session s;
        s.enter();
        const QString other(9, 'b');
        auto body = s.server.calls.last().body;
        body.replace(secret().toUtf8(), other.toUtf8());
        QSignalSpy renewed(&s.login, &LoginModel::renewed);
        int changes = 0, outside = 0;
        connect(&s.login, &LoginModel::changed, this, [&] {
            ++changes;
            outside += s.login.state() != State::SignedIn;
        });
        s.server.loginReplies = {loginAgain()};
        QCOMPARE(s.login.renew(other), Renewal::Renewed);
        QVERIFY(s.stays({}, QByteArray(64, '1')));
        QVERIFY(changes > 0 && outside == 0);
        QCOMPARE(renewed.size(), 1);
        QCOMPARE(s.server.calls.size(), 3);
        QCOMPARE(s.server.calls.last().path, "/api/v1/login");
        QVERIFY(s.server.calls.last().body == body);
        QCOMPARE(s.peer.signOuts, 0);
    }

    void P2_outcomes_data() {
        QTest::addColumn<Renewal>("outcome");
        QTest::newRow("403") << Renewal::Refused;
        QTest::newRow("503") << Renewal::Unavailable;
        for (const char *row : {"400", "unusable", "lost"})
            QTest::newRow(row) << Renewal::Failed;
    }
    void P2_outcomes() {
        QFETCH(Renewal, outcome);
        Session s;
        s.enter();
        QSignalSpy states(&s.connection, &ConnectionModel::stateChanged);
        QSignalSpy renewed(&s.login, &LoginModel::renewed);
        s.server.loginReplies = {loginAnswer(QTest::currentDataTag())};
        QCOMPARE(s.login.renew(secret()), outcome);
        s.life.advance(60s);
        QVERIFY(s.stays({}));
        QCOMPARE(s.server.calls.size(), 3);
        QCOMPARE(states.size() + renewed.size() + s.peer.signOuts, 0);
        QVERIFY(s.renew()); // the next one is not in the way
    }

    void P3_notSent_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<Renewal>("outcome");
        QTest::newRow("empty") << "" << Renewal::NotSent;
        QTest::newRow("1,025 bytes") << QString(512, u'\u00fc') + 'a' << Renewal::Refused;
        QTest::newRow("invalid UTF-16") << QString(QChar(0xD800)) << Renewal::Refused;
        for (const char *row : {"offline", "withdrawn", "signing out", "signed out"})
            QTest::newRow(row) << secret() << Renewal::NotSent;
    }
    void P3_notSent() {
        QFETCH(QString, typed);
        QFETCH(Renewal, outcome);
        const QString row = QTest::currentDataTag();
        Session s;
        s.enter();
        if (row == u"offline" || row == u"withdrawn") {
            s.server.replies = {row == u"offline" ? TransportResult(TransportFailure{})
                                                  : negotiatedEmpty()};
            s.connection.transportLost();
        }
        if (row == u"signing out")
            s.login.signOut();
        if (row == u"signed out")
            s.login.invalidateSession();
        const auto now = [&s] {
            return QVariantList{
                s.server.calls.size(), int(s.login.state()),         s.login.labelId(),
                s.login.signOutId(),   s.login.authorizationValue(), s.peer.signOuts};
        };
        const auto before = now();
        s.server.loginReplies = {loginAgain()};
        QCOMPARE(s.login.renew(typed), outcome);
        s.life.advance(60s);
        QVERIFY(now() == before);
    }

    // What happens while the password is on its way.
    void P4_inside_data() {
        QTest::addColumn<QString>("event");
        for (const char *row : {"second password", "401", "loss", "destroyed"})
            QTest::newRow(row) << row;
    }
    void P4_inside() {
        QFETCH(QString, event);
        Session s;
        auto model = s.own();
        const auto body = s.server.calls.last().body;
        QCOMPARE(model->state(), State::SignedIn);
        s.life.advance(4min);
        s.server.loginReplies = {loginAgain()};
        int posts = 0;
        auto inner = Renewal::Renewed;
        s.server.onPost = [&] {
            if (++posts > 1)
                return;
            if (event == u"second password")
                inner = model->renew(secret());
            if (event == u"401")
                model->invalidateSession();
            if (event == u"destroyed")
                model.reset();
            if (event == u"loss") {
                s.server.replies = {TransportFailure{}};
                s.connection.transportLost();
            }
        };
        const auto outcome = model->renew(secret());
        s.server.onPost = {};
        QVERIFY2(posts > 0, "No second sign-in");
        QCOMPARE(logins(s.server), 2);
        if (event == u"destroyed") {
            s.life.advance(60s);
            QCOMPARE(s.peer.signOuts, 0);
            return;
        }
        QCOMPARE(outcome, Renewal::Renewed);
        QVERIFY(model->state() == State::SignedIn && model->fresh());
        QCOMPARE(model->authorizationValue(), bearerAgain());
        QCOMPARE(s.connection.state() == ConnectionState::Connected, event != u"loss");
        if (event == u"second password")
            QCOMPARE(inner, Renewal::NotSent);
        if (event != u"401")
            return;
        // The 401 ended the session, so this was a new sign-in: nothing is left to be ended, and
        // the name and the time are there for the next password.
        s.life.advance(60s);
        QCOMPARE(s.peer.signOuts, 0);
        s.server.loginReplies = {loginAgain('2')};
        QCOMPARE(model->renew(secret()), Renewal::Renewed);
        QCOMPARE(model->authorizationValue(), bearerAgain('2'));
        QVERIFY(s.server.calls.last().body == body);
    }

    // The earlier session is ended after a minute, once and silently. The peer checks the bearer.
    void P5_minute() {
        Session s;
        QVERIFY2(s.again(), "No second sign-in");
        s.life.advance(59'999ms);
        QCOMPARE(s.peer.signOuts, 0);
        s.life.advance(1ms);
        QCOMPARE(s.peer.signOuts, 1);
        QVERIFY(s.answer(200));
        s.life.advance(120s);
        QCOMPARE(s.peer.signOuts, 1);
    }
    void P6_silent_data() {
        QTest::addColumn<int>("status"); // 0: no answer
        for (int status : {200, 401, 503, 0})
            QTest::addRow("%d", status) << status;
    }
    void P6_silent() {
        QFETCH(int, status);
        Session s;
        QVERIFY2(s.again(), "No second sign-in");
        s.server.replies = {TransportFailure{}};
        s.life.advance(60s);
        QCOMPARE(s.peer.signOuts, 1);
        QVERIFY(s.stays({}, QByteArray(64, '1')));
        QVERIFY(s.answer(status));
        s.life.advance(120s);
        QVERIFY(s.stays({}, QByteArray(64, '1')) && s.advertised());
        QCOMPARE(s.server.calls.size(), 3);
        QCOMPARE(s.peer.signOuts, 1);
    }

    // The owner's sign-out goes first.
    void P7_signOutBefore_data() {
        QTest::addColumn<int>("status");
        for (int status : {200, 503})
            QTest::addRow("%d", status) << status;
    }
    void P7_signOutBefore() {
        QFETCH(int, status);
        Session s;
        QVERIFY2(s.again(), "No second sign-in");
        s.life.advance(10s);
        s.peer.signOutBearer = bearerAgain();
        s.login.signOut();
        QCOMPARE(s.peer.signOuts, 1);
        QVERIFY(s.stays("overlay.running", QByteArray(64, '1')));
        s.peer.signOutBearer = timerAuthorization();
        QVERIFY(s.answer(status));
        if (status == 200) {
            QVERIFY(s.ended());
        } else {
            s.life.advance(49'999ms);
            QCOMPARE(s.peer.signOuts, 1);
            s.life.advance(1ms);
        }
        QCOMPARE(s.peer.signOuts, 2);
        QVERIFY(s.answer(200));
        s.life.advance(120s);
        QCOMPARE(s.peer.signOuts, 2);
        QVERIFY(status == 200 ? s.ended() : s.stays("login.sign_out_unsure", QByteArray(64, '1')));
    }
    void P8_deniedBefore() {
        Session s;
        QVERIFY2(s.again(), "No second sign-in");
        s.life.advance(10s);
        s.login.invalidateSession();
        QVERIFY(s.ended({}));
        QCOMPARE(s.peer.signOuts, 1);
        QVERIFY(s.answer(503));
        s.life.advance(120s);
        QCOMPARE(s.peer.signOuts, 1);
    }
    // Only one earlier session waits. The one before it ends by itself.
    void P9_secondPassword() {
        Session s;
        QVERIFY2(s.again(), "No second sign-in");
        s.life.advance(10s);
        QVERIFY(s.renew('2'));
        s.life.advance(59'999ms);
        QCOMPARE(s.peer.signOuts, 0);
        s.peer.signOutBearer = bearerAgain();
        s.life.advance(1ms);
        QCOMPARE(s.peer.signOuts, 1);
        QVERIFY(s.answer(200));
        s.life.advance(120s);
        QCOMPARE(s.peer.signOuts, 1);
        QVERIFY(s.stays({}, QByteArray(64, '2')));
    }

    // Given up without a request.
    void P10_otherServer() {
        struct : FakeServer, SignOutPeer {
        } server;
        FakeClock clock;
        DesktopApplication desktop(server, clock);
        for (int round : {1, 2}) {
            server.replies = {negotiatedLogin(), TransportFailure{}};
            server.loginReplies = {loginSuccess()};
            QVERIFY(desktop.connectToServer("http://127.0.0.1"));
            desktop.login()->signIn(selection(), secret());
            server.loginReplies = {loginAgain()};
            if (round == 1)
                QCOMPARE(desktop.login()->renew(secret()), Renewal::Renewed);
            else
                desktop.login()->invalidateSession(); // would end an earlier session at once
            desktop.connection()->transportLost();
        }
        QCOMPARE(server.signOuts + server.signOutsCancelled, 0);
    }
    void P10_destroyed() {
        for (const bool running : {false, true}) {
            Session s;
            auto model = s.own();
            s.server.loginReplies = {loginAgain()};
            QCOMPARE(model->renew(secret()), Renewal::Renewed);
            s.life.advance(running ? 60s : 59s);
            model.reset();
            s.life.advance(120s);
            QCOMPARE(s.peer.signOuts, int(running));
            QCOMPARE(s.peer.signOutsCancelled, int(running));
            if (running)
                s.peer.signOutLate(s.peer.signOutReply(200));
        }
    }

    // The port takes one sign-out at a time.
    void P11_ownOut() {
        Session s;
        QVERIFY2(s.again(), "No second sign-in");
        s.peer.signOutBearer = bearerAgain();
        s.login.signOut();
        s.life.advance(60s);
        QCOMPARE(s.peer.signOuts, 1);
        s.peer.signOutBearer = timerAuthorization();
        QVERIFY(s.answer(503));
        QCOMPARE(s.peer.signOuts, 2);
        QVERIFY(s.answer(200));
        s.life.advance(120s);
        QCOMPARE(s.peer.signOuts, 2);
    }
    void P11_earlierOut() {
        Session s;
        QVERIFY2(s.again(), "No second sign-in");
        s.life.advance(60s);
        QCOMPARE(s.peer.signOuts, 1);
        s.peer.signOutBearer = bearerAgain();
        s.login.signOut();
        QCOMPARE(s.peer.signOutsCancelled, 1);
        QCOMPARE(s.peer.signOuts, 2);
        s.peer.signOutLate(s.peer.signOutReply(200));
        QVERIFY(s.stays("overlay.running", QByteArray(64, '1')));
        QVERIFY(s.answer(200));
        s.life.advance(120s);
        QVERIFY(s.ended());
        QCOMPARE(s.peer.signOuts, 2);
    }

    // Neither password, name nor earlier token in a property, a message or a later request.
    void P12_noTrace() {
        messages.clear();
        const auto previous = qInstallMessageHandler(capture);
        const auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });
        Session s;
        int looks = 0, traces = 0;
        const auto count = [&](const QString &text) {
            for (const auto &trace : {secret(), selection(), QString(token())})
                traces += text.contains(trace);
        };
        const auto look = [&] {
            ++looks;
            const auto *meta = s.login.metaObject();
            for (int i = 0; i < meta->propertyCount(); ++i)
                count(meta->property(i).read(&s.login).toString());
        };
        connect(&s.login, &LoginModel::changed, this, look);
        connect(&s.login, &LoginModel::renewed, this, look);
        s.enter();
        for (const char *answer : {"403", "lost"}) {
            s.server.loginReplies = {loginAnswer(answer)};
            s.login.renew(secret());
            look();
        }
        QVERIFY2(s.renew(), "No second sign-in");
        QCOMPARE(logins(s.server), 4);
        const auto sent = s.server.calls.size();
        s.life.advance(60s);
        s.connection.transportLost();
        QVERIFY(s.server.calls.size() > sent);
        for (const auto &call : s.server.calls.mid(sent))
            count(call.path + QString::fromUtf8(call.body));
        s.peer.signOutBearer = bearerAgain();
        s.login.signOut();
        QVERIFY(s.answer(200) && s.ended());
        QCOMPARE(s.peer.signOuts, 2);
        count(messages.join('\n'));
        QVERIFY(looks > 5 && traces == 0);
    }

    // From four minutes on a card asks first.
    void P13_time_data() {
        QTest::addColumn<bool>("again");
        QTest::newRow("sign-in") << false;
        QTest::newRow("second password") << true;
    }
    void P13_time() {
        QFETCH(bool, again);
        Session s;
        s.enter();
        if (again) {
            s.life.advance(4min);
            QVERIFY(s.renew());
        }
        s.life.advance(239'999ms);
        QVERIFY(s.login.fresh());
        s.life.advance(1ms);
        QVERIFY(!s.login.fresh());
    }

    void D34_noSecretsInDiagnostics() {
        const auto previous = qInstallMessageHandler(capture);
        for (const TransportResult &result :
             QList<TransportResult>{loginSuccess(), loginRefused(), TransportFailure{}}) {
            Session s;
            s.start(result);
            s.submit();
        }
        qInstallMessageHandler(previous);
        for (const auto &message : std::as_const(messages)) {
            QVERIFY(!message.contains(secret()));
            QVERIFY(!message.contains(QString::fromLatin1(token())));
        }
    }
};

QTEST_GUILESS_MAIN(DesktopLoginTests)
#include "desktop_login_tests.moc"
