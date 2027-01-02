// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001. A synthetic HTTP/1.1 peer on the test thread, driven by the transport's
// nested event loop. Each connection carries one request and one complete reply.
#include "../../desktop/src/elements_setup_http.hpp"
#include "../../desktop/src/overlay_links_http.hpp"
#include "../../desktop/src/rules_setup_http.hpp"
#include "../../desktop/src/sign_out_http.hpp"
#include "../../desktop/src/time_setup_http.hpp"
#include "../../desktop/src/twitch_setup_http.hpp"
#include "desktop_client_fake_server.hpp"
#include "desktop_elements_fixture.hpp"
#include "desktop_guided_setup_fixture.hpp"
#include "desktop_milestone_view_fixture.hpp"
#include "desktop_restore_fixture.hpp"
#include "desktop_review_fixture.hpp"
#include "desktop_rules_setup_fixture.hpp"
#include "desktop_time_setup_fixture.hpp"
#include "desktop_timer_view_fixture.hpp"
#include "desktop_twitch_setup_fixture.hpp"
#include "subathon/desktop/desktop_application.hpp"
#include "subathon/desktop/http_transport.hpp"
#include "subathon/desktop/owner_setup_model.hpp"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QMultiMap>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

using namespace subathon::desktop;
using namespace subathon::desktop::test;
using namespace std::chrono_literals;

namespace {

struct Request {
    QByteArray line;
    QMultiMap<QByteArray, QByteArray> fields;
    QByteArray body;
};

QByteArray response(const HttpReply &reply) {
    QByteArray bytes = "HTTP/1.1 " + QByteArray::number(reply.status) + " Test\r\n";
    for (const auto &[name, value] : reply.headers)
        bytes += name + ": " + value + "\r\n";
    return bytes + "Connection: close\r\nContent-Length: " + QByteArray::number(reply.body.size()) +
           "\r\n\r\n" + reply.body;
}

class Peer : public QTcpServer {
  public:
    QList<Request> requests;
    QList<HttpReply> answers; // no answer keeps the connection open
    std::function<void()> beforeAnswer;

    Peer() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (hasPendingConnections()) {
                auto *socket = nextPendingConnection();
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                read(socket);
            }
        });
    }

    bool start() { return listen(QHostAddress::LocalHost, 0); }
    QUrl origin() const { return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(serverPort())); }

    void read(QTcpSocket *socket) {
        const auto bytes = socket->peek(socket->bytesAvailable());
        const auto end = bytes.indexOf("\r\n\r\n");
        if (end < 0)
            return;
        auto lines = bytes.left(end).split('\n');
        Request request;
        request.line = lines.takeFirst().chopped(1);
        for (const auto &line : std::as_const(lines)) {
            const auto colon = line.indexOf(':');
            request.fields.insert(line.left(colon).toLower(), line.mid(colon + 1).trimmed());
        }
        const auto length = request.fields.value("content-length").toLongLong();
        if (bytes.size() - end - 4 < length)
            return;
        request.body = socket->readAll().mid(end + 4);
        requests.append(request);
        if (beforeAnswer)
            beforeAnswer();
        if (!answers.isEmpty()) {
            socket->write(response(answers.takeFirst()));
            socket->disconnectFromHost();
        }
    }
};

// #2042: the same peer behind TLS. `http` gets the decrypted bytes and never listens itself.
class TlsPeer : public QSslServer {
  public:
    Peer http;
    int handshakes = 0; // begun, whether or not they succeed
    qint64 bytes = 0;   // stays 0 only if no decrypted byte arrived, not even a partial request
    QPointer<QSslSocket> newest; // the socket of the last handshake begun

    TlsPeer(const QSslCertificate &certificate, const QSslKey &key) {
        auto settings = QSslConfiguration::defaultConfiguration();
        settings.setLocalCertificate(certificate);
        settings.setPrivateKey(key);
        setSslConfiguration(settings);
        connect(this, &QSslServer::startedEncryptionHandshake, this, [this](QSslSocket *socket) {
            ++handshakes;
            newest = socket;
        });
        connect(this, &QTcpServer::pendingConnectionAvailable, this, [this] {
            while (auto *socket = nextPendingConnection()) {
                const auto read = [this, socket] {
                    bytes += socket->bytesAvailable();
                    http.read(socket);
                };
                connect(socket, &QTcpSocket::readyRead, this, read);
                read();
            }
        });
    }
};

// Peer stores lowercased field names and retains every occurrence. Never print
// the recorded request or a credential in an assertion diagnostic.
bool protectedEnvelope(const Request &r, const QByteArray &line, quint16 port,
                       const QByteArray &bearer = timerAuthorization()) {
    if (r.line != line || r.fields.values("authorization") != QByteArrayList{bearer} ||
        r.fields.values("host") != QByteArrayList{"127.0.0.1:" + QByteArray::number(port)})
        return false;
    const QRegularExpression conditional(QRegularExpression::anchoredPattern("if-.*"));
    for (const auto &key : r.fields.keys()) {
        if (key == "cookie" || key == "origin" || key == "x-subathon-csrf" || key == "range" ||
            conditional.match(QString::fromLatin1(key)).hasMatch())
            return false;
    }
    if (line == "GET /api/v1/timer HTTP/1.1")
        return r.body.isEmpty() && r.fields.values("content-type").isEmpty();
    return r.fields.values("content-type") == QByteArrayList{"application/json"};
}

void checkPost(const Request &request, const QByteArray &path) {
    QCOMPARE(request.line, "POST " + path + " HTTP/1.1");
    const QByteArrayList json{"application/json"};
    QCOMPARE(request.fields.values("content-type"), json);
    if (request.fields.contains("accept"))
        QCOMPARE(request.fields.values("accept"), json);
    for (const auto &name : {"origin", "x-subathon-csrf", "cookie", "authorization", "range"})
        QVERIFY2(!request.fields.contains(name), name);
    for (const auto &name : request.fields.keys())
        QVERIFY(!name.startsWith("if-"));
}

// The real port, which also counts at once what the model hands to it.
struct CountedRules : RulesSetupTransport {
    std::unique_ptr<RulesSetupTransport> real;
    int drafts = 0, saves = 0;
    explicit CountedRules(const QUrl &origin) : real(makeRulesSetupHttp(origin)) {}
    QByteArray host() const override { return real->host(); }
    void readRules(const QByteArray &bearer, Completion done) override {
        real->readRules(bearer, std::move(done));
    }
    void tryRules(const QByteArray &bearer, const QString &bits, Completion done) override {
        real->tryRules(bearer, bits, std::move(done));
    }
    void tryDraft(const QByteArray &bearer, const QByteArray &body, Completion done) override {
        ++drafts;
        real->tryDraft(bearer, body, std::move(done));
    }
    void saveDraft(const QByteArray &bearer, const QByteArray &body, Completion done) override {
        ++saves;
        real->saveDraft(bearer, body, std::move(done));
    }
    void cancelRules() override { real->cancelRules(); }
    void cancelTry() override { real->cancelTry(); }
    void cancelSave() override { real->cancelSave(); }
};
// The page with the rule of G, its requests through the real port to a peer that stays the same.
struct SizedRule {
    Peer &peer;
    const qsizetype before = peer.requests.size();
    CountedRules port{peer.origin()};
    DraftRig r;
    explicit SizedRule(Peer &shared) : peer(shared) {}
    // Tries the switch with a description of `filling` letters, answered with `later`.
    bool tryDraft(qsizetype filling, const QList<HttpReply> &later) {
        auto rule = ruleLike("737562", "Subscription or cheer");
        rule["description"] = QString(filling, 'x');
        peer.answers = QList{rulesOf("7271", {rule})} + later;
        r.model.bind(r.connection, r.login, port, &r.time);
        r.begin();
        if (!r.timeAnswer(timeReply("G")) ||
            !QTest::qWaitFor([this] { return r.model.canSwitch(); }, 2000))
            return false;
        r.model.switchRule();
        r.model.edit("100");
        r.model.submit();
        return true;
    }
    // The size of its request `nth` as the server counts it (reference HTTP §4), once it is there,
    // or -1 if it does not come.
    qsizetype arrived(int nth) {
        if (!QTest::qWaitFor([&] { return peer.requests.size() == before + nth + 1; }, 2000))
            return -1;
        const auto &sent = peer.requests.last();
        auto size =
            sent.line.size() - QByteArrayView("  HTTP/1.1").size() + 12 + 2 + sent.body.size();
        for (const auto &[name, value] : sent.fields.asKeyValueRange())
            size += name.size() + value.size() + 4;
        return size;
    }
};

QByteArray loginBody() { return compactExample("login-request.json"); }

// #1187 D03: the owner-setup public guard (OS l.47-49): X-Subathon-CSRF exactly one `1`,
// no Origin, and no credential of any kind.
void checkSetupPost(const Request &request) {
    QCOMPARE(request.line, QByteArray("POST /api/v1/owner-setup HTTP/1.1"));
    QCOMPARE(request.fields.values("content-type"), QByteArrayList{"application/json"});
    QCOMPARE(request.fields.values("x-subathon-csrf"), QByteArrayList{"1"});
    for (const auto &name : {"origin", "cookie", "authorization"})
        QVERIFY2(!request.fields.contains(name), name);
}

// Connects a composed application to the peer, which advertises login and owner setup.
bool connectWithSetup(DesktopApplication &desktop, Peer &peer) {
    return desktop.connectToServer(peer.origin().toString()) && desktop.ownerSetup() &&
           desktop.ownerSetup()->canSetUp();
}

// #1653: the token's model on the real port, put together as DesktopApplication does it. The peer
// answers each request by its route, and the commands (#1817) with `checks` in turn, as
// elementsCheck reads them, or each with `answer`. A command after the last gets no answer.
struct ElementsProgram {
    static constexpr auto kRoute = "POST /api/v1/providers/streamelements/token/check HTTP/1.1";
    QStringList checks;
    std::optional<HttpReply> answer;
    bool closes = false;
    QString state = "none 4096";
    Peer peer;
    bool listens = peer.start();
    QtHttpTransport wire{peer.origin()};
    QTimerClock retry, wake;
    FakeClock session;
    std::unique_ptr<SignOutTransport> leaving = makeSignOutHttp(peer.origin(), 5000ms);
    ConnectionModel connection{wire, {}, default_retry_policy(), retry};
    LoginModel login{connection, wire, session, [this] { return session.now(); }};
    std::unique_ptr<ElementsSetupTransport> http;
    ElementsSetupModel model{wake, [] {
                                 return std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch());
                             }};

    // Signs in and waits for the first state.
    bool start(std::chrono::milliseconds timeout = 5000ms) {
        peer.beforeAnswer = [this] {
            const auto &line = peer.requests.last().line;
            const bool command = line.startsWith("POST /api/v1/providers/");
            if (command && checks.isEmpty() && closes)
                peer.findChildren<QTcpSocket *>().last()->disconnectFromHost();
            peer.answers.clear();
            if (!command || answer || !checks.isEmpty())
                peer.answers << (command && answer ? *answer
                                 : command ? std::get<HttpReply>(elementsCheck(checks.takeFirst()))
                                 : line.contains("/negotiate")
                                     ? negotiatedWith({"api.login.v1", kElements})
                                 : line.contains("/login") ? loginSuccess()
                                                           : elementsState(state));
        };
        http = makeElementsSetupHttp(peer.origin(), timeout);
        if (!http)
            return false;
        model.bind(connection, login, *http);
        connection.start();
        login.signIn(QString(8, 'u'), QString(8, 'p'));
        return QTest::qWaitFor([this] { return model.ready(); }, 2000);
    }
    // Sends the token as the first request, and waits for the messages at the end.
    bool send(const QStringList &messages) {
        model.enter();
        model.save(QString(40, 'x'));
        if (!QTest::qWaitFor([this] { return posts() != 0; }, 2000) || posts() < 1) {
            qWarning("The first request does not go to the check");
            return false;
        }
        return QTest::qWaitFor([&] { return model.messageIds() == messages; }, 5000);
    }
    // -1: one went to another route.
    int posts() const {
        for (const auto &request : peer.requests)
            if (request.line.startsWith("POST /api/v1/providers/") && request.line != kRoute)
                return -1;
        return int(std::ranges::count(peer.requests, QByteArray(kRoute), &Request::line));
    }
    bool isRead(Request request, const QByteArray &bearer = timerAuthorization()) const {
        if (!request.body.isEmpty() || request.fields.contains("content-type"))
            return false;
        request.fields.insert("content-type", "application/json"); // the rest as for a POST
        return protectedEnvelope(request, "GET /api/v1/providers/streamelements/setup HTTP/1.1",
                                 peer.serverPort(), bearer);
    }
};

// #1698: the same for the Twitch setup, with the peer, the connection and the login of above. Its
// three commands (#1702) get the same `answer`.
struct TwitchProgram : ElementsProgram {
    static constexpr auto kRead = "GET /api/v1/providers/twitch/setup HTTP/1.1";
    static constexpr auto kEnter = "POST /api/v1/providers/twitch/application HTTP/1.1";
    std::unique_ptr<TwitchSetupTransport> http;
    TwitchSetupModel model{wake, [] {
                               return std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch());
                           }};

    // Signs in and waits for the first state.
    bool start(std::chrono::milliseconds timeout = 5000ms) {
        peer.beforeAnswer = [this] {
            const auto &line = peer.requests.last().line;
            const bool enter = line.startsWith("POST /api/v1/providers/twitch/");
            if (enter && closes)
                peer.findChildren<QTcpSocket *>().last()->disconnectFromHost();
            peer.answers.clear();
            if (!enter || answer)
                peer.answers << (enter ? *answer
                                 : line.contains("/negotiate")
                                     ? negotiatedWith({"api.login.v1", kTwitch})
                                 : line.contains("/login") ? loginSuccess()
                                                           : reply(200, twitchSetup(state)));
        };
        http = makeTwitchSetupHttp(peer.origin(), timeout);
        if (!http)
            return false;
        model.bind(connection, login, *http);
        connection.start();
        login.signIn(QString(8, 'u'), QString(8, 'p'));
        return QTest::qWaitFor([this] { return model.ready(); }, 2000);
    }
    // Sends an application and waits for the messages after it.
    bool send(const QStringList &messages) {
        model.enter();
        model.save(QString(30, 'i'), QString(40, 'x'));
        return QTest::qWaitFor([&] { return model.messageIds() == messages; }, 5000);
    }
    // The request at `index` is an exact read.
    bool isRead(qsizetype index) const {
        auto request = peer.requests.value(index);
        if (!request.body.isEmpty() || request.fields.contains("content-type"))
            return false;
        request.fields.insert("content-type", "application/json"); // the rest as for a POST
        return protectedEnvelope(request, kRead, peer.serverPort());
    }
    // The one application sent is the exact request, and the read directly after it too.
    bool sentOnce() const {
        QList<qsizetype> sent;
        for (qsizetype i = 0; i < peer.requests.size(); ++i)
            if (peer.requests[i].line == kEnter)
                sent << i;
        if (sent.size() != 1)
            return false;
        const auto &request = peer.requests[sent[0]];
        return protectedEnvelope(request, kEnter, peer.serverPort()) &&
               request.body == twitchBody("4096", QByteArray(30, 'i'), QByteArray(40, 'x')) &&
               request.fields.values("content-length") ==
                   QByteArrayList{QByteArray::number(request.body.size())} &&
               isRead(sent[0] + 1);
    }
    // Presses "start", "replace" or "finish" and waits for the messages.
    bool link(const QString &press, const QStringList &messages) {
        if (press == u"finish")
            model.paste(), model.finish(kPasted);
        else
            press == u"start" ? model.start() : model.replaceAccount();
        return QTest::qWaitFor([&] { return model.messageIds() == messages; }, 5000);
    }
    // Where the requests with this line are.
    QList<qsizetype> sent(const QByteArray &line) const {
        QList<qsizetype> found;
        for (qsizetype i = 0; i < peer.requests.size(); ++i)
            if (peer.requests[i].line == line)
                found << i;
        return found;
    }
};

} // namespace

class DesktopTransportTests : public QObject {
    Q_OBJECT

    QTemporaryDir certificates_; // #2042: made for this run, removed with it

    QSslCertificate certificate(const QString &name) const {
        return QSslCertificate::fromPath(certificates_.filePath(name + ".pem")).value(0);
    }

  private slots:
    // #2042: two test CAs, and two server certificates that the CA "trusted" signs.
    void initTestCase() {
#ifdef Q_OS_WIN
        // Qt prefers OpenSSL where it is installed. A usual Windows computer has only Schannel.
        QVERIFY(QSslSocket::setActiveBackend(QStringLiteral("schannel")));
#endif
        QVERIFY(certificates_.isValid());
        QFile settings(certificates_.filePath("openssl.cnf"));
        QVERIFY(settings.open(QIODevice::WriteOnly));
        settings.write("[req]\ndistinguished_name = dn\n[dn]\n");
        settings.close();
        const QStringList ca{"basicConstraints=critical,CA:TRUE", "keyUsage=critical,keyCertSign"};
        const QStringList server{"basicConstraints=critical,CA:FALSE",
                                 "keyUsage=critical,digitalSignature,keyEncipherment",
                                 "extendedKeyUsage=serverAuth"};
        const QList<std::pair<QString, QStringList>> wanted{
            {"trusted", ca},
            {"other", ca},
            {"address", server + QStringList{"subjectAltName=IP:127.0.0.1"}},
            {"name", server + QStringList{"subjectAltName=DNS:wrong.invalid"}}};
        for (const auto &[name, extensions] : wanted) {
            QStringList arguments{"req",     "-x509",       "-config", "openssl.cnf",
                                  "-newkey", "rsa:2048",    "-nodes",  "-sha256",
                                  "-days",   "2",           "-subj",   "/CN=" + name,
                                  "-keyout", name + ".key", "-out",    name + ".pem"};
            for (const auto &extension : extensions)
                arguments << "-addext" << extension;
            if (extensions != ca)
                arguments << "-CA" << "trusted.pem" << "-CAkey" << "trusted.key";
            QProcess openssl;
            openssl.setWorkingDirectory(certificates_.path());
            openssl.start("openssl", arguments);
            QVERIFY2(openssl.waitForFinished(20000), qPrintable(openssl.errorString()));
            QCOMPARE(openssl.exitCode(), 0);
            QVERIFY(!certificate(name).isNull());
        }
    }

    void B_guidedSetup_data() {
        QTest::addColumn<bool>("trial");
        QTest::newRow("status") << false;
        QTest::newRow("trial") << true;
    }
    void B_guidedSetup() {
        QFETCH(bool, trial);
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {setupCapabilities(!trial, trial), loginSuccess(),
                        trial ? trialSample() : setupSample()};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        if (trial) {
            QVERIFY(desktop.guidedSetup() && desktop.guidedSetup()->offered());
            desktop.guidedSetup()->submit();
        }
        QVERIFY(QTest::qWaitFor([&] { return peer.requests.size() >= 3; }, 2000));
        QCOMPARE(peer.requests.size(), 3);
        const auto &r = peer.requests.at(2);
        QVERIFY(r.line == (trial ? "POST /api/v1/setup/trial HTTP/1.1"
                                 : "GET /api/v1/setup/status HTTP/1.1"));
        QVERIFY(r.fields.values("authorization") == QByteArrayList{timerAuthorization()});
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        QVERIFY(trial ? r.fields.values("content-type") == QByteArrayList{"application/json"}
                      : !r.fields.contains("content-type"));
        QVERIFY(trial ? r.body == R"({"bits":"100"})" : r.body.isEmpty());
        for (auto key : {"origin", "x-subathon-csrf", "cookie", "range", "idempotency-key",
                         "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
        for (const auto &key : r.fields.keys())
            QVERIFY(!key.startsWith("if-"));
    }

    // #1762: the time settings are read by the program itself.
    void TimeZ5_read() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kTime}), loginSuccess(), timeReply("G")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QCOMPARE(desktop.connection()->capabilities(), (QStringList{"api.login.v1", kTime}));
        QVERIFY(QTest::qWaitFor([&] { return peer.requests.size() >= 3; }, 2000));
        QCOMPARE(peer.requests.size(), 3);
        auto r = peer.requests.at(2);
        QVERIFY(r.body.isEmpty() && !r.fields.contains("content-type"));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
        r.fields.insert("content-type", "application/json"); // the rest as for a POST
        QVERIFY(protectedEnvelope(r, "GET /api/v1/setup/time HTTP/1.1", peer.serverPort()));
    }

    // #1784: the rules are read by the program itself, but not before their page is entered.
    void RulesX1_read() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kRules}), loginSuccess(), rulesReply("G")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QCOMPARE(desktop.connection()->capabilities(), (QStringList{"api.login.v1", kRules}));
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        auto *rules = desktop.rulesSetup();
        rules->enter();
        QVERIFY(QTest::qWaitFor([&] { return !rules->rules().isEmpty(); }, 2000));
        QCOMPARE(peer.requests.size(), 3);
        auto r = peer.requests.at(2);
        QVERIFY(r.body.isEmpty() && !r.fields.contains("content-type"));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
        r.fields.insert("content-type", "application/json"); // the rest as for a POST
        QVERIFY(protectedEnvelope(r, "GET /api/v1/setup/rules HTTP/1.1", peer.serverPort()));
    }

    // #1515 AX: the same for the saved milestones.
    void MilestonesAX_read() {
        Peer peer;
        QVERIFY(peer.start());
        const QStringList both{"api.login.v1", "api.setup-milestones.v1"};
        peer.answers = {negotiatedWith(both), loginSuccess(), targetsReply("G")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QCOMPARE(desktop.connection()->capabilities(), both);
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        auto *targets = desktop.milestoneSetup();
        targets->enter();
        QVERIFY(QTest::qWaitFor([&] { return !targets->display().isEmpty(); }, 2000));
        QCOMPARE(targets->display()["names"].toStringList(), (QStringList{"First", ""}));
        QCOMPARE(peer.requests.size(), 3);
        auto r = peer.requests.at(2);
        QVERIFY(r.body.isEmpty() && !r.fields.contains("content-type"));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
        r.fields.insert("content-type", "application/json"); // the rest as for a POST
        QVERIFY(protectedEnvelope(r, "GET /api/v1/setup/milestones HTTP/1.1", peer.serverPort()));
    }

    // #1878 AX: a restored event is read and continued by the program itself.
    void RestoreAX_continue() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kRestore}), loginSuccess(),
                        reply(200, example("restore-review.json")),
                        reply(200, example("restore-continued.json")), negotiatedLogin()};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        checkPost(peer.requests[0], "/api/v1/negotiate");
        checkPost(peer.requests[1], "/api/v1/login");
        auto *restore = desktop.restore();
        restore->enter();
        QCOMPARE(restore->statusId(), "overlay.running");
        QVERIFY(QTest::qWaitFor([&] { return restore->canAsk(); }, 2000));
        bool done = false;
        connect(restore, &RestoreModel::changed, &peer,
                [&] { done |= restore->statusId() == u"restore.done"; });
        restore->ask();
        restore->confirm();
        restore->confirm();
        QVERIFY(QTest::qWaitFor([&] { return !restore->offered(); }, 2000));
        QVERIFY(done);
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QCOMPARE(peer.requests.size(), 5);
        checkPost(peer.requests[4], "/api/v1/negotiate");
        auto read = peer.requests[2], write = peer.requests[3];
        QVERIFY(read.body.isEmpty() && !read.fields.contains("content-type"));
        QVERIFY(write.body == compactExample("restore-continue.json"));
        read.fields.insert("content-type", "application/json"); // the rest as for a POST
        const auto port = peer.serverPort();
        QVERIFY(protectedEnvelope(read, "GET /api/v1/restore/review HTTP/1.1", port));
        QVERIFY(protectedEnvelope(write, "POST /api/v1/restore/continue HTTP/1.1", port));
        for (const auto &r : {read, write}) {
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
        }
    }

    // #416 AX: the review list is a read by POST.
    void ReviewAX_read() {
        Peer peer;
        QVERIFY(peer.start());
        const QStringList both{"api.login.v1", kReview};
        peer.answers = {negotiatedWith(both), loginSuccess(), reply(200, kHeldG.toUtf8())};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QCOMPARE(desktop.connection()->capabilities(), both);
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        desktop.review()->enter();
        QVERIFY(QTest::qWaitFor([&] { return desktop.review()->rows().size() == 2; }, 2000));
        QCOMPARE(peer.requests.size(), 3);
        const auto &r = peer.requests.at(2);
        QVERIFY(protectedEnvelope(r, "POST /api/v1/review/list HTTP/1.1", peer.serverPort()));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        QCOMPARE(r.body, R"({"after_receipt_id":null})");
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // #1677 A1: several previews in one read, and only once a person asks for them.
    void ReviewA1_several() {
        Peer peer;
        QVERIFY(peer.start());
        const QStringList known{"api.login.v1", kReview, "api.review-previews.v1"};
        const QString none(64, '0'), one(64, '1'); // the revisions of the two
        peer.answers = {
            negotiatedWith({known[0], known[1], "api.review-previews.v10", known[2]}),
            loginSuccess(),
            reply(200,
                  heldPage({held("0 1", "cheer", "250"), held("1 2", "cheer", "250")}).toUtf8()),
            reply(200, QString(R"({"items":[%1,%2]})")
                           .arg(previewReady(), rejectReady({}, true, "1 2").replace(none, one))
                           .toUtf8())};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.connection()->capabilities(), known);
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        auto *review = desktop.review();
        review->enter();
        QVERIFY(QTest::qWaitFor([&] { return review->rows().size() == 2; }, 2000));
        QVERIFY(QMetaObject::invokeMethod(review, "startMany"));
        review->openPreview(0); // what the page does not offer now does nothing
        review->previewReject(1);
        for (const bool rejects : {true, false})
            QVERIFY(QMetaObject::invokeMethod(review, "pick", Q_ARG(int, rejects ? 1 : 0),
                                              Q_ARG(bool, rejects)));
        QVERIFY(QMetaObject::invokeMethod(review, "previewMany"));
        for (const int row : {0, 1}) {
            const auto answered = [&] {
                const auto pick = review->property("picks").toList().value(row).toMap();
                return !pick["detail"].toList().isEmpty();
            };
            QVERIFY(QTest::qWaitFor(answered, 2000));
        }
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 4); // no decision
        QCOMPARE(peer.requests[2].line, "POST /api/v1/review/list HTTP/1.1");
        const auto &r = peer.requests.at(3);
        QVERIFY(protectedEnvelope(r, "POST /api/v1/review/previews HTTP/1.1", peer.serverPort()));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        const auto wanted =
            QJsonDocument::fromJson(R"({"items":[{"contribution_id":"0","receipt_id":"1",)"
                                    R"("intent":"accept"},{"contribution_id":"1",)"
                                    R"("receipt_id":"2","intent":"reject"}]})");
        QCOMPARE(QJsonDocument::fromJson(r.body), wanted);
        QCOMPARE(r.body.count(':'), 7); // no member twice
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // #2114 W: the credited support is read by POST too, and not before its page is entered.
    void CreditedW_read() {
        Peer peer;
        QVERIFY(peer.start());
        const QStringList both{"api.login.v1", "api.credited-support.v1"};
        peer.answers = {negotiatedWith(both), loginSuccess(), reply(200, heldPage({}).toUtf8())};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QCOMPARE(desktop.connection()->capabilities(), both);
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        checkPost(peer.requests[0], "/api/v1/negotiate");
        checkPost(peer.requests[1], "/api/v1/login");
        auto *credits = desktop.property("credits").value<QObject *>();
        QVERIFY(credits && QMetaObject::invokeMethod(credits, "enter"));
        const auto empty = [&] { return credits->property("statusId") == "credit.empty"; };
        QVERIFY(QTest::qWaitFor(empty, 2000));
        QVERIFY(credits->property("rows").toList().isEmpty());
        QCOMPARE(peer.requests.size(), 3);
        const auto &r = peer.requests.at(2);
        QVERIFY(protectedEnvelope(r, "POST /api/v1/support/credited HTTP/1.1", peer.serverPort()));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        QCOMPARE(r.body, R"({"after_receipt_id":null})");
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // #1599 R1: so are the refunds of a tip, and only once a person asks for them.
    void CreditedR1_history() {
        Peer peer;
        QVERIFY(peer.start());
        const QStringList known{"api.login.v1", "api.credited-support.v1", "api.support-refund.v1"};
        peer.answers = {negotiatedWith({known[0], known[1], "api.support-refund.v10", known[2]}),
                        loginSuccess(),
                        reply(200,
                              R"({"items":[{"contribution_id":"0","receipt_id":"1","kind":"tip",)"
                              R"("amount":null,"arrival_utc_ms":"1000","supporter_name":null,)"
                              R"("timed":false,"actual":{"main_added_ms":"0","debt_repaid_ms":"0",)"
                              R"("cap_loss_ms":"0","micro_points":"0"},"tip":{"amount":"4.20",)"
                              R"("currency":"EUR","settlement_reason":"unclassified",)"
                              R"("comparison_currency":"EUR","comparison_money":{"numerator":"21",)"
                              R"("denominator":"5"},"history":"unavailable"}}],)"
                              R"("next_after_receipt_id":null})"),
                        reply(200, R"({"entry":null,"resolution":null})")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.connection()->capabilities(), known);
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        checkPost(peer.requests[0], "/api/v1/negotiate");
        checkPost(peer.requests[1], "/api/v1/login");
        auto *credits = desktop.property("credits").value<QObject *>();
        QVERIFY(credits && QMetaObject::invokeMethod(credits, "enter"));
        const auto listed = [&] { return credits->property("rows").toList().size() == 1; };
        QVERIFY(QTest::qWaitFor(listed, 2000));
        QCOMPARE(peer.requests.size(), 3);
        QCOMPARE(peer.requests[2].line, "POST /api/v1/support/credited HTTP/1.1");
        QVERIFY(QMetaObject::invokeMethod(credits, "history", Q_ARG(int, 0)));
        const auto none = [&] { return credits->property("historyStatusId") == "refund.none"; };
        QVERIFY(QTest::qWaitFor(none, 2000));
        QCOMPARE(peer.requests.size(), 4);
        const auto &r = peer.requests.at(3);
        const auto line = "POST /api/v1/support/refund/history HTTP/1.1";
        QVERIFY(protectedEnvelope(r, line, peer.serverPort()));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        const QJsonObject pair{{"contribution_id", "0"}, {"receipt_id", "1"}, {"position", "0"}};
        QCOMPARE(QJsonDocument::fromJson(r.body).object(), pair);
        QCOMPARE(r.body.count(':'), 3); // no member twice
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // #1599 P1: and so is a preview of one, after the latest was read and a person asks for it.
    void CreditedP1_preview() {
        const auto machine = QLocale();
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        const auto restore = qScopeGuard([&machine] { QLocale::setDefault(machine); });
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {
            negotiatedWith({"api.login.v1", "api.credited-support.v1", "api.support-refund.v1"}),
            loginSuccess(),
            reply(200, R"({"items":[{"contribution_id":"0","receipt_id":"1","kind":"tip",)"
                       R"("amount":null,"arrival_utc_ms":"1000","supporter_name":null,)"
                       R"("timed":false,"actual":{"main_added_ms":"0","debt_repaid_ms":"0",)"
                       R"("cap_loss_ms":"0","micro_points":"0"},"tip":{"amount":"4.20",)"
                       R"("currency":"EUR","settlement_reason":"unclassified",)"
                       R"("comparison_currency":"EUR","comparison_money":{"numerator":"21",)"
                       R"("denominator":"5"},"history":"unavailable"}}],)"
                       R"("next_after_receipt_id":null})"),
            reply(200, R"({"entry":null,"resolution":null})"),
            reply(200, R"({"contribution_id":"0","receipt_id":"1","amount":"0.420",)"
                       R"("currency":"EUR","position":"0","accepted_money":{"numerator":"0",)"
                       R"("denominator":"1"},"remaining_money":{"numerator":"21",)"
                       R"("denominator":"5"},"asked":{"time":null,"units":[]},"refusal":null,)"
                       R"("status":"determined","outcome":null,"stop":null,"carry":null,)"
                       R"("expected_revision":")" +
                           QByteArray(64, '0') + R"("})")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *credits = desktop.property("credits").value<QObject *>();
        QVERIFY(credits && QMetaObject::invokeMethod(credits, "enter"));
        const auto listed = [&] { return credits->property("rows").toList().size() == 1; };
        QVERIFY(QTest::qWaitFor(listed, 2000));
        QVERIFY(QMetaObject::invokeMethod(credits, "history", Q_ARG(int, 0)));
        const auto none = [&] { return credits->property("historyStatusId") == "refund.none"; };
        QVERIFY(QTest::qWaitFor(none, 2000));
        QVERIFY(QMetaObject::invokeMethod(credits, "beginPreview"));
        QVERIFY(credits->setProperty("refundAmount", "0.420"));
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 4);
        QVERIFY(QMetaObject::invokeMethod(credits, "calculateRefund"));
        const auto untimed = [&] {
            const auto lines = credits->property("previewLines").toList();
            return std::ranges::any_of(
                lines, [](const auto &line) { return line.toMap()["word"] == "credit.untimed"; });
        };
        QVERIFY(QTest::qWaitFor(untimed, 2000));
        QCOMPARE(peer.requests.size(), 5);
        const auto &r = peer.requests.at(4);
        const auto line = "POST /api/v1/support/refund/preview HTTP/1.1";
        QVERIFY(protectedEnvelope(r, line, peer.serverPort()));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        const QJsonObject asked{{"contribution_id", "0"},
                                {"receipt_id", "1"},
                                {"amount", "0.420"},
                                {"currency", "EUR"}};
        QCOMPARE(QJsonDocument::fromJson(r.body).object(), asked);
        QCOMPARE(r.body.count(':'), 4); // no member twice
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // #1599 B1: and so is its recording, once for two presses and with an operation of its own.
    void CreditedB1_record() {
        const auto machine = QLocale();
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        const auto restore = qScopeGuard([&machine] { QLocale::setDefault(machine); });
        Peer peer;
        QVERIFY(peer.start());
        const QByteArray money = R"("contribution_id":"0","receipt_id":"1","currency":"EUR",)"
                                 R"("amount":"0.420","asked":{"time":null,"units":[]},)";
        peer.answers = {
            negotiatedWith({"api.login.v1", "api.credited-support.v1", "api.support-refund.v1"}),
            loginSuccess(),
            reply(200, R"({"items":[{"contribution_id":"0","receipt_id":"1","kind":"tip",)"
                       R"("amount":null,"arrival_utc_ms":"1000","supporter_name":null,)"
                       R"("timed":false,"actual":{"main_added_ms":"0","debt_repaid_ms":"0",)"
                       R"("cap_loss_ms":"0","micro_points":"0"},"tip":{"amount":"4.20",)"
                       R"("currency":"EUR","settlement_reason":"unclassified",)"
                       R"("comparison_currency":"EUR","comparison_money":{"numerator":"21",)"
                       R"("denominator":"5"},"history":"unavailable"}}],)"
                       R"("next_after_receipt_id":null})"),
            reply(200, R"({"entry":null,"resolution":null})"),
            reply(200, "{" + money +
                           R"("position":"0","accepted_money":{"numerator":"0",)"
                           R"("denominator":"1"},"remaining_money":{"numerator":"21",)"
                           R"("denominator":"5"},"refusal":null,"status":"determined",)"
                           R"("outcome":null,"stop":null,"carry":null,"expected_revision":")" +
                           QByteArray(64, '0') + R"("})")};
        const auto sent = [&] {
            return QJsonDocument::fromJson(peer.requests.value(5).body).object();
        };
        peer.beforeAnswer = [&] {
            const auto id = sent()["operation_id"].toString().toLatin1();
            if (peer.requests.size() == 6)
                peer.answers = {reply(200, R"({"operation_id":")" + id + R"(","entry":{)" + money +
                                               R"("position":"1","refund_receipt_id":"2",)"
                                               R"("recorded_utc_ms":"5000","reason":"checked",)"
                                               R"("source":"owner_report","actor":"you",)"
                                               R"("policy":"stop_at_zero","disposition":null,)"
                                               R"("timer":null,"time_debt_ms":"0"}})")};
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *credits = desktop.property("credits").value<QObject *>();
        QVERIFY(credits && QMetaObject::invokeMethod(credits, "enter"));
        const auto shows = [&](const char *lines, int count) {
            return QTest::qWaitFor(
                [&] { return credits->property(lines).toList().size() == count; }, 2000);
        };
        QVERIFY(shows("rows", 1));
        QVERIFY(QMetaObject::invokeMethod(credits, "history", Q_ARG(int, 0)));
        const auto none = [&] { return credits->property("historyStatusId") == "refund.none"; };
        QVERIFY(QTest::qWaitFor(none, 2000));
        QVERIFY(QMetaObject::invokeMethod(credits, "beginPreview"));
        QVERIFY(credits->setProperty("refundReason", "checked"));
        QVERIFY(credits->setProperty("refundAmount", "0.420"));
        QVERIFY(QMetaObject::invokeMethod(credits, "calculateRefund"));
        QVERIFY(shows("previewLines", 3));
        QCOMPARE(peer.requests.size(), 5);
        for (int press = 0; press < 2; ++press)
            QVERIFY(QMetaObject::invokeMethod(credits, "confirmRefund"));
        QVERIFY(shows("report", 3));
        QCOMPARE(peer.requests.size(), 6);
        const auto &r = peer.requests.at(5);
        QVERIFY(protectedEnvelope(r, "POST /api/v1/support/refund HTTP/1.1", peer.serverPort()));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
        auto command = sent();
        const auto id = command.take("operation_id").toString();
        QVERIFY(id.size() == 32 && isOperation(id));
        const QJsonObject wanted{{"contribution_id", "0"}, {"receipt_id", "1"},
                                 {"amount", "0.420"},      {"currency", "EUR"},
                                 {"position", "0"},        {"expected_revision", QString(64, '0')},
                                 {"reason", "checked"},    {"policy", "stop_at_zero"}};
        QCOMPARE(command, wanted);
        QCOMPARE(r.body.count(':'), 9); // no member twice
        QStringList said;
        for (const auto &each : credits->property("report").toList())
            said << each.toMap()["caption"].toString() + each.toMap()["word"].toString();
        QCOMPARE(said, QStringList({"refund.entry", "refund.you", "credit.untimed"}));
    }

    // #2108 A1: the exchange rates are read by POST, and not before their page is entered.
    void RatesA1_status() {
        Peer peer;
        QVERIFY(peer.start());
        const QStringList known{"api.login.v1", "api.rates.v1"};
        peer.answers = {
            negotiatedWith({known[0], "api.rates.v10", known[1]}), loginSuccess(),
            reply(200, R"({"available":["frankfurter_ecb"],"revision":"0","state":null})")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.connection()->capabilities(), known);
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), 2);
        auto *rates = desktop.property("rates").value<QObject *>();
        QVERIFY(rates && QMetaObject::invokeMethod(rates, "enter"));
        const auto empty = [&] {
            const auto rows = rates->property("rows").toList();
            return !rows.isEmpty() && rows[0].toMap()["word"] == "rates.empty";
        };
        QVERIFY(QTest::qWaitFor(empty, 2000));
        QCOMPARE(peer.requests.size(), 3);
        const auto &r = peer.requests.at(2);
        QVERIFY(protectedEnvelope(r, "POST /api/v1/rates/status HTTP/1.1", peer.serverPort()));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        QCOMPARE(r.body, "{}");
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // #2108 B1: a choice and a fetch are commands, each sent once for two presses, with an ID of
    // its own and the revision of the last read, and each is followed by one read.
    void RatesB1_commands() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", "api.rates.v1"}), loginSuccess()};
        const auto sent = [&peer](qsizetype at) {
            return QJsonDocument::fromJson(peer.requests.value(at).body).object();
        };
        peer.beforeAnswer = [&] {
            const auto last = peer.requests.size() - 1;
            const auto id = sent(last)["operation_id"].toString().toLatin1();
            if (!id.isEmpty())
                peer.answers = {
                    reply(200, R"({"operation_id":")" + id +
                                   R"(","outcome":"accepted","cause":null,"attempt":null,)"
                                   R"("eligible_utc_ms":null,"replayed":false})")};
            else if (last == 2)
                peer.answers = {
                    reply(200, R"({"available":["frankfurter_ecb"],"revision":"0","state":null})")};
            else if (last > 2)
                peer.answers = {reply(
                    200,
                    R"({"available":["frankfurter_ecb"],"revision":"9007199254740993",)"
                    R"("state":{"source":"frankfurter_ecb","interval_ms":"43200000",)"
                    R"("fetch_threshold_ms":"86400000","publication_threshold_ms":"259200000",)"
                    R"("newest":null,"press":null,"next_slot_utc_ms":null,)"
                    R"("permitted_utc_ms":null,"history":"never_succeeded",)"
                    R"("success_utc_ms":null,"fetch_age_ms":null,"fetch_warning":"no_fetch",)"
                    R"("result":null,"last_failure":null,"basis":[],"requests":"0",)"
                    R"("uncertain":"0","waits":[]}})")};
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *rates = desktop.property("rates").value<QObject *>();
        QVERIFY(rates && QMetaObject::invokeMethod(rates, "enter"));
        const auto shows = [&](const char *name, const char *id) {
            return QTest::qWaitFor(
                [&] {
                    const auto rows = rates->property("rows").toList();
                    return !rows.isEmpty() && rows[0].toMap()[name] == id;
                },
                2000);
        };
        QVERIFY(shows("word", "rates.empty"));
        QVERIFY2(rates->property("canChoose").isValid(), "the page can send a command");
        for (const char *command : {"choose", "refresh"}) {
            QVERIFY(rates->property("canChoose").toBool());
            for (int press = 0; press < 2; ++press)
                QVERIFY(QMetaObject::invokeMethod(rates, command));
            QVERIFY(!rates->property("canChoose").toBool());
            QVERIFY(shows("caption", "review.fetched"));
        }
        QCoreApplication::processEvents();
        QStringList ids;
        const QByteArrayList routes{"status", "choose", "status", "refresh", "status"};
        QCOMPARE(peer.requests.size(), 2 + routes.size());
        for (qsizetype i = 0; i < routes.size(); ++i) {
            const auto &r = peer.requests.at(2 + i);
            QVERIFY(protectedEnvelope(r, "POST /api/v1/rates/" + routes[i] + " HTTP/1.1",
                                      peer.serverPort()));
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
            if (routes[i] == "status") {
                QCOMPARE(r.body, "{}");
                continue;
            }
            auto command = sent(2 + i);
            QCOMPARE(r.body.count(':'), command.size()); // no member twice
            ids << command.take("operation_id").toString();
            QVERIFY(ids.last().size() == 32 && isOperation(ids.last()));
            QJsonObject wanted{{"expected_revision", i == 1 ? "0" : "9007199254740993"}};
            if (i == 1)
                wanted["source"] = "frankfurter_ecb";
            QCOMPARE(command, wanted);
        }
        QVERIFY(ids.size() == 2 && ids[0] != ids[1]);
    }

    // #416 X: a Resume between two reads.
    void ReviewX_resume() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kReview}), loginSuccess(),
                        reply(200, kHeldP.toUtf8()), reply(200, heldPage({}).toUtf8())};
        const auto id = [&peer] { return resumeId(peer.requests.value(3).body, "1 2 U1"); };
        peer.beforeAnswer = [&] {
            if (peer.requests.size() == 4)
                peer.answers.prepend(reply(200, released("1 2 U1", id())));
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *review = desktop.review();
        const auto answered = [review] { return review->statusId() != u"overlay.running"; };
        review->enter();
        QVERIFY(QTest::qWaitFor(answered, 2000));
        QCOMPARE(review->rows().size(), 3);
        review->ask(1);
        review->confirm();
        QVERIFY(QTest::qWaitFor(answered, 2000));
        QCOMPARE(review->statusId(), "review.empty");
        QCOMPARE(review->noticeId(), "review.released");
        QCOMPARE(peer.requests.size(), 5);
        QVERIFY(!id().isEmpty());
        for (const auto &r : peer.requests.sliced(2)) {
            const bool read = r.body == R"({"after_receipt_id":null})";
            const auto route = QByteArray(read ? "list" : "resume");
            QVERIFY(protectedEnvelope(r, "POST /api/v1/review/" + route + " HTTP/1.1",
                                      peer.serverPort()));
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
        }
        QCOMPARE(peer.requests.at(2).body, R"({"after_receipt_id":null})");
        QVERIFY(peer.requests.at(2).body == peer.requests.at(4).body);
    }

    // #416 DX: the same for an Accept that was cut off. Then the tip can be previewed.
    void ReviewDX_end() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kReview}), loginSuccess(),
                        reply(200, heldTip("U1").toUtf8()), reply(200, heldTip().toUtf8())};
        const auto id = [&peer] { return resumeId(peer.requests.value(3).body, "0 1 U1"); };
        peer.beforeAnswer = [&] {
            if (peer.requests.size() == 4)
                peer.answers.prepend(reply(200, released("0 1 U1", id())));
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *review = desktop.review();
        review->enter();
        QVERIFY(QTest::qWaitFor([&] { return review->rows().size() == 1; }, 2000));
        QCOMPARE(review->releasable(), QList<int>{0});
        review->askRelease(0);
        review->confirm();
        QVERIFY(QTest::qWaitFor([&] { return review->previewable() == QList<int>{0}; }, 2000));
        QCOMPARE(review->noticeId(), "review.ended");
        QCOMPARE(peer.requests.size(), 5);
        QVERIFY(!id().isEmpty());
        for (const int at : {2, 3, 4}) {
            const auto &r = peer.requests.at(at);
            const auto route = QByteArray(at == 3 ? "resume" : "list");
            QVERIFY(protectedEnvelope(r, "POST /api/v1/review/" + route + " HTTP/1.1",
                                      peer.serverPort()));
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
            QVERIFY(at == 3 || r.body == R"({"after_receipt_id":null})");
        }
    }

    // #416 PX: the preview of a tip with both choices, after the list.
    void ReviewPX_preview() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kReview}), loginSuccess(),
                        reply(200, previewPage(kBoth).toUtf8()),
                        reply(200, previewReady("1 2").toUtf8())};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *review = desktop.review();
        const auto word = [review] { return review->detail().value(0).toMap()["word"].toString(); };
        review->enter();
        QVERIFY(QTest::qWaitFor([&] { return review->rows().size() == 2; }, 2000));
        review->openPreview(1);
        review->choose("review.count_reported");
        review->choose("review.count_paused");
        review->calculate();
        QCOMPARE(word(), "overlay.running");
        QVERIFY(QTest::qWaitFor([&] { return word() != u"overlay.running"; }, 2000));
        QCOMPARE(word(), "review.estimate");
        QCOMPARE(peer.requests.size(), 4);
        QCOMPARE(peer.requests.at(2).body, R"({"after_receipt_id":null})");
        QCOMPARE(previewAsked(peer.requests.at(3).body),
                 "1 2 accept paused,accept_labelled_completion");
        for (const int at : {2, 3}) {
            const auto &r = peer.requests.at(at);
            const auto route = QByteArray(at == 2 ? "list" : "preview");
            QVERIFY(protectedEnvelope(r, "POST /api/v1/review/" + route + " HTTP/1.1",
                                      peer.serverPort()));
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
        }
    }

    // #416 AX: an Accept without a clear answer and its retry by hand, then the list again.
    void ReviewAX_accept() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kReview}),
                        loginSuccess(),
                        reply(200, heldTip().toUtf8()),
                        reply(200, previewReady().toUtf8()),
                        unavailable(),
                        reply(200, heldPage({}).toUtf8())};
        peer.beforeAnswer = [&peer] {
            if (peer.requests.size() == 6)
                peer.answers.prepend(reply(200, credited(peer.requests.at(4).body).toUtf8()));
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *review = desktop.review();
        const auto word = [](const QVariantList &lines) {
            return lines.value(0).toMap()["word"].toString();
        };
        review->enter();
        QVERIFY(QTest::qWaitFor([&] { return review->rows().size() == 1; }, 2000));
        review->openPreview(0);
        review->choose("review.count_reported");
        review->choose("review.count_paused");
        review->calculate();
        QVERIFY(
            QTest::qWaitFor([&] { return word(review->detail()) == u"review.estimate"; }, 2000));
        review->setReason("checked");
        QVERIFY(review->canAccept());
        review->accept();
        QVERIFY(QTest::qWaitFor([&] { return review->canRetry(); }, 2000));
        QCOMPARE(word(review->result()), "review.accept_unsure");
        QCOMPARE(peer.requests.size(), 5);
        review->retry();
        QVERIFY(QTest::qWaitFor([&] { return review->statusId() == u"review.empty"; }, 2000));
        QCOMPARE(word(review->result()), "review.accepted");
        QCOMPARE(peer.requests.size(), 7);
        const QString settle = "paused,accept_labelled_completion";
        QCOMPARE(previewAsked(peer.requests.at(3).body), "0 1 accept " + settle);
        const auto decision = peer.requests.at(4).body;
        QVERIFY(!decisionId(decision, decisionOf("0 1", settle, "checked")).isEmpty());
        QVERIFY(peer.requests.at(5).body == decision);
        const QByteArrayList routes{"list", "preview", "decision", "decision", "list"};
        for (int at = 2; at < 7; ++at) {
            const auto &r = peer.requests.at(at);
            QVERIFY(protectedEnvelope(r, "POST /api/v1/review/" + routes.at(at - 2) + " HTTP/1.1",
                                      peer.serverPort()));
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
            QVERIFY(routes.at(at - 2) != "list" || r.body == R"({"after_receipt_id":null})");
        }
    }

    // #416 RX: the same with the longest rate by hand, which both requests spell as it was typed.
    void ReviewRX_rate() {
        const QString rate = "1." + QString(255, '0'), entry = "manual_rate " + rate;
        const auto tip = held("0 1", "tip", "5.04 USD refund_coverage_unverified missing_rate");
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kReview}),
                        loginSuccess(),
                        reply(200, heldPage({tip}).toUtf8()),
                        reply(200, rated(previewReady(), "1/1 126/25", entry).toUtf8()),
                        unavailable(),
                        reply(200, heldPage({}).toUtf8())};
        peer.beforeAnswer = [&peer] {
            if (peer.requests.size() == 6)
                peer.answers.prepend(reply(200, credited(peer.requests.at(4).body).toUtf8()));
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *review = desktop.review();
        const auto text = [review](int line) {
            return review->detail().value(line).toMap()["text"].toString();
        };
        review->enter();
        QVERIFY(QTest::qWaitFor([&] { return review->rows().size() == 1; }, 2000));
        review->openPreview(0);
        QCOMPARE(review->choices().size(), 3);
        review->choose("review.direct");
        review->setRate("1" + QString(QLocale().decimalPoint()) + QString(255, '0'));
        QVERIFY(review->canCalculate());
        review->calculate();
        QVERIFY(QTest::qWaitFor([&] { return review->canReason(); }, 2000));
        QCOMPARE(text(0), "1 USD = 1 EUR");
        QCOMPARE(text(1), "5" + QString(QLocale().decimalPoint()) + "04 EUR");
        review->setReason("checked");
        QVERIFY(review->canAccept());
        review->accept();
        QVERIFY(QTest::qWaitFor([&] { return review->canRetry(); }, 2000));
        QCOMPARE(peer.requests.size(), 5);
        review->retry();
        QVERIFY(QTest::qWaitFor([&] { return review->statusId() == u"review.empty"; }, 2000));
        QCOMPARE(review->result().value(0).toMap()["word"], "review.accepted");
        QCOMPARE(peer.requests.size(), 7);
        QCOMPARE(rateAsked(peer.requests.at(3).body), "0 1 accept " + entry);
        const auto decision = peer.requests.at(4).body;
        QVERIFY(!decisionId(decision, withRate(decisionOf("0 1", {}, "checked"), entry)).isEmpty());
        QVERIFY(peer.requests.at(5).body == decision);
        const QByteArrayList routes{"list", "preview", "decision", "decision", "list"};
        for (int at = 2; at < 7; ++at) {
            const auto &r = peer.requests.at(at);
            QVERIFY(protectedEnvelope(r, "POST /api/v1/review/" + routes.at(at - 2) + " HTTP/1.1",
                                      peer.serverPort()));
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
            QVERIFY(routes.at(at - 2) != "list" || r.body == R"({"after_receipt_id":null})");
        }
    }

    // #416 EX: the same for a Reject, whose preview is asked for at once.
    void ReviewEX_reject() {
        const QString owed = "4.20 EUR refund_coverage_unverified settlement_review_required";
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kReview}),
                        loginSuccess(),
                        reply(200, heldPage({held("0 1", "tip", owed)}).toUtf8()),
                        reply(200, rejectReady("settlement").toUtf8()),
                        unavailable(),
                        reply(200, heldPage({}).toUtf8())};
        peer.beforeAnswer = [&peer] {
            if (peer.requests.size() == 6)
                peer.answers.prepend(reply(200, rejected(peer.requests.at(4).body).toUtf8()));
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *review = desktop.review();
        const auto word = [](const QVariantList &lines) {
            return lines.value(0).toMap()["word"].toString();
        };
        review->enter();
        QVERIFY(QTest::qWaitFor([&] { return review->rows().size() == 1; }, 2000));
        review->previewReject(0);
        QCOMPARE(word(review->detail()), "overlay.running");
        QVERIFY(QTest::qWaitFor([&] { return word(review->detail()) == u"review.blocked"; }, 2000));
        review->setReason("checked");
        QVERIFY(review->canReject());
        review->reject();
        QVERIFY(QTest::qWaitFor([&] { return review->canRetry(); }, 2000));
        QCOMPARE(word(review->result()), "review.reject_unsure");
        QCOMPARE(peer.requests.size(), 5);
        review->retry();
        QVERIFY(QTest::qWaitFor([&] { return review->statusId() == u"review.empty"; }, 2000));
        QCOMPARE(word(review->result()), "review.rejected");
        QCOMPARE(peer.requests.size(), 7);
        QCOMPARE(rejectAsked(peer.requests.at(3).body), "0 1");
        const auto decision = peer.requests.at(4).body;
        QVERIFY(!decisionId(decision, rejectOf()).isEmpty());
        QVERIFY(peer.requests.at(5).body == decision);
        const QByteArrayList routes{"list", "preview", "decision", "decision", "list"};
        for (int at = 2; at < 7; ++at) {
            const auto &r = peer.requests.at(at);
            QVERIFY(protectedEnvelope(r, "POST /api/v1/review/" + routes.at(at - 2) + " HTTP/1.1",
                                      peer.serverPort()));
            QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!r.fields.contains(key));
            QVERIFY(routes.at(at - 2) != "list" || r.body == R"({"after_receipt_id":null})");
        }
    }

    // #1515 BX: the save after that read, and the next read after its answer.
    void MilestonesBX_save() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", "api.setup-milestones.v1"}), loginSuccess(),
                        targetsReply("G"), targetsSaved("true 1 62"),
                        targetsAt("62 1 6d31 2000000 First;6d32 250500000")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        auto *model = desktop.milestoneSetup();
        model->enter();
        QVERIFY(QTest::qWaitFor([&] { return !model->display().isEmpty(); }, 2000));
        QVERIFY2(model->canEdit(), "no edit is offered");
        model->edit();
        model->change("2", "First");
        model->save();
        QVERIFY(QTest::qWaitFor(
            [&] { return model->display()["targets"].toStringList().value(0) == "2"; }, 2000));
        QVERIFY(model->messageIds() == QStringList{"time.saved"} && model->draft().isEmpty());
        QCOMPARE(peer.requests.size(), 5);
        const auto &save = peer.requests.at(3);
        QVERIFY(protectedEnvelope(save, "POST /api/v1/setup/milestones/save HTTP/1.1",
                                  peer.serverPort()));
        QVERIFY(peer.requests.at(4).line == "GET /api/v1/setup/milestones HTTP/1.1");
        QVERIFY(save.fields.values("accept") == QByteArrayList{"application/json"});
        QVERIFY(save.fields.values("accept-language") == QByteArrayList{"*"});
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!save.fields.contains(key));
        auto body = QJsonDocument::fromJson(save.body).object();
        QCOMPARE(body.take("operation_id").toString().size(), 32);
        QCOMPARE(body, (QJsonObject{{"configuration_ref", "61"},
                                    {"expected_revision", "0"},
                                    {"kind", "set"},
                                    {"milestone_ref", "6d31"},
                                    {"target_micro_points", "2000000"},
                                    {"name", "First"}}));
    }

    // #1785 (R1784-2, D5 through the real port): the largest body arrives whole, one more byte ends
    // the read without a reply.
    void RulesX2_size_data() {
        QTest::addColumn<int>("size");
        QTest::addColumn<int>("status");
        QTest::newRow("largest") << 65536 << 200;
        QTest::newRow("one more") << 65537 << 0;
    }
    void RulesX2_size() {
        QFETCH(int, size);
        QFETCH(int, status);
        Peer peer;
        QVERIFY(peer.start());
        const auto answer = reply(200, rulesReply("G").body.leftJustified(size, ' '));
        QCOMPARE(answer.body.size(), size);
        peer.answers = {answer};
        const auto http = makeRulesSetupHttp(peer.origin());
        std::optional<TransportResult> result;
        http->readRules(timerAuthorization(), [&](TransportResult value) { result = value; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
        const auto *received = std::get_if<HttpReply>(&*result);
        QVERIFY(received);
        QCOMPARE(received->status, status);
        QVERIFY(received->body == (status ? answer.body : QByteArray()));
        QCOMPARE(peer.requests.size(), 1);
    }

    // #418: the program sends the trial of the rules on its own route.
    void RulesCX1_try() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", kRules}), loginSuccess(), rulesReply("G"),
                        triedReply("Z")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        auto *rules = desktop.rulesSetup();
        rules->enter();
        QVERIFY(QTest::qWaitFor([&] { return !rules->rules().isEmpty(); }, 2000));
        QCOMPARE(peer.requests.size(), 3);
        rules->edit("100");
        rules->submit();
        QVERIFY(rules->trying());
        QVERIFY(QTest::qWaitFor([&] { return !rules->trying(); }, 2000));
        QCOMPARE(rules->trial()["totals"].toMap()["after"].toString(), "1:01:00");
        const auto r = peer.requests.at(3);
        QVERIFY(protectedEnvelope(r, "POST /api/v1/setup/rules/try HTTP/1.1", peer.serverPort()));
        QVERIFY(r.body == compactExample("setup-trial-request.json"));
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
        QCOMPARE(desktop.guidedSetup()->property("result").toMap(), QVariantMap());
        // Still the only one once the next read of the rules is out.
        QVERIFY(QTest::qWaitFor([&] { return peer.requests.size() > 4; }, 2000));
        QCOMPARE(std::ranges::count(peer.requests, r.line, &Request::line), 1);
    }

    void RulesCX2_size_data() { RulesX2_size_data(); }
    void RulesCX2_size() {
        QFETCH(int, size);
        QFETCH(int, status);
        Peer peer;
        QVERIFY(peer.start());
        const auto answer = reply(200, triedBody("Z").leftJustified(size, ' '));
        QCOMPARE(answer.body.size(), size);
        peer.answers = {answer};
        const auto http = makeRulesSetupHttp(peer.origin());
        std::optional<TransportResult> result;
        http->tryRules(timerAuthorization(), "100", [&](TransportResult value) { result = value; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
        const auto *received = std::get_if<HttpReply>(&*result);
        QVERIFY(received);
        QCOMPARE(received->status, status);
        QVERIFY(received->body == (status ? answer.body : QByteArray()));
        QCOMPARE(peer.requests.size(), 1);
    }

    // #1826: a switched rule on its own route, with the largest answer and one byte more.
    void RulesSX1_draft_data() { RulesX2_size_data(); }
    void RulesSX1_draft() {
        QFETCH(int, size);
        QFETCH(int, status);
        Peer peer;
        QVERIFY(peer.start());
        const auto answer = reply(200, draftReply("G off").body.leftJustified(size, ' '));
        QCOMPARE(answer.body.size(), size);
        peer.answers = {answer};
        const auto http = makeRulesSetupHttp(peer.origin());
        std::optional<TransportResult> result;
        http->tryDraft(timerAuthorization(), draftOfG(),
                       [&](TransportResult value) { result = value; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
        const auto *received = std::get_if<HttpReply>(&*result);
        QVERIFY(received);
        QCOMPARE(received->status, status);
        QVERIFY(received->body == (status ? answer.body : QByteArray()));
        QCOMPARE(peer.requests.size(), 1);
        const auto &r = peer.requests.first();
        QVERIFY(protectedEnvelope(r, "POST /api/v1/setup/rules/draft HTTP/1.1", peer.serverPort()));
        QVERIFY(r.body == draftOfG());
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // The largest request that the server reads, counted where it arrives, and one byte more.
    void RulesSX2_size() {
        Peer peer;
        QVERIFY(peer.start());
        const auto send = [&](qsizetype filling, int calls, qsizetype &size, QString &problem) {
            SizedRule page(peer);
            QVERIFY(page.tryDraft(filling, {}));
            problem = page.r.model.trialId();
            QCOMPARE(page.port.drafts, calls);
            QCOMPARE(page.r.model.trying(), calls == 1);
            size = calls ? page.arrived(1) : 0;
        };
        qsizetype size = 0;
        QString problem;
        send(2500, 1, size, problem);
        QVERIFY(size > 0); // each letter more is a byte more
        const auto most = 2500 + 4096 - size;
        send(most, 1, size, problem);
        QCOMPARE(size, 4096);
        const auto before = peer.requests.size();
        send(most + 1, 0, size, problem);
        QCOMPARE(problem, "time.large");
        QCOMPARE(size, 0);
        QCOMPARE(peer.requests.size(), before + 1);
    }

    // #1827: the same rule saved, on its own route, with the largest answer and one byte more.
    void RulesWX1_save_data() { RulesX2_size_data(); }
    void RulesWX1_save() {
        QFETCH(int, size);
        QFETCH(int, status);
        Peer peer;
        QVERIFY(peer.start());
        const auto answer = reply(200, savedBody("7273").leftJustified(size, ' '));
        QCOMPARE(answer.body.size(), size);
        peer.answers = {answer};
        const auto body = saveOfG();
        const auto http = makeRulesSetupHttp(peer.origin());
        std::optional<TransportResult> result;
        http->saveDraft(timerAuthorization(), body, [&](TransportResult value) { result = value; });
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
        const auto *received = std::get_if<HttpReply>(&*result);
        QVERIFY(received);
        QCOMPARE(received->status, status);
        QVERIFY(received->body == (status ? answer.body : QByteArray()));
        QCOMPARE(peer.requests.size(), 1);
        const auto &r = peer.requests.first();
        QVERIFY(protectedEnvelope(r, "POST /api/v1/setup/rules/save HTTP/1.1", peer.serverPort()));
        QVERIFY(r.body == body);
        for (const auto &[key, value] : {std::pair("accept", "application/json"),
                                         {"accept-encoding", "identity"},
                                         {"accept-language", "*"}})
            QVERIFY2(r.fields.values(key) == QByteArrayList{value}, key);
        for (auto key : {"idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
    }

    // #1944: the offer by its exact name, then a rule tried and saved while the event runs. Only
    // the body differs from that before the Start.
    void RulesLX1_live() {
        const QStringList names{kTime, "api.timer-lifecycle.v1", "api.live-rules.v10",
                                "api.live-rules.v1"};
        Peer peer;
        QVERIFY(peer.start());
        CountedRules port(peer.origin());
        DraftRig r(names);
        QCOMPARE(r.connection.capabilities(),
                 (QStringList{"api.login.v1", kRules, names[0], names[1], names[3]}));
        r.model.bind(r.connection, r.login, port, &r.time, &r.guide, &r.timer);
        peer.answers = {rulesReply("G"), draftReply("G off"), saveReply("saved 7273"),
                        rulesReply("G saved")};
        r.signIn();
        QVERIFY(r.wire.read(active()));
        r.model.enter();
        QTRY_VERIFY_WITH_TIMEOUT(r.model.canSwitch(), 2000);
        r.model.switchRule();
        r.model.edit("100");
        r.model.submit();
        r.model.submit();
        QTRY_VERIFY_WITH_TIMEOUT(r.model.canSave(), 2000);
        r.model.save();
        r.model.save();
        QTRY_VERIFY_WITH_TIMEOUT(!r.model.rules().isEmpty() && r.model.saveId() == u"time.saved",
                                 2000);
        QCOMPARE(r.model.rules()[0].toMap()["enabled"], false);
        QCOMPARE(QList<int>({port.drafts, port.saves, int(peer.requests.size())}),
                 QList<int>({1, 1, 4}));
        auto change = draftIn(draftOfG());
        change["scope"] = "live";
        QVERIFY(draftIn(peer.requests[1].body) == change);
        QVERIFY(!ruleSaveId(peer.requests[2].body, change, "0").isEmpty());
        const QByteArrayList routes{"GET /api/v1/setup/rules", "POST /api/v1/setup/rules/draft",
                                    "POST /api/v1/setup/rules/save", "GET /api/v1/setup/rules"};
        // Every field of a request, each once: what reference HTTP counts, and nothing else.
        const QByteArrayList read{"accept",        "accept-encoding", "accept-language",
                                  "authorization", "connection",      "host",
                                  "user-agent"};
        auto written = read;
        written << "content-length" << "content-type";
        std::ranges::sort(written);
        for (int i = 0; i < routes.size(); ++i) {
            auto request = peer.requests[i];
            QCOMPARE(request.fields.keys(), routes[i].startsWith("GET") ? read : written);
            if (routes[i].startsWith("GET")) {
                QVERIFY(request.body.isEmpty() && !request.fields.contains("content-type"));
                request.fields.insert("content-type", "application/json"); // the rest as for a POST
            }
            QVERIFY(protectedEnvelope(request, routes[i] + " HTTP/1.1", peer.serverPort()));
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!request.fields.contains(key));
        }
    }

    // The largest save, which is larger than the trial of the same rule, and one byte more.
    void RulesWX2_size() {
        Peer peer;
        QVERIFY(peer.start());
        const auto send = [&](qsizetype filling, qsizetype &size, QString &problem) {
            SizedRule page(peer);
            auto &model = page.r.model;
            QVERIFY(page.tryDraft(filling, {draftReply("G off")}));
            QTRY_VERIFY_WITH_TIMEOUT(!model.trying(), 2000);
            QVERIFY(model.canSave());
            model.save();
            problem = model.saveId();
            const bool sent = problem == u"time.saving";
            QCOMPARE(page.port.saves, sent ? 1 : 0);
            QVERIFY(!model.draft().isEmpty());
            size = sent ? page.arrived(2) : 0;
        };
        qsizetype size = 0;
        QString problem;
        send(2500, size, problem);
        QVERIFY(size > 0);
        const auto most = 2500 + 4096 - size;
        send(most, size, problem);
        QCOMPARE(size, 4096);
        const auto before = peer.requests.size();
        send(most + 1, size, problem);
        QCOMPARE(problem, "time.large");
        QCOMPARE(peer.requests.size(), before + 2);
    }

    // #1763 W1: the read of the program, then the save on its own port.
    void TimeW1_save() {
        Peer peer, other;
        QVERIFY(peer.start() && other.start());
        peer.answers = {negotiatedWith({"api.login.v1", kTime}), loginSuccess(), timeReply("G")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QVERIFY(QTest::qWaitFor([&] { return peer.requests.size() >= 3; }, 2000));
        auto read = peer.requests.at(2);
        QVERIFY(read.body.isEmpty() && !read.fields.contains("content-type"));
        read.fields.insert("content-type", "application/json"); // the rest as for a POST

        const auto body = example("setup-time-save.json");
        other.answers = {timeSaved("1")};
        std::optional<TransportResult> result;
        const auto http = makeTimeSetupHttp(other.origin());
        http->saveTime(timerAuthorization(), body, [&](TransportResult value) { result = value; });
        QVERIFY(QTest::qWaitFor([&] { return result.has_value(); }, 2000));
        const auto *answer = std::get_if<HttpReply>(&*result);
        QVERIFY2(answer, "the save was not sent or not answered");
        QCOMPARE(answer->status, 200);
        QCOMPARE(answer->body, timeSaved("1").body);
        QCOMPARE(other.requests.size(), 1);
        const auto &save = other.requests.at(0);
        QVERIFY(save.body == body);
        QVERIFY(protectedEnvelope(read, "GET /api/v1/setup/time HTTP/1.1", peer.serverPort()));
        QVERIFY(
            protectedEnvelope(save, "POST /api/v1/setup/time/save HTTP/1.1", other.serverPort()));
        for (const auto &request : {read, save}) {
            QVERIFY(request.fields.values("accept") == QByteArrayList{"application/json"});
            for (auto key : {"idempotency-key", "x-subathon-operation-id"})
                QVERIFY(!request.fields.contains(key));
        }
    }

    void B_providerRead() {
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedWith({"api.login.v1", "api.provider-status.v1"}), loginSuccess(),
                        reply(200, example("provider-status-known.json"))};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        const bool received = QTest::qWaitFor([&] { return peer.requests.size() >= 3; }, 2000);
        QVERIFY2(received, "No provider GET after a successful login");
        QCOMPARE(peer.requests.size(), 3);
        const auto &r = peer.requests.at(2);
        QVERIFY(r.line == "GET /api/v1/providers/status HTTP/1.1" && r.body.isEmpty());
        QVERIFY(r.fields.values("authorization") == QByteArrayList{timerAuthorization()});
        QVERIFY(r.fields.values("accept") == QByteArrayList{"application/json"});
        for (auto key : {"content-type", "origin", "x-subathon-csrf", "cookie", "range",
                         "idempotency-key", "x-subathon-operation-id"})
            QVERIFY(!r.fields.contains(key));
        for (const auto &key : r.fields.keys())
            QVERIFY(!key.startsWith("if-"));
    }

    // #1654 L01: the composed read, then every route of the port on its own.
    void L01_overlayLinks() {
        const QByteArray get = "GET /api/v1/overlay-links HTTP/1.1";
        const auto isRead = [&get](Request request, quint16 port) {
            if (!request.body.isEmpty() || request.fields.contains("content-type"))
                return false;
            request.fields.insert("content-type", "application/json"); // the rest as for a POST
            return protectedEnvelope(request, get, port);
        };
        Peer server;
        QVERIFY(server.start());
        server.answers = {negotiatedWith({"api.login.v1", "api.overlay-links.v1"}), loginSuccess()};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(server.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        const bool composed = QTest::qWaitFor([&] { return server.requests.size() >= 3; }, 2000);

        Peer peer, other;
        QVERIFY(peer.start() && other.start());
        const auto http = makeOverlayLinksHttp(peer.origin());
        const auto send = [&](OverlayLinkAction action, const QByteArray &body,
                              const HttpReply &answer) {
            peer.answers = {answer};
            std::optional<TransportResult> result;
            http->requestOverlayLinks(action, timerAuthorization(), body,
                                      [&](TransportResult value) { result = std::move(value); });
            const bool done = QTest::qWaitFor([&] { return result.has_value(); }, 2000);
            const auto *received = done ? std::get_if<HttpReply>(&*result) : nullptr;
            return received ? *received : HttpReply{-1, {}, {}};
        };
        using enum OverlayLinkAction;
        const auto states = example("overlay-links.json");
        QVERIFY2(send(Read, {}, reply(200, states)).body == states, "L01: the body of the states");
        QVERIFY(isRead(peer.requests.value(0), peer.serverPort()));
        const auto command = example("overlay-link-command.json");
        const auto issued = example("overlay-link-issued.json");
        QVERIFY2(send(Issue, command, reply(200, issued)).body == issued, "L01: the issued body");
        QCOMPARE(send(Revoke, command, reply(503, {})).status, 503);
        const auto location = "Location: " + other.origin().toEncoded() + "/api/v1/overlay-links";
        QCOMPARE(send(Issue, command, reply(302, {}, {}, {location})).status, 302);
        for (int status : {404, 429})
            QCOMPARE(send(Issue, command, reply(status, {})).status, status);
        QCOMPARE(send(Issue, command, reply(200, QByteArray(64 * 1024 + 1, ' '))).status, 0);
        QCOMPARE(peer.requests.size(), 7);
        QVERIFY(other.requests.isEmpty());
        for (int i = 1; i < 7; ++i) {
            const auto line = i == 2 ? "POST /api/v1/overlay-links/revoke HTTP/1.1"
                                     : "POST /api/v1/overlay-links/issue HTTP/1.1";
            QVERIFY(protectedEnvelope(peer.requests[i], line, peer.serverPort()));
            QVERIFY2(peer.requests[i].body == command, "L01: the body of the command");
        }
        QVERIFY2(composed, "No read of the links after a successful login");
        QVERIFY(isRead(server.requests.at(2), server.serverPort()));
    }

    // #1664 W01: the exact sign-out, and nothing afterwards that still carries the old token.
    void W01_signOut() {
        Peer peer;
        QVERIFY(peer.start());
        const QByteArray old(64, '0'), fresh(64, '1');
        auto next = loginSuccess();
        next.body.replace(old, fresh);
        const auto offer = negotiatedWith({"api.login.v1", "api.provider-status.v1"});
        const auto facts = reply(200, example("provider-status-known.json"));
        peer.answers = {offer, loginSuccess(), facts, reply(200, "{}"), next, facts};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        auto &login = *desktop.login();
        login.signIn(QString(8, 'u'), QString(8, 'p'));
        QTRY_COMPARE(peer.requests.size(), 3);
        login.signOut();
        QVERIFY2(QTest::qWaitFor([&] { return peer.requests.size() == 4; }, 500), "No sign-out");
        QVERIFY(
            protectedEnvelope(peer.requests[3], "POST /api/v1/logout HTTP/1.1", peer.serverPort()));
        QCOMPARE(peer.requests[3].body, QByteArray("{}"));
        QTRY_COMPARE(login.state(), LoginModel::State::SignedOut);
        QTest::qWait(1200); // longer than the time between two reads
        QCOMPARE(peer.requests.size(), 4);
        login.signIn(QString(8, 'u'), QString(8, 'p'));
        QTRY_COMPARE(peer.requests.size(), 6);
        checkPost(peer.requests[4], "/api/v1/login");
        QVERIFY(peer.requests[5].fields.values("authorization") ==
                QByteArrayList{"Bearer " + fresh});
    }

    // #1664 W02: neither silence nor a connection closed without an answer is a refusal.
    void W02_signOutUnanswered() {
        for (const bool closes : {false, true}) {
            Peer peer;
            QVERIFY(peer.start());
            if (closes)
                peer.beforeAnswer = [&] { peer.findChild<QTcpSocket *>()->disconnectFromHost(); };
            const auto http = makeSignOutHttp(peer.origin(), closes ? 5000ms : 200ms);
            QVERIFY2(http, "No request for the sign-out is sent");
            std::optional<TransportResult> result;
            http->endSession(timerAuthorization(), [&](TransportResult value) { result = value; });
            QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 2000);
            QVERIFY(std::holds_alternative<TransportFailure>(*result));
            QCOMPARE(peer.requests.size(), 1);
        }
    }

    // #1653 W03: the exact requests of a check and a save (#1817), then the state, and the token
    // only in the two that begin them.
    void W03_elementsToken() {
        const QByteArray token(40, 'x');
        ElementsProgram p;
        p.checks = {"pending a", "accepted A A 4096", "pending b", "stored 4097"};
        QVERIFY2(p.start(), "No state of StreamElements is read");
        p.state = "stored 4097";
        QVERIFY(p.send({"elements.saved"}));
        QTRY_COMPARE(p.peer.requests.size(), 9);
        const QStringList said{"token", "check a", "save A 4096", "check b"};
        for (int i = 0; i < 4; ++i) {
            const auto &sent = p.peer.requests[3 + i];
            QVERIFY(protectedEnvelope(sent, ElementsProgram::kRoute, p.peer.serverPort()));
            QCOMPARE(elementsSaid(sent.body, token), said[i]);
            QCOMPARE(sent.fields.values("content-length"),
                     QByteArrayList{QByteArray::number(sent.body.size())});
        }
        for (int i : {2, 7, 8})
            QVERIFY(p.isRead(p.peer.requests[i]));
        for (int i = 0; i < 9; ++i) {
            const auto &request = p.peer.requests[i];
            QCOMPARE((request.fields.values().join(' ') + request.body).count(token),
                     i == 3 || i == 5 ? 1 : 0);
        }

        // The program itself reads the state too.
        p.model.detach();
        p.peer.requests.clear();
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(p.peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QTRY_COMPARE(p.peer.requests.size(), 3);
        QVERIFY(p.isRead(p.peer.requests[2]));
    }

    // #1653 W04: of a refusal only this header gets through, and only with a 403.
    void W04_elementsTooOld() {
        const QByteArrayList header{"X-Subathon-Reauthenticate: 1"};
        ElementsProgram p;
        p.answer = elementsFailure(403, "not_authorized", header);
        QVERIFY2(p.start(), "No state of StreamElements is read");
        QVERIFY(p.send({"elements.refused"}) && p.model.confirming());
        QCOMPARE(p.posts(), 1);
        p.model.detach();

        const auto links = makeOverlayLinksHttp(p.peer.origin());
        const auto received = [&](bool other, int status, const QByteArrayList &headers) {
            p.peer.beforeAnswer = {};
            p.peer.answers = {elementsFailure(status, "not_authorized", headers)};
            std::optional<HttpReply> got;
            const auto done = [&got](TransportResult result) { got = std::get<HttpReply>(result); };
            if (other)
                links->requestOverlayLinks(OverlayLinkAction::Read, timerAuthorization(), {}, done);
            else
                p.http->requestElements(timerAuthorization(), "{}", done);
            const bool came = QTest::qWaitFor([&] { return got.has_value(); }, 2000);
            return came ? *got : HttpReply{-1, {}, "nothing"};
        };
        for (const bool other : {false, true}) {
            QVERIFY2(received(other, 403, header).body.isEmpty(), "W04: no body of a refusal");
            for (const auto &got : {received(other, 401, header), received(other, 403, {})})
                QVERIFY(got.status > 0 && got.headers.isEmpty() && got.body.isEmpty());
        }
        const auto headers = received(false, 403, header).headers;
        QCOMPARE(headers.size(), 1);
        QCOMPARE(headers[0].first.toLower(), "x-subathon-reauthenticate");
    }

    // #1653 W05: without an answer to the read that stores nothing is sent again, and the state
    // tells what is known.
    void W05_elementsUnanswered() {
        for (const bool closes : {true, false}) {
            ElementsProgram p;
            p.checks = {"pending a", "accepted A A 4096", "pending b"};
            p.closes = closes;
            QVERIFY2(p.start(closes ? 5000ms : 500ms), "No state of StreamElements is read");
            QVERIFY(p.send({"elements.unsure"}));
            const auto count = p.peer.requests.size();
            QTRY_VERIFY(p.peer.requests.size() > count); // one more read
            QCOMPARE(p.posts(), 4);
        }
    }

    // #1698 W1: the exact requests, a read directly after the answer, and no trace afterwards.
    void W1_twitchApplication() {
        TwitchProgram p;
        p.answer = elementsStored("4097");
        QVERIFY2(p.start(), "No state of the Twitch setup is read");
        p.state = "ready 4097 application done";
        QVERIFY(p.send({"twitch.checked"}));
        QVERIFY(p.sentOnce());
        const auto count = p.peer.requests.size();
        QTRY_VERIFY(p.peer.requests.size() > count);
        QVERIFY(p.isRead(2) && p.isRead(count));
        for (const auto &text : {QByteArray(30, 'i'), QByteArray(40, 'x')})
            for (const auto &request : p.peer.requests)
                QCOMPARE((request.fields.values().join(' ') + request.body).count(text),
                         request.line == TwitchProgram::kEnter ? 1 : 0);

        // The program itself reads the state too.
        p.model.detach();
        p.peer.requests.clear();
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(p.peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QTRY_COMPARE(p.peer.requests.size(), 3);
        QVERIFY(p.isRead(2));
    }
    void W1_twitchTooOld() {
        TwitchProgram p;
        p.answer = elementsFailure(403, "not_authorized", {"X-Subathon-Reauthenticate: 1"});
        QVERIFY2(p.start(), "No state of the Twitch setup is read");
        QVERIFY(p.send({"elements.refused"}) && p.model.confirming());
        QVERIFY(p.sentOnce());
    }

    // #1698 W2: without an answer the application is sent once, and only the reads go on.
    void W2_twitchUnanswered() {
        for (const bool closes : {true, false}) {
            TwitchProgram p;
            p.closes = closes;
            QVERIFY2(p.start(closes ? 5000ms : 500ms), "No state of the Twitch setup is read");
            QVERIFY(p.send({"twitch.unsure"}));
            const auto count = p.peer.requests.size();
            QTRY_VERIFY(p.peer.requests.size() > count);
            QCOMPARE(std::ranges::count(p.peer.requests, QByteArray(TwitchProgram::kEnter),
                                        &Request::line),
                     1);
        }
    }

    // #1723 N1: the second sign-in, then only the new bearer, and after a minute the end of the
    // earlier session. The password is in one request.
    void N1_renewed() {
        ElementsProgram p;
        QVERIFY2(p.start(), "No state of StreamElements is read");
        p.login.bindSignOut(*p.leaving);
        const auto answers = p.peer.beforeAnswer;
        p.peer.beforeAnswer = [&] {
            answers();
            const auto &line = p.peer.requests.last().line;
            if (line.contains("/login") || line.contains("/logout"))
                p.peer.answers = {line.contains("/login") ? loginAgain() : reply(200, "{}")};
        };
        const auto &sent = p.peer.requests;
        const auto before = sent.size();
        const QByteArray password(9, 'b');
        QCOMPARE(p.login.renew(password), LoginModel::Renewal::Renewed);
        QTRY_COMPARE(sent.size(), before + 3);
        checkPost(sent[before], "/api/v1/login");
        QVERIFY(p.isRead(sent[before + 1], bearerAgain()));
        QVERIFY(p.isRead(sent[before + 2], bearerAgain()));
        p.model.detach();
        p.session.advance(59'999ms);
        QTest::qWait(50);
        QCOMPARE(sent.size(), before + 3);
        p.session.advance(1ms);
        QTRY_COMPARE(sent.size(), before + 4);
        QVERIFY(
            protectedEnvelope(sent.last(), "POST /api/v1/logout HTTP/1.1", p.peer.serverPort()));
        QCOMPARE(sent.last().body, "{}");
        for (const auto &request : sent)
            QCOMPARE((request.fields.values().join(' ') + request.body).count(password),
                     &request == &sent[before] ? 1 : 0);
        QVERIFY(p.login.authorizationValue() == bearerAgain());
    }
    // N2: a password that gets no token is sent once, and the session stays.
    void N2_notRenewed_data() {
        QTest::addColumn<QString>("row");
        for (const char *row : {"403", "silence", "closed"})
            QTest::newRow(row) << row;
    }
    void N2_notRenewed() {
        QFETCH(QString, row);
        Peer peer;
        QVERIFY(peer.start());
        peer.answers = {negotiatedLogin(), loginSuccess()};
        QtHttpTransport wire(peer.origin(), 500ms);
        FakeClock retry, session;
        ConnectionModel connection(wire, {}, default_retry_policy(), retry);
        LoginModel login(connection, wire, session, [&session] { return session.now(); });
        connection.start();
        login.signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(login.state(), LoginModel::State::SignedIn);
        if (row == u"403")
            peer.answers = {loginRefused()};
        if (row == u"closed")
            peer.beforeAnswer = [&] {
                peer.findChildren<QTcpSocket *>().last()->disconnectFromHost();
            };
        QCOMPARE(login.renew(QString(8, 'p')),
                 row == u"403" ? LoginModel::Renewal::Refused : LoginModel::Renewal::Failed);
        session.advance(60s);
        QTest::qWait(50);
        QCOMPARE(peer.requests.size(), 3);
        checkPost(peer.requests[2], "/api/v1/login");
        QVERIFY(login.state() == LoginModel::State::SignedIn &&
                login.authorizationValue() == timerAuthorization());
        QCOMPARE(connection.state(), ConnectionState::Connected);
    }

    // #1702 W3: the exact start and finish, a read directly after each, and neither address
    // anywhere else. A 403 that asks for a new sign-in asks for none here.
    void W3_twitchLink_data() {
        QTest::addColumn<bool>("refused");
        for (const char *press : {"start", "replace", "finish"}) {
            QTest::addRow("%s", press) << false;
            QTest::addRow("%s refused", press) << true;
        }
    }
    void W3_twitchLink() {
        QFETCH(const bool, refused);
        const auto press = QString(QTest::currentDataTag()).section(' ', 0, 0);
        const bool finish = press == u"finish", replace = press == u"replace";
        const QByteArray now = replace ? "4097" : "4096", next = replace ? "4098" : "4097";
        TwitchProgram p;
        p.state = "ready 4096 try own";
        QVERIFY2(p.start(), "No state of the Twitch setup is read");
        if (replace) {
            p.answer = elementsStored(now);
            p.state = "ready 4097 complete account_changed";
            QVERIFY2(p.link("finish", {"twitch.link_refused", "twitch.account"}), "No question");
        }
        p.answer = refused
                       ? elementsFailure(403, "not_authorized", {"X-Subathon-Reauthenticate: 1"})
                       : elementsStored(next);
        if (!refused)
            p.state = "ready " + next + (finish ? " complete done" : " start done");
        const QByteArray line = QByteArray("POST /api/v1/providers/twitch/link/") +
                                (finish ? "complete" : "start") + " HTTP/1.1";
        const bool told =
            p.link(press, refused ? QStringList{"twitch.link_refused"} : QStringList{});
        const auto at = p.sent(line);
        QVERIFY2(told && at.size() == 1, "The command is not sent once");
        QTRY_VERIFY(p.isRead(at[0] + 1));
        const auto &sent = p.peer.requests[at[0]];
        QVERIFY(protectedEnvelope(sent, line, p.peer.serverPort()));
        QVERIFY(sent.body ==
                (finish ? finishBody(now, kPasted.toLatin1()) : startBody(now, replace)));
        QCOMPARE(sent.fields.values("content-length"),
                 QByteArrayList{QByteArray::number(sent.body.size())});
        QByteArray all;
        for (const auto &request : p.peer.requests)
            all += request.line + request.fields.values().join(' ') + request.body;
        QCOMPARE(all.count("id.twitch.tv"), 0);
        QCOMPARE(all.count(kPasted.toLatin1()), press == u"start" ? 0 : 1);
        QVERIFY(p.login.state() == LoginModel::State::SignedIn);
    }

    // #1702 W4: without an answer each is sent once, and only the reads go on.
    void W4_twitchLinkUnanswered() {
        for (const QString press : {"start", "finish"})
            for (const bool closes : {true, false}) {
                TwitchProgram p;
                p.closes = closes;
                p.state = "ready 4096 try own";
                QVERIFY2(p.start(closes ? 5000ms : 500ms), "No state of the Twitch setup is read");
                QVERIFY2(p.link(press, {"twitch.link_unsure"}), "No doubt about the command");
                const auto count = p.peer.requests.size();
                QTRY_VERIFY(p.peer.requests.size() > count);
                QCOMPARE(std::ranges::count_if(p.peer.requests,
                                               [](const Request &request) {
                                                   return request.line.contains("/link/");
                                               }),
                         1);
            }
    }

    void G3_protectedMilestoneRead() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedWith({"api.login.v1", "api.milestone-progress.v1"}),
                        loginSuccess(), reply(200, example("milestone-progress-between.json"))};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        QCOMPARE(peer.requests.size(), 1);
        QVERIFY(desktop.login() && desktop.login()->canSignIn());
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QTRY_COMPARE(peer.requests.size(), 3);
        const auto &request = peer.requests.at(2);
        QVERIFY(request.line == "GET /api/v1/milestones/progress HTTP/1.1");
        QVERIFY(request.body.isEmpty());
        const auto &fields = request.fields;
        QVERIFY(fields.values("host") ==
                QByteArrayList{"127.0.0.1:" + QByteArray::number(peer.serverPort())});
        QVERIFY(fields.values("authorization") == QByteArrayList{timerAuthorization()});
        QVERIFY(fields.values("accept") == QByteArrayList{"application/json"});
        for (const auto &key : {"content-type", "origin", "x-subathon-csrf", "cookie", "range"})
            QVERIFY(!fields.contains(key));
        for (const auto &key : fields.keys())
            QVERIFY(!key.startsWith("if-"));
    }

    // #1794 N2: with both capabilities the details, and nothing else, as G3 reads the progress.
    void N2_protectedDetailsRead() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedWith({"api.login.v1", "api.milestone-progress.v1",
                                        "api.milestone-details.v1"}),
                        loginSuccess()};
        peer.beforeAnswer = [&peer] {
            if (peer.requests.size() == 3)
                peer.answers = {reply(200, example(peer.requests[2].line.contains("/details ")
                                                       ? "milestone-details.json"
                                                       : "milestone-progress-between.json"))};
        };
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QTRY_COMPARE(peer.requests.size(), 3);
        const auto &[line, fields, body] = peer.requests.at(2);
        QCOMPARE(line, "GET /api/v1/milestones/details HTTP/1.1");
        QVERIFY(body.isEmpty());
        QVERIFY(fields.values("host") ==
                QByteArrayList{"127.0.0.1:" + QByteArray::number(peer.serverPort())});
        QVERIFY(fields.values("authorization") == QByteArrayList{timerAuthorization()});
        QVERIFY(fields.values("accept") == QByteArrayList{"application/json"});
        for (const auto &key : {"content-type", "origin", "x-subathon-csrf", "cookie", "range"})
            QVERIFY(!fields.contains(key));
        for (const auto &key : fields.keys())
            QVERIFY(!key.startsWith("if-"));
    }

    void T19_protectedTimerRequests() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {timerCapabilities(),
                        loginSuccess(),
                        ready(),
                        disposition("started"),
                        active(),
                        disposition("applied"),
                        paused(),
                        disposition("applied"),
                        resumed()};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        auto *timer = desktop.timerView();
        QVERIFY(timer && timer->visible());
        QTRY_VERIFY(timer->canStart());
        timer->start();
        QTRY_VERIFY(timer->canPause());
        timer->pause();
        QTRY_VERIFY(timer->canResume());
        timer->resume();
        QTRY_VERIFY(timer->canPause());

        const auto port = peer.serverPort();
        const auto &calls = peer.requests;
        QCOMPARE(calls.size(), 9);
        const QByteArray get = "GET /api/v1/timer HTTP/1.1";
        const QByteArray manual = "POST /api/v1/timer/manual-pause HTTP/1.1";
        for (int i : {2, 4, 6, 8})
            QVERIFY(protectedEnvelope(calls[i], get, port));
        QVERIFY(protectedEnvelope(calls[3], "POST /api/v1/timer/start HTTP/1.1", port));
        QVERIFY(protectedEnvelope(calls[5], manual, port));
        QVERIFY(protectedEnvelope(calls[7], manual, port));
        const auto startId = operationId(calls[3].body);
        const auto pauseId = operationId(calls[5].body, true);
        const auto resumeId = operationId(calls[7].body, false);
        QVERIFY(!startId.isEmpty() && !pauseId.isEmpty() && !resumeId.isEmpty());
        QVERIFY(startId != pauseId && startId != resumeId && pauseId != resumeId);

        // Negative controls on copies only. Nothing here goes back to the peer.
        for (const auto &line : {"GET /api/v1/timer/ HTTP/1.1", "GET /api/v1/timers HTTP/1.1"}) {
            auto other = calls[2];
            other.line = line;
            QVERIFY(!protectedEnvelope(other, get, port));
        }
        auto other = calls[2];
        other.fields.insert("authorization", timerAuthorization());
        QVERIFY(!protectedEnvelope(other, get, port));
        other = calls[2];
        other.fields.replace("authorization", timerAuthorization().toLower());
        QVERIFY(!protectedEnvelope(other, get, port));
        QVERIFY(operationId(R"({"operation_id":"01","paused":"false"})", false).isEmpty());
        QVERIFY(operationId(R"({"operation_id":"01","extra":0})").isEmpty());
        QVERIFY(operationId(R"({"operation_id":"01","operation_id":"01"})").isEmpty());
        for (const auto &hex : {"", "0", "AB", "01z0", "01\n"})
            QVERIFY(
                operationId(QJsonDocument(QJsonObject{{"operation_id", hex}}).toJson()).isEmpty());
    }

    // #1600, AX: with both offers the program reads and corrects the timer on the new routes.
    void AX_adjustmentRequests() {
        const auto state = [](const char *mainMs) {
            return reply(200, "{\"timer\":" + active({{"main_ms", mainMs}}).body +
                                  ",\"revision\":\"" + QByteArray(66, '0') + "\"}");
        };
        auto accepted = compactExample("timer-result-accepted-credit.json");
        accepted.replace(R"("8")", R"("60000")").replace(R"("5")", R"("0")");
        accepted.replace(R"("main_adjustment_ms":"0")", R"("main_adjustment_ms":"60000")");
        accepted.replace(R"("3")", R"("0")");
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {
            negotiatedWith({"api.login.v1", "api.timer-lifecycle.v1", "api.timer-adjustment.v1"}),
            loginSuccess(), state("3600000"), reply(200, accepted), state("3660000")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QTRY_VERIFY(peer.requests.size() >= 3);
        const QByteArray get = "GET /api/v1/timer/adjustment HTTP/1.1";
        QCOMPARE(peer.requests[2].line, get);
        auto *timer = desktop.timerView();
        QTRY_VERIFY(timer->canPause());
        QVERIFY(QMetaObject::invokeMethod(timer, "addTime", Q_ARG(QString, "0:01"),
                                          Q_ARG(QString, QString())));
        QTRY_VERIFY(timer->view().displayedMain > 3600000ms);
        QCOMPARE(timer->property("correctionState").toString(), "Recorded");
        QCOMPARE(peer.requests.size(), 5);
        QVERIFY(protectedEnvelope(
            peer.requests[3], "POST /api/v1/timer/editorial-commands HTTP/1.1", peer.serverPort()));
        const auto body = QJsonDocument::fromJson(peer.requests[3].body).object();
        const QJsonObject payload{{"kind", "signed_delta"}, {"requested_ms", "60000"}};
        QVERIFY(body["payload"] == payload && !body.contains("reason") && body.size() == 3);
        // protectedEnvelope knows only the old read as one without a body.
        for (int i : {2, 4}) {
            const auto &[line, fields, content] = peer.requests[i];
            QVERIFY(line == get && content.isEmpty() && !fields.contains("content-type"));
            QVERIFY(fields.values("authorization") == QByteArrayList{timerAuthorization()});
        }
    }

    // #2069, W: with all offers each read brings the debt, and the correction stays as it is. One
    // minute repays 50 ms first, so that 3600000 + 59950 ms are left.
    void W_debtRequests() {
        const auto state = [](const char *mainMs, const QByteArray &debt) {
            return reply(200, "{\"timer\":" + active({{"main_ms", mainMs}}).body +
                                  ",\"revision\":\"" + QByteArray(66, '0') +
                                  "\",\"time_debt_ms\":\"" + debt + "\"}");
        };
        auto accepted = compactExample("timer-result-accepted-credit.json");
        accepted.replace(R"("8")", R"("60000")").replace(R"("5")", R"("50")");
        accepted.replace(R"(adjustment_ms":"0")", R"(adjustment_ms":"59950")");
        accepted.replace(R"("3")", R"("0")");
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedWith({"api.login.v1", "api.timer-lifecycle.v1",
                                        "api.timer-adjustment.v1", "api.timer-debt.v1"}),
                        loginSuccess(), state("3600000", "50"), reply(200, accepted),
                        state("3659950", "0")};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QTRY_VERIFY(peer.requests.size() >= 3);
        const QByteArray get = "GET /api/v1/timer/with-debt HTTP/1.1";
        QCOMPARE(peer.requests[2].line, get);
        auto *timer = desktop.timerView();
        QTRY_VERIFY(timer->canPause() && !timer->property("debt").toMap().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(timer, "addTime", Q_ARG(QString, "0:01"),
                                          Q_ARG(QString, QString())));
        QTRY_VERIFY(timer->view().displayedMain > 3600000ms);
        QCOMPARE(timer->property("correctionState").toString(), "Recorded");
        QVERIFY(timer->property("debt").toMap().isEmpty() && peer.requests.size() == 5);
        QVERIFY(protectedEnvelope(
            peer.requests[3], "POST /api/v1/timer/editorial-commands HTTP/1.1", peer.serverPort()));
        for (int i : {2, 4}) {
            const auto &[line, fields, content] = peer.requests[i];
            QVERIFY(line == get && content.isEmpty() && !fields.contains("content-type"));
            QVERIFY(fields.values("authorization") == QByteArrayList{timerAuthorization()});
        }
    }

    void D13_destroyDuringLogin() {
        FakeServer server;
        FakeClock clock;
        server.replies = {negotiatedLogin()};
        ConnectionModel connection(server, {}, {2s, 15}, clock);
        connection.start();
        const bool advertised = connection.hasCapability("api.login.v1");
        Peer peer;
        if (advertised)
            QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {loginSuccess()};
        QtHttpTransport transport(advertised ? peer.origin() : QUrl{});
        FakeClock wake;
        auto model = std::make_unique<LoginModel>(connection, transport, wake,
                                                  [&wake] { return wake.now(); });
        QPointer<LoginModel> guard(model.get());
        peer.beforeAnswer = [&] { model.reset(); };
        model->signIn(QString(8, 'u'), QString(8, 'a'));
        QCoreApplication::processEvents();
        QCOMPARE(peer.requests.size(), advertised ? 1 : 0);
        QCOMPARE(guard.isNull(), advertised);
    }

    void D14_negotiateEnvelope() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedEmpty()};
        QtHttpTransport transport(peer.origin());
        NegotiateClient(transport, {}).negotiate();
        QCOMPARE(peer.requests.size(), 1);
        checkPost(peer.requests.first(), "/api/v1/negotiate");
        QCOMPARE(QJsonDocument::fromJson(peer.requests.first().body),
                 QJsonDocument::fromJson(example("negotiate-minimum.json")));
    }

    void D15_loginEnvelope() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {loginSuccess()};
        QtHttpTransport transport(peer.origin());
        transport.post("/api/v1/login", loginBody());
        QCOMPARE(peer.requests.size(), 1);
        checkPost(peer.requests.first(), "/api/v1/login");
        QVERIFY(peer.requests.first().body == loginBody());
    }

    void D16_noCookieReplay() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        auto first = negotiatedLogin();
        first.headers.emplaceBack("Set-Cookie", "probe=1; Path=/");
        peer.answers = {first, loginSuccess()};
        QtHttpTransport transport(peer.origin());
        NegotiateClient(transport, {}).negotiate();
        transport.post("/api/v1/login", loginBody());
        QCOMPARE(peer.requests.size(), 2);
        checkPost(peer.requests.last(), "/api/v1/login");
    }

    void D17_noRedirect() {
        Peer peer;
        Peer other;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        QVERIFY2(other.start(), qPrintable(other.errorString()));
        other.answers = {loginSuccess()};
        peer.answers = {reply(302, example("failure-not-found.json"), "application/json",
                              {"Location: " + other.origin().toEncoded() + "/api/v1/login"})};
        QtHttpTransport transport(peer.origin());
        const auto result = transport.post("/api/v1/login", loginBody());
        QCOMPARE(peer.requests.size(), 1);
        QVERIFY(other.requests.isEmpty());
        QVERIFY(std::holds_alternative<HttpReply>(result));
        QCOMPARE(std::get<HttpReply>(result).status, 302); // D06 rejects this status
    }

    void D18_connected() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedEmpty()};
        QtHttpTransport transport(peer.origin());
        QCOMPARE(NegotiateClient(transport, {}).negotiate().state, ConnectionState::Connected);
        QCOMPARE(peer.requests.size(), 1);
    }

    void D19_incompatible() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {reply(409, example("failure-incompatible-version.json"), "application/json",
                              {"X-Subathon-Upgrade: compatible-client-or-server"})};
        QtHttpTransport transport(peer.origin());
        const auto outcome = NegotiateClient(transport, {}).negotiate();
        QCOMPARE(outcome.state, ConnectionState::Incompatible);
        QVERIFY(outcome.reason == IncompatibleReason::NoMutualVersion);
        QCOMPARE(peer.requests.size(), 1);
    }

    void D20_transferTimeout() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        QtHttpTransport transport(peer.origin(), 200ms);
        QElapsedTimer timer;
        timer.start();
        const auto result = transport.post("/api/v1/login", loginBody());
        QVERIFY(std::holds_alternative<TransportFailure>(result));
        QVERIFY(timer.elapsed() < 5000);
        if (!peer.requests.isEmpty()) {
            QCOMPARE(peer.requests.size(), 1);
            QVERIFY(timer.elapsed() >= 100);
        }
    }

    void D21_connectionRefused() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        const auto address = peer.origin();
        peer.close();
        QtHttpTransport transport(address);
        QVERIFY(std::holds_alternative<TransportFailure>(
            transport.post("/api/v1/negotiate", example("negotiate-minimum.json"))));
        FakeClock clock;
        ConnectionModel connection(transport, {}, {2s, 15}, clock);
        connection.start();
        QCOMPARE(connection.state(), ConnectionState::Offline);
        clock.advance(2s);
        QCOMPARE(connection.state(), ConnectionState::Reconnecting);
    }

    // #2042: only the trusted CA or the server's certificate differs between the rows.
    void H_https_data() {
        using Errors = QList<QSslError::SslError>;
        QTest::addColumn<QString>("trusted");
        QTest::addColumn<QString>("served");
        QTest::addColumn<Errors>("reasons"); // empty: the connection is accepted
        QTest::newRow("H1 trusted") << "trusted" << "address" << Errors{};
        // OpenSSL and Schannel name an unknown issuer differently.
        QTest::newRow("H2 unknown issuer")
            << "other" << "address"
            << Errors{QSslError::UnableToGetIssuerCertificate,
                      QSslError::UnableToGetLocalIssuerCertificate,
                      QSslError::UnableToVerifyFirstCertificate, QSslError::CertificateUntrusted};
        QTest::newRow("H3 wrong name")
            << "trusted" << "name" << Errors{QSslError::HostNameMismatch};
        QTest::newRow("H4 trusted again") << "trusted" << "address" << Errors{};
    }
    void H_https() {
        QFETCH(QString, trusted);
        QFETCH(QString, served);
        QFETCH(QList<QSslError::SslError>, reasons);
        QFile key(certificates_.filePath(served + ".key"));
        QVERIFY(key.open(QIODevice::ReadOnly));
        TlsPeer peer(certificate(served), QSslKey(&key, QSsl::Rsa));
        QVERIFY2(peer.listen(QHostAddress::LocalHost, 0), qPrintable(peer.errorString()));
        peer.http.answers = {negotiatedEmpty()};

        const auto before = QSslConfiguration::defaultConfiguration();
        const auto restore =
            qScopeGuard([&before] { QSslConfiguration::setDefaultConfiguration(before); });
        auto trust = before;
        trust.setCaCertificates({certificate(trusted)});
        QSslConfiguration::setDefaultConfiguration(trust);

        QtHttpTransport transport(
            QUrl(QStringLiteral("https://127.0.0.1:%1").arg(peer.serverPort())));
        const auto result = transport.post("/api/v1/negotiate", example("negotiate-minimum.json"));
        QVERIFY(peer.handshakes > 0);
        if (reasons.isEmpty()) {
            QVERIFY(std::holds_alternative<HttpReply>(result));
            QCOMPARE(std::get<HttpReply>(result).status, 200);
            QCOMPARE(peer.http.requests.size(), 1);
            QVERIFY(peer.bytes > 0); // the count that must stay 0 below does count
            checkPost(peer.http.requests.first(), "/api/v1/negotiate");
            QCOMPARE(QJsonDocument::fromJson(peer.http.requests.first().body),
                     QJsonDocument::fromJson(example("negotiate-minimum.json")));
            return;
        }
        QVERIFY(std::holds_alternative<TransportFailure>(result));
        // Count only after the server has read everything up to the end of that connection.
        QTRY_VERIFY(!peer.newest || peer.newest->state() == QAbstractSocket::UnconnectedState);
        QCOMPARE(peer.bytes, 0);

        // The transport hides the reason. A socket with the same settings names it.
        QList<QSslError::SslError> errors;
        QSslSocket probe;
        connect(&probe, &QSslSocket::sslErrors, &probe, [&errors](const QList<QSslError> &found) {
            for (const auto &error : found)
                errors << error.error();
        });
        probe.connectToHostEncrypted("127.0.0.1", peer.serverPort());
        QTRY_VERIFY(!errors.isEmpty());
        if (reasons.size() == 1)
            QCOMPARE(errors, reasons);
        for (const auto error : std::as_const(errors))
            QVERIFY2(reasons.contains(error), qPrintable(QSslError(error).errorString()));
    }

    void D24_composedLogin() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedLogin(), loginSuccess()};
        DesktopApplication desktop;
        QVERIFY(desktop.connectToServer(peer.origin().toString()));
        QVERIFY(desktop.connection() && desktop.login());
        QCOMPARE(desktop.connection()->state(), ConnectionState::Connected);
        const auto fields = QJsonDocument::fromJson(loginBody()).object();
        desktop.login()->signIn(fields.value("username").toString(),
                                fields.value("password").toString());
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
        QCOMPARE(peer.requests.size(), 2);
        checkPost(peer.requests[0], "/api/v1/negotiate");
        checkPost(peer.requests[1], "/api/v1/login");
        QVERIFY(QJsonDocument::fromJson(peer.requests[1].body).object() == fields);
    }

    // #1187 D03 on the wire, through the composed application.
    void setupD03_wire() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedWith({"api.login.v1", "api.owner-setup.v1"}), setupSuccess()};
        DesktopApplication desktop;
        QVERIFY(connectWithSetup(desktop, peer));
        desktop.ownerSetup()->submit(QString(26, '0'), QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(peer.requests.size(), 2);
        checkPost(peer.requests[0], "/api/v1/negotiate");
        checkSetupPost(peer.requests[1]);
        QCOMPARE(desktop.ownerSetup()->recoveryCodes().size(), 8);
    }

    // #1187 D10: login after setup keeps Origin and X-Subathon-CSRF absent (login l.68).
    void setupD10_loginAfterSetup() {
        Peer peer;
        QVERIFY2(peer.start(), qPrintable(peer.errorString()));
        peer.answers = {negotiatedWith({"api.login.v1", "api.owner-setup.v1"}), setupSuccess(),
                        loginSuccess()};
        DesktopApplication desktop;
        QVERIFY(connectWithSetup(desktop, peer));
        desktop.ownerSetup()->submit(QString(26, '0'), QString(8, 'u'), QString(8, 'p'));
        desktop.ownerSetup()->acknowledgeCodes();
        desktop.login()->signIn(QString(8, 'u'), QString(8, 'p'));
        QCOMPARE(peer.requests.size(), 3);
        checkSetupPost(peer.requests[1]);
        checkPost(peer.requests[2], "/api/v1/login");
        QCOMPARE(desktop.login()->state(), LoginModel::State::SignedIn);
    }
};

QTEST_GUILESS_MAIN(DesktopTransportTests)
#include "desktop_transport_tests.moc"
