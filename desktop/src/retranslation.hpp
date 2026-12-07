// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QQmlParserStatus>
#include <QtQml/qqmlregistration.h>

namespace subathon::desktop::qml {

// Declared in each shell component: once per QML engine it watches the application for
// LanguageChange (sent synchronously when LanguageModel swaps its QTranslator) and calls
// QQmlEngine::retranslate(), so qsTrId labels follow a language switch immediately.
class Retranslation : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT

  public:
    using QObject::QObject;

    void classBegin() override {}
    void componentComplete() override;
};

} // namespace subathon::desktop::qml
