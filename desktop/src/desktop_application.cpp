// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/desktop_application.hpp"

namespace subathon::desktop {

struct DesktopApplication::Models {};

DesktopApplication::DesktopApplication(QObject *parent) : QObject(parent) {}
DesktopApplication::DesktopApplication(NegotiateTransport &, Clock &, QObject *parent)
    : QObject(parent) {}
DesktopApplication::~DesktopApplication() = default;

bool DesktopApplication::loadShell(QQmlApplicationEngine &) { return false; }
bool DesktopApplication::connectToServer(const QString &) { return false; }
ConnectionModel *DesktopApplication::connection() const { return nullptr; }
LoginModel *DesktopApplication::login() const { return nullptr; }
const Clock *DesktopApplication::clock() const { return nullptr; }
RetryPolicy DesktopApplication::retryPolicy() const { return {}; }

} // namespace subathon::desktop
