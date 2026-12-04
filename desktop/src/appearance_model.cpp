// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/appearance_model.hpp"

namespace subathon::desktop {

AppearanceModel::AppearanceModel(bool systemDark, QObject *parent)
    : QObject(parent), systemDark_(systemDark) {}

AppearanceModel::Appearance AppearanceModel::appearance() const { return appearance_; }

void AppearanceModel::setAppearance(Appearance appearance) { update(appearance, systemDark_); }

bool AppearanceModel::dark() const {
    return appearance_ == Appearance::Dark || (appearance_ == Appearance::System && systemDark_);
}

void AppearanceModel::setSystemDark(bool systemDark) { update(appearance_, systemDark); }

void AppearanceModel::update(Appearance appearance, bool systemDark) {
    const bool wasDark = dark();
    const bool choiceChanged = appearance_ != appearance;
    appearance_ = appearance;
    systemDark_ = systemDark;
    if (choiceChanged)
        emit appearanceChanged();
    if (dark() != wasDark)
        emit darkChanged();
}

} // namespace subathon::desktop
