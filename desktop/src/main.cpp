// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/desktop_application.hpp"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QStandardPaths>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(Subathon_DesktopPlugin)

int main(int argc, char **argv) {
    using namespace subathon::desktop;
    if (!limitDiskCaches(nativePlatform))
        return 1;
    QGuiApplication app(argc, argv);
    useBuiltInFont(); // The program also opens without it.
    QString settings;
#ifdef Q_OS_LINUX
    QCoreApplication::setApplicationName(QStringLiteral("subathon-desktop"));
    settings = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
#endif
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Subathon"));
    DesktopApplication desktop;
    QQmlApplicationEngine engine;
    if (!desktop.loadShell(engine,
                           preferencesPath(nativePlatform, app.applicationDirPath(), settings)))
        return 1;
    return app.exec();
}
