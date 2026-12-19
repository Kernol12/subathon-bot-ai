// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/desktop_application.hpp"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QtQml/qqmlextensionplugin.h>

Q_IMPORT_QML_PLUGIN(Subathon_DesktopPlugin)

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Subathon"));
    subathon::desktop::DesktopApplication desktop;
    QQmlApplicationEngine engine;
    if (!desktop.loadShell(engine))
        return 1;
    return app.exec();
}
