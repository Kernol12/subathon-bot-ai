// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QClipboard>
#include <QGuiApplication>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace subathon::desktop::qml {

// Copies the recovery codes or a new link for OBS on the user's click: one per line, no final
// line break. Only the ordinary clipboard is written, and nothing is kept here.
class OrbitClipboard : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

  public:
    using QObject::QObject;

    Q_INVOKABLE void copy(const QStringList &codes) const {
        QGuiApplication::clipboard()->setText(codes.join(u'\n'), QClipboard::Clipboard);
    }
};

} // namespace subathon::desktop::qml
