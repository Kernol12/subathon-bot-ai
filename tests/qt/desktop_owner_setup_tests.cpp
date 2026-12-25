// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001B (#1187): initial-owner setup against the in-process fake api.v1 server.
// Rows D01-D09 of the #1187 case table; D03's wire headers and D10 are in
// desktop_transport_tests.cpp. Expected values come from http-api-owner-setup-v1 (OS),
// http-api-login-v1 and http-api-v1. Every value is synthetic and built at run time.
#include "desktop_client_fake_server.hpp"
#include "subathon/desktop/desktop_application.hpp"
#include "subathon/desktop/owner_setup_model.hpp"

#include <QMetaProperty>
#include <QTest>

#include <algorithm>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using namespace std::chrono_literals;
using State = OwnerSetupModel::State;

namespace {

const QString kSetupCapability = QStringLiteral("api.owner-setup.v1");
const QString kLoginCapability = QStringLiteral("api.login.v1");
const QString kSetupPath = QStringLiteral("/api/v1/owner-setup");

QString setupCode() { return QString(26, QLatin1Char('0')); }
QString username() { return QString(8, QLatin1Char('u')); }
QString password() { return QString(8, QLatin1Char('p')); }

QStringList shownCodes() {
    QStringList codes;
    for (const auto &code : recoveryCodes())
        codes.append(QString::fromLatin1(code));
    return codes;
}

struct Session {
    FakeServer server;
    FakeClock clock, wake;
    ConnectionModel connection{server, {}, {2s, 15}, clock};
    LoginModel login{connection, server, wake, [this] { return wake.now(); }};
    OwnerSetupModel setup{connection, server};

    void start(TransportResult result,
               const QStringList &capabilities = {kLoginCapability, kSetupCapability}) {
        server.replies = {negotiatedWith(capabilities)};
        server.setupReplies = {result};
        connection.start();
    }

    void submit() { setup.submit(setupCode(), username(), password()); }

    qsizetype setupCalls() const {
        return std::count_if(server.calls.begin(), server.calls.end(),
                             [](const FakeServer::Call &call) { return call.path == kSetupPath; });
    }

    // One request was sent; the outcome shows no codes and login stays offered (OS l.156).
    void checkOutcome(State expected, const QString &label) {
        QCOMPARE(server.calls.size(), 2);
        QCOMPARE(server.calls.last().path, kSetupPath);
        QCOMPARE(setup.state(), expected);
        QCOMPARE(setup.labelId(), label);
        QVERIFY(setup.recoveryCodes().isEmpty());
        QVERIFY(login.canSignIn());
    }
};

QString propertyText(const QVariant &value) {
    if (value.typeId() == QMetaType::QStringList)
        return value.toStringList().join(u',');
    return value.toString();
}

// No readable property holds the password, the setup code or a recovery code.
void checkNoSecrets(const QObject &object) {
    QStringList secrets{password(), setupCode()};
    secrets.append(shownCodes());
    const auto *meta = object.metaObject();
    for (int i = 0; i < meta->propertyCount(); ++i) {
        const auto property = meta->property(i);
        const QString text = propertyText(property.read(&object));
        for (const auto &secret : std::as_const(secrets))
            QVERIFY2(!text.contains(secret), property.name());
    }
}

QStringList messages;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    messages.append(message);
}

} // namespace

class DesktopOwnerSetupTests : public QObject {
    Q_OBJECT

  private slots:
    // D01: without the capability the setup step is hidden (H l.90-91; OS l.54).
    void D01_hiddenWithoutCapability_data() {
        QTest::addColumn<QStringList>("capabilities");
        QTest::newRow("login-only") << QStringList{kLoginCapability};
        QTest::newRow("near-miss") << QStringList{kLoginCapability, "api.owner-setup.v10"};
        QTest::newRow("none") << QStringList{};
    }

    void D01_hiddenWithoutCapability() {
        QFETCH(QStringList, capabilities);
        Session s;
        s.start(setupSuccess(), capabilities);
        QCOMPARE(s.connection.state(), ConnectionState::Connected);
        QVERIFY(!s.connection.hasCapability(kSetupCapability));
        QVERIFY(!s.setup.canSetUp());
        QVERIFY(s.setup.labelId().isEmpty());
        s.submit();
        QCOMPARE(s.server.calls.size(), 1);
        QCOMPARE(s.setup.state(), State::Idle);
        QVERIFY(s.setup.recoveryCodes().isEmpty());
        QCOMPARE(s.login.canSignIn(), capabilities.contains(kLoginCapability));

        // The same negotiation with the capability added offers setup.
        Session twin;
        twin.start(setupSuccess(), capabilities + QStringList{kSetupCapability});
        QVERIFY(twin.connection.hasCapability(kSetupCapability));
        QVERIFY(twin.setup.canSetUp());
    }

    // D01: before a negotiated connection nothing is offered or sent.
    void D01_notConnected() {
        Session s;
        QCOMPARE(s.connection.state(), ConnectionState::Connecting);
        QVERIFY(!s.setup.canSetUp());
        s.submit();
        QCOMPARE(s.server.calls.size(), 0);
        QCOMPARE(s.setup.state(), State::Idle);
    }

    // D02: setup and login are both offered; only the negotiation is sent (OS l.155-156).
    void D02_offeredNextToLogin() {
        Session s;
        s.start(setupSuccess());
        QVERIFY(s.setup.canSetUp());
        QVERIFY(s.login.canSignIn());
        QCOMPARE(s.setup.state(), State::Idle);
        QVERIFY(s.setup.labelId().isEmpty());
        QCOMPARE(s.server.calls.size(), 1);
        QCOMPARE(s.server.calls.first().path, QStringLiteral("/api/v1/negotiate"));

        // The composed application offers the same step next to login.
        FakeServer server;
        FakeClock clock;
        server.replies = {negotiatedWith({kLoginCapability, kSetupCapability})};
        DesktopApplication desktop(server, clock);
        QVERIFY(desktop.connectToServer("https://example.invalid"));
        QVERIFY(desktop.ownerSetup());
        QCOMPARE(desktop.property("ownerSetup").value<QObject *>(),
                 static_cast<QObject *>(desktop.ownerSetup()));
        QVERIFY(desktop.ownerSetup()->canSetUp());
        QVERIFY(desktop.login()->canSignIn());
        QCOMPARE(server.calls.size(), 1);
    }

    // D03: one POST with exactly the three members (OS l.44-46, l.62-64).
    void D03_exactRequest() {
        Session s;
        s.start(setupSuccess());
        s.submit();
        QCOMPARE(s.server.calls.size(), 2);
        const auto &call = s.server.calls.last();
        QCOMPARE(call.path, kSetupPath);
        const auto document = QJsonDocument::fromJson(call.body);
        QVERIFY(document.isObject());
        const auto sent = document.object();
        QCOMPARE(sent.keys(), (QStringList{"password", "setup_code", "username"}));
        QCOMPARE(sent.value("setup_code").toString(), setupCode());
        QCOMPARE(sent.value("username").toString(), username());
        QCOMPARE(sent.value("password").toString(), password());
        for (const QByteArray key : {"\"setup_code\"", "\"username\"", "\"password\""})
            QCOMPARE(call.body.count(key), 1);
    }

    // D04: 200 with 8 codes: shown once, then gone; login of #412 follows (OS l.126-134).
    void D04_codesShownOnceThenLogin() {
        Session s;
        s.start(setupSuccess());
        s.submit();
        QCOMPARE(s.server.calls.size(), 2);
        QCOMPARE(s.setup.state(), State::Completed);
        QCOMPARE(s.setup.labelId(), QStringLiteral("owner_setup.codes"));
        QCOMPARE(s.setup.recoveryCodes(), shownCodes());
        QVERIFY(!s.setup.canSetUp());

        s.setup.acknowledgeCodes();
        QVERIFY(s.setup.recoveryCodes().isEmpty());
        QCOMPARE(s.setup.state(), State::Completed);
        QCOMPARE(s.setup.labelId(), QStringLiteral("owner_setup.completed"));
        QVERIFY(!s.setup.canSetUp());
        s.setup.acknowledgeCodes();
        QVERIFY(s.setup.recoveryCodes().isEmpty());
        s.submit();
        QCOMPARE(s.server.calls.size(), 2);

        QVERIFY(s.login.canSignIn());
        s.server.loginReplies = {loginSuccess()};
        s.login.signIn(username(), password());
        QCOMPARE(s.server.calls.size(), 3);
        QCOMPARE(s.server.calls.last().path, QStringLiteral("/api/v1/login"));
        QCOMPARE(s.login.state(), LoginModel::State::SignedIn);
    }

    // D05: a malformed 200 is rejected; each row has exactly one defect (OS l.126-128, S02).
    void D05_malformedResult_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<QByteArrayList>("types");
        const QByteArrayList json{"Content-Type: application/json"};
        const auto codes = recoveryCodes();
        const auto valid = setupResult(codes);
        const auto withLast = [&](const QByteArray &code) {
            auto changed = codes;
            changed.last() = code;
            return setupResult(changed);
        };
        QTest::newRow("seven") << setupResult(codes.mid(0, 7)) << json;
        QTest::newRow("nine") << setupResult(codes + QList<QByteArray>{QByteArray(26, '8')})
                              << json;
        QTest::newRow("repeated") << withLast(codes.at(6)) << json;
        QTest::newRow("short") << withLast(QByteArray(25, '7')) << json;
        QTest::newRow("long") << withLast(QByteArray(27, '7')) << json;
        QTest::newRow("lower-case") << withLast(QByteArray(26, 'a')) << json;
        for (const char symbol : {'I', 'L', 'O', 'U'})
            QTest::addRow("symbol-%c", symbol) << withLast(QByteArray(26, symbol)) << json;
        QTest::newRow("non-string")
            << QByteArray(valid).replace('"' + codes.last() + '"', "7") << json;
        QTest::newRow("extra") << (valid.chopped(1) + ",\"extra\":0}") << json;
        QTest::newRow("wrong-member")
            << QByteArray(valid).replace("recovery_codes", "recovery_code") << json;
        QTest::newRow("duplicate") << (valid.chopped(1) + "," + valid.mid(1)) << json;
        QTest::newRow("not-array")
            << QJsonDocument(QJsonObject{{"recovery_codes", QString::fromLatin1(codes.first())}})
                   .toJson(QJsonDocument::Compact)
            << json;
        QTest::newRow("type-absent") << valid << QByteArrayList{};
        QTest::newRow("near-media") << valid << QByteArrayList{"Content-Type: application/jsonp"};
    }

    void D05_malformedResult() {
        QFETCH(QByteArray, body);
        QFETCH(QByteArrayList, types);
        Session s;
        s.start(reply(200, body, {}, types));
        s.submit();
        s.checkOutcome(State::Failed, QStringLiteral("owner_setup.failed"));
    }

    // D06: every refusal is 503 unavailable with one label; both steps stay offered (OS l.138-142).
    void D06_unavailable_data() {
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("compact") << compactExample("owner-setup-refused.json");
        QTest::newRow("indented") << example("owner-setup-refused.json");
    }

    void D06_unavailable() {
        QFETCH(QByteArray, body);
        Session s;
        s.start(reply(503, body));
        s.submit();
        s.checkOutcome(State::Unavailable, QStringLiteral("owner_setup.unavailable"));
        QVERIFY(s.setup.canSetUp());
    }

    // D07: the public guard's 403 and the other pre-host failures are failures (OS l.162-167).
    void D07_refused_data() {
        QTest::addColumn<int>("status");
        QTest::addColumn<QByteArray>("body");
        QTest::newRow("403") << 403 << compactExample("failure-not-authorized.json");
        QTest::newRow("400") << 400 << example("failure-invalid-json.json");
        QTest::newRow("404") << 404 << example("failure-not-found.json");
        QTest::newRow("413") << 413 << example("failure-resource-limit.json");
    }

    void D07_refused() {
        QFETCH(int, status);
        QFETCH(QByteArray, body);
        Session s;
        s.start(reply(status, body));
        s.submit();
        s.checkOutcome(State::Failed, QStringLiteral("owner_setup.failed"));
    }

    // D08: no answer: no codes and no automatic retry; the code may be used (OS l.51-53,
    // l.151-154).
    void D08_noAnswer() {
        Session s;
        s.start(TransportFailure{});
        s.submit();
        s.clock.advance(60s);
        QCOMPARE(s.setupCalls(), 1);
        QCOMPARE(s.setup.state(), State::NoAnswer);
        QCOMPARE(s.setup.labelId(), QStringLiteral("owner_setup.no_answer"));
        QVERIFY(s.setup.recoveryCodes().isEmpty());
    }

    // D09: after each outcome no model keeps the password, the code or a recovery code (OS l.133).
    void D09_noSecretRetained_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("success") << 0;
        QTest::newRow("unavailable") << 1;
        QTest::newRow("refused") << 2;
        QTest::newRow("malformed") << 3;
        QTest::newRow("no-answer") << 4;
    }

    void D09_noSecretRetained() {
        QFETCH(int, kind);
        const QList<TransportResult> results{
            setupSuccess(), setupRefused(),
            reply(403, compactExample("failure-not-authorized.json")),
            reply(200, setupResult(recoveryCodes().mid(0, 7))), TransportFailure{}};
        const QList<State> outcomes{State::Completed, State::Unavailable, State::Failed,
                                    State::Failed, State::NoAnswer};
        messages.clear();
        const auto previous = qInstallMessageHandler(capture);
        Session s;
        s.start(results.at(kind));
        s.submit();
        qInstallMessageHandler(previous);
        QCOMPARE(s.setupCalls(), 1);
        QCOMPARE(s.setup.state(), outcomes.at(kind));
        if (kind == 0) {
            QCOMPARE(s.setup.recoveryCodes().size(), 8);
            s.setup.acknowledgeCodes();
        }
        checkNoSecrets(s.setup);
        checkNoSecrets(s.login);
        checkNoSecrets(s.connection);
        for (const auto &message : std::as_const(messages)) {
            QVERIFY(!message.contains(password()));
            QVERIFY(!message.contains(setupCode()));
        }
    }

    // D09: losing the connection wipes codes that are still shown (issue Goal, #430 boundary).
    void D09_codesWipedOnDisconnect() {
        Session s;
        s.start(setupSuccess());
        s.submit();
        QCOMPARE(s.setup.recoveryCodes(), shownCodes());
        s.server.replies = {TransportFailure{}};
        s.connection.transportLost();
        QVERIFY(s.connection.state() != ConnectionState::Connected);
        QVERIFY(s.setup.recoveryCodes().isEmpty());
        QVERIFY(s.setup.labelId() != u"owner_setup.codes");
        checkNoSecrets(s.setup);
    }
};

QTEST_GUILESS_MAIN(DesktopOwnerSetupTests)
#include "desktop_owner_setup_tests.moc"
