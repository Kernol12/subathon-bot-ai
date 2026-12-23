// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/desktop_application.hpp"

#include <QDir>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QStandardPaths>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(Subathon_DesktopPlugin)

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QString preferences;
#ifdef Q_OS_LINUX
    QCoreApplication::setApplicationName(QStringLiteral("subathon-desktop"));
    const auto root = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (!root.isEmpty() && QDir::isAbsolutePath(root))
        preferences = QDir(root).filePath(QStringLiteral("preferences.ini"));
#endif
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Subathon"));
    subathon::desktop::DesktopApplication desktop;
    QQmlApplicationEngine engine;
    if (!desktop.loadShell(engine, preferences))
        return 1;
    return app.exec();
}
