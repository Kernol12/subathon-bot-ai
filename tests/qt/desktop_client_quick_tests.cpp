// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001A (#1154): Qt Quick Test runner for the Subathon.Desktop shell module. The tests
// live in desktop_client_qml/tst_*.qml; the examples table is in tst_shell.qml.
#include "desktop_client_fake_server.hpp"
#include "desktop_guided_setup_fixture.hpp"
#include "desktop_milestone_view_fixture.hpp"
#include "desktop_provider_fixture.hpp"
#include "desktop_timer_view_fixture.hpp"
#include <QClipboard>
#include <QGuiApplication>

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/desktop_application.hpp"
#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/owner_setup_model.hpp"

#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QtQml/qqmlextensionplugin.h>
#include <QtQuickTest>

#include <algorithm>
#include <memory>

Q_IMPORT_QML_PLUGIN(Subathon_DesktopPlugin)

using namespace subathon::desktop;

// A fresh pair of models per login row, independent of the DESKTOP-001A window fixture.
class LoginFixture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *connection READ connection NOTIFY prepared)
    Q_PROPERTY(QObject *login READ login NOTIFY prepared)
    Q_PROPERTY(QObject *desktop READ desktop NOTIFY prepared)
    Q_PROPERTY(QObject *ownerSetup READ ownerSetup NOTIFY prepared)

  public:
    QObject *connection() const { return connection_.get(); }
    QObject *login() const { return login_.get(); }
    QObject *desktop() const { return desktop_.get(); }
    QObject *ownerSetup() const { return setup_.get(); }

    Q_INVOKABLE int calls() const { return static_cast<int>(server_.calls.size()); }
    Q_INVOKABLE int setupCalls() const {
        return static_cast<int>(
            std::count_if(server_.calls.begin(), server_.calls.end(),
                          [](const auto &call) { return call.path == u"/api/v1/owner-setup"; }));
    }

    Q_INVOKABLE void prepare(const QString &scenario) {
        using namespace std::chrono_literals;
        setup_.reset();
        login_.reset();
        connection_.reset();
        desktop_.reset();
        clock_.cancel();
        server_.calls.clear();
        server_.replies = {test::negotiatedLogin()};
        server_.loginReplies = {test::loginSuccess()};
        server_.setupReplies = {test::setupSuccess()};
        // #1187: "setup" advertises login and owner setup; "setup-absent" login only.
        if (scenario.startsWith(u"setup") && scenario != u"setup-absent")
            server_.replies = {test::negotiatedWith({"api.login.v1", "api.owner-setup.v1"})};
        if (scenario == u"setup-unavailable")
            server_.setupReplies = {test::setupRefused()};
        if (scenario == u"409" || scenario == u"422") {
            const auto *file = scenario == u"409" ? "failure-incompatible-version.json"
                                                  : "failure-unsupported-capability.json";
            server_.replies = {test::reply(scenario.toInt(), test::example(file),
                                           "application/json",
                                           {"X-Subathon-Upgrade: compatible-client-or-server"})};
        } else if (scenario == u"offline" || scenario == u"reconnecting") {
            server_.replies.clear();
        } else if (scenario == u"absent") {
            server_.replies = {test::negotiatedEmpty()};
        } else if (scenario == u"refused") {
            server_.loginReplies = {test::loginRefused()};
        } else if (scenario == u"failed") {
            server_.loginReplies = {test::reply(400, test::example("failure-invalid-json.json"))};
        } else if (scenario == u"unavailable") {
            server_.loginReplies = {test::reply(503, test::example("failure-unavailable.json"))};
        }
        desktop_ = std::make_unique<DesktopApplication>(server_, clock_);
        connection_ =
            std::make_unique<ConnectionModel>(server_, QStringList{}, RetryPolicy{2s, 2}, clock_);
        login_ = std::make_unique<LoginModel>(*connection_, server_);
        setup_ = std::make_unique<OwnerSetupModel>(*connection_, server_);
        if (scenario != u"connecting")
            connection_->start();
        if (scenario == u"offline" || scenario == u"reconnecting")
            clock_.advance(2s);
        if (scenario == u"offline")
            clock_.advance(2s);
        emit prepared();
    }

  signals:
    void prepared();

  private:
    test::FakeServer server_;
    test::FakeClock clock_;
    std::unique_ptr<DesktopApplication> desktop_;
    std::unique_ptr<ConnectionModel> connection_;
    std::unique_ptr<LoginModel> login_;
    std::unique_ptr<OwnerSetupModel> setup_;
};

// A fresh shell scenario with the same deterministic clock and protected port as T01-T18.
class TimerScenario final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *connection READ connection CONSTANT)
    Q_PROPERTY(QObject *login READ login CONSTANT)
    Q_PROPERTY(QObject *timerView READ timerView CONSTANT)

  public:
    QObject *connection() { return &rig.connection; }
    QObject *login() { return &rig.login; }
    QObject *timerView() { return &rig.timer; }

    Q_INVOKABLE int calls() const { return static_cast<int>(rig.wire.calls.size()); }
    Q_INVOKABLE bool ready() { return rig.wire.read(test::ready()); }
    Q_INVOKABLE bool started() {
        return !rig.wire.command().isEmpty() && rig.wire.answer(test::disposition("started")) &&
               rig.wire.read(test::active());
    }
    Q_INVOKABLE bool paused() {
        return !rig.wire.command(true).isEmpty() && rig.wire.answer(test::disposition("applied")) &&
               rig.wire.read(test::paused());
    }
    Q_INVOKABLE bool uncertainResume() {
        resumeId = rig.wire.command(false);
        return !resumeId.isEmpty() && rig.wire.answer(test::unknownOutcome());
    }
    Q_INVOKABLE bool stillPaused() { return rig.wire.read(test::paused()); }
    Q_INVOKABLE bool retried() const {
        return !resumeId.isEmpty() && rig.wire.command(false) == resumeId;
    }

  private:
    test::TimerRig rig;
    QString resumeId;
};

// Load the real shell through DesktopApplication. Only its network ports are scripted.
class MilestoneScenario final : public QObject {
    Q_OBJECT

    struct Server : test::FakeServer,
                    test::ProgressPeer,
                    test::ProviderPeer,
                    test::SetupPeer,
                    TimerTransport {
        void request(Kind kind, const QByteArray &, const QByteArray &,
                     TimerTransport::Completion completion) override {
            if (kind == Kind::Read)
                completion(test::paused());
        }
        void cancel() override {}
    };
    struct Shell {
        Server server;
        test::FakeClock reconnect;
        DesktopApplication desktop{server, reconnect};
        QQmlApplicationEngine engine;
    };
    std::unique_ptr<QTemporaryDir> profile;
    std::unique_ptr<Shell> shell;

  public:
    Q_INVOKABLE QObject *open() { return load({}); }
    Q_INVOKABLE QObject *openWithPreferences(bool fresh) {
        if (fresh)
            profile = std::make_unique<QTemporaryDir>();
        if (!profile || !profile->isValid())
            return nullptr;
        return load(profile->filePath("preferences.ini"));
    }
    Q_INVOKABLE QObject *openProviders() { return load({}, true); }
    Q_INVOKABLE bool providersPending() const { return bool(shell->server.current); }
    Q_INVOKABLE bool answerProviders(bool known) {
        return shell->server.deliver(test::providers(known));
    }
    Q_INVOKABLE QString copiedLine() const { return QGuiApplication::clipboard()->text(); }

    Q_INVOKABLE QObject *openGuide(bool status, bool trial, bool panels) {
        return load({}, false, test::setupCapabilities(status, trial, panels));
    }
    Q_INVOKABLE bool setupPending() const { return bool(shell->server.get.pending); }
    Q_INVOKABLE bool setupReply(int code) {
        auto &read = shell->server.get;
        if (code == 0 || code == 1)
            return read.deliver(test::setupSample(code == 1));
        if (code == 2)
            return read.deliver(test::blockedSetup());
        return read.deliver(code == 503 ? test::unavailable() : test::reply(code, {}));
    }
    Q_INVOKABLE bool trialReply(bool numeric) {
        return !shell->server.submitted.isEmpty() && shell->server.submitted.last() == "100" &&
               shell->server.postTrial.deliver(numeric ? test::trialSample()
                                                       : test::refusedTrial("missing_fact"));
    }
    Q_INVOKABLE void loseServer() {
        shell->server.replies.clear();
        shell->desktop.connection()->transportLost();
    }
    Q_INVOKABLE bool reconnectGuide(bool replace) {
        shell->server.replies = {test::setupCapabilities()};
        if (replace)
            return shell->desktop.connectToServer("http://127.0.0.1");
        shell->reconnect.advance(std::chrono::seconds(2));
        return shell->desktop.connection()->state() == ConnectionState::Connected;
    }

    QObject *load(const QString &preferences, bool providers = false,
                  std::optional<HttpReply> guide = {}) {
        shell = std::make_unique<Shell>();
        shell->server.replies = {providers ? test::providerCapabilities()
                                           : test::bothCapabilities()};
        if (guide)
            shell->server.replies = {*guide};
        shell->server.loginReplies = {test::loginSuccess()};
        if (!shell->desktop.loadShell(shell->engine, preferences) ||
            !shell->desktop.connectToServer("http://127.0.0.1"))
            return nullptr;
        auto *window = shell->engine.rootObjects().first();
        QQmlEngine::setObjectOwnership(window, QQmlEngine::CppOwnership);
        return window;
    }
    Q_INVOKABLE void close() { shell.reset(); }

    // Qt 6.12.0 exposes var values from the window's other QML engine, whose memory
    // close() frees (QTBUG-60984). Read them here and keep both models owned by C++.
    Q_INVOKABLE QObject *appearanceModel() const { return windowModel("appearance"); }
    Q_INVOKABLE QObject *languageModel() const { return windowModel("language"); }

    Q_INVOKABLE bool signIn() {
        auto *login = shell->desktop.login();
        login->signIn(QString(8, 'u'), QString(8, 'p'));
        return login->state() == LoginModel::State::SignedIn;
    }
    Q_INVOKABLE int reads() const {
        return static_cast<const test::ProgressPeer &>(shell->server).calls;
    }
    Q_INVOKABLE bool pending() const { return bool(shell->server.pending); }
    Q_INVOKABLE bool answer(int row) {
        if (row == 403)
            return shell->server.answer(test::reply(403, {}));
        if (row == 503)
            return shell->server.answer(test::unavailable());
        if (row == 400)
            return shell->server.answer(test::reply(400, {}));
        return row >= 1 && row <= 5 && shell->server.answer(test::progressExample(row));
    }

  private:
    QObject *windowModel(const char *name) const {
        if (!shell || shell->engine.rootObjects().isEmpty())
            return nullptr;
        auto *model = shell->engine.rootObjects().first()->property(name).value<QObject *>();
        if (model)
            QQmlEngine::setObjectOwnership(model, QQmlEngine::CppOwnership);
        return model;
    }
};

// Supplies the application models as context properties: languageModel (detected en_US,
// nothing saved), appearanceModel (system light) and connectionModel, whose fake server answers
// negotiated-empty.json (A01). Models are created after the application exists.
class DesktopQuickSetup : public QObject {
    Q_OBJECT

  public slots:
    void qmlEngineAvailable(QQmlEngine *engine) {
        language_ = std::make_unique<LanguageModel>(QStringLiteral("en_US"), std::nullopt);
        appearance_ = std::make_unique<AppearanceModel>(false);
        server_.replies = {test::negotiatedEmpty()};
        connection_ = std::make_unique<ConnectionModel>(
            server_, QStringList{}, RetryPolicy{std::chrono::milliseconds(1000), 2}, clock_);
        timerScenario_ = std::make_unique<TimerScenario>();
        engine->rootContext()->setContextProperty("milestoneScenario", &milestoneScenario_);
        engine->rootContext()->setContextProperty("timerScenario", timerScenario_.get());
        engine->rootContext()->setContextProperty("loginFixture", &loginFixture_);
        engine->rootContext()->setContextProperty("languageModel", language_.get());
        engine->rootContext()->setContextProperty("appearanceModel", appearance_.get());
        engine->rootContext()->setContextProperty("connectionModel", connection_.get());
    }

    void cleanupTestCase() {
        connection_.reset();
        appearance_.reset();
        language_.reset();
    }

  private:
    test::FakeServer server_;
    test::FakeClock clock_;
    MilestoneScenario milestoneScenario_;
    LoginFixture loginFixture_;
    std::unique_ptr<TimerScenario> timerScenario_;
    std::unique_ptr<LanguageModel> language_;
    std::unique_ptr<AppearanceModel> appearance_;
    std::unique_ptr<ConnectionModel> connection_;
};

QUICK_TEST_MAIN_WITH_SETUP(desktop_client_quick, DesktopQuickSetup)
#include "desktop_client_quick_tests.moc"
