// SPDX-License-Identifier: GPL-3.0-or-later
#include "retranslation.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QQmlEngine>

namespace subathon::desktop::qml {
namespace {

// Owned by the engine; retranslates it on every application LanguageChange.
class EngineRetranslator : public QObject {
  public:
    explicit EngineRetranslator(QQmlEngine *engine) : QObject(engine), engine_(engine) {
        setObjectName(kName);
        QCoreApplication::instance()->installEventFilter(this);
    }

    static constexpr const char *kName = "subathon.desktop.retranslator";

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched == QCoreApplication::instance() && event->type() == QEvent::LanguageChange)
            engine_->retranslate();
        return false;
    }

  private:
    QQmlEngine *engine_;
};

} // namespace

void Retranslation::componentComplete() {
    QQmlEngine *engine = qmlEngine(this);
    if (engine &&
        !engine->findChild<QObject *>(EngineRetranslator::kName, Qt::FindDirectChildrenOnly))
        new EngineRetranslator(engine);
}

} // namespace subathon::desktop::qml
