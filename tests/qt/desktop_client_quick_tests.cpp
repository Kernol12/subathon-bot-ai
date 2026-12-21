// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001A (#1154): Qt Quick Test runner for the Subathon.Desktop shell module. The tests
// live in desktop_client_qml/tst_*.qml; the examples table is in tst_shell.qml.
#include "desktop_client_fake_server.hpp"
#include "desktop_timer_view_fixture.hpp"

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/desktop_application.hpp"
#include "subathon/desktop/language_model.hpp"
#include "subathon/desktop/owner_setup_model.hpp"

#include <QQmlContext>
#include <QQmlEngine>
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
            server_.replies = {test::reply(scenario.toInt(), test::example(file), "application/json",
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
        connection_ = std::make_unique<ConnectionModel>(server_, QStringList{}, RetryPolicy{2s, 2},
                                                        clock_);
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
    LoginFixture loginFixture_;
    std::unique_ptr<TimerScenario> timerScenario_;
    std::unique_ptr<LanguageModel> language_;
    std::unique_ptr<AppearanceModel> appearance_;
    std::unique_ptr<ConnectionModel> connection_;
};

QUICK_TEST_MAIN_WITH_SETUP(desktop_client_quick, DesktopQuickSetup)
#include "desktop_client_quick_tests.moc"
