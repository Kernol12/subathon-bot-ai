// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/appearance_model.hpp"

namespace subathon::desktop {

// Tests-stage stubs (DESKTOP-001A): fixed System choice, never dark, no change signals.
AppearanceModel::AppearanceModel(bool, QObject *parent) : QObject(parent) {}

AppearanceModel::Appearance AppearanceModel::appearance() const { return Appearance::System; }
void AppearanceModel::setAppearance(Appearance) {}
bool AppearanceModel::dark() const { return false; }
void AppearanceModel::setSystemDark(bool) {}

} // namespace subathon::desktop
