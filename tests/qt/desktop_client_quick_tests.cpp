// SPDX-License-Identifier: GPL-3.0-or-later
// DESKTOP-001A (#1154): Qt Quick Test runner for the Subathon.Desktop shell module. The tests
// live in desktop_client_qml/tst_*.qml; the examples table is in tst_shell.qml.
#include "desktop_client_fake_server.hpp"

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_model.hpp"
#include "subathon/desktop/language_model.hpp"

#include <QQmlContext>
#include <QQmlEngine>
#include <QtQml/qqmlextensionplugin.h>
#include <QtQuickTest>

#include <memory>

Q_IMPORT_QML_PLUGIN(Subathon_DesktopPlugin)

using namespace subathon::desktop;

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
    std::unique_ptr<LanguageModel> language_;
    std::unique_ptr<AppearanceModel> appearance_;
    std::unique_ptr<ConnectionModel> connection_;
};

QUICK_TEST_MAIN_WITH_SETUP(desktop_client_quick, DesktopQuickSetup)
#include "desktop_client_quick_tests.moc"
