// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/appearance_model.hpp"
#include "subathon/desktop/connection_state.hpp"
#include "subathon/desktop/timer_view_model.hpp"

#include <QtQml/qqmlregistration.h>

// Exposes the client enums to the Subathon.Desktop QML module without making the Core-only
// client library depend on Qt Qml: Connection.<ConnectionState value>,
// AppearanceModel.<Appearance value> and TimerViewModel.<value of its enums>. Model instances are
// supplied by the application.
namespace subathon::desktop::qml {

namespace ConnectionForeign {
Q_NAMESPACE
QML_NAMED_ELEMENT(Connection)
QML_FOREIGN_NAMESPACE(subathon::desktop)
} // namespace ConnectionForeign

struct AppearanceModelForeign {
    Q_GADGET
    QML_FOREIGN(subathon::desktop::AppearanceModel)
    QML_NAMED_ELEMENT(AppearanceModel)
    QML_UNCREATABLE("Supplied by the application")
};

struct TimerViewModelForeign {
    Q_GADGET
    QML_FOREIGN(subathon::desktop::TimerViewModel)
    QML_NAMED_ELEMENT(TimerViewModel)
    QML_UNCREATABLE("Supplied by the application")
};

} // namespace subathon::desktop::qml
