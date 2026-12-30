// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/appearance_model.hpp"

#include "preferences.hpp"

#include <utility>

namespace subathon::desktop {

namespace {
using Appearance = AppearanceModel::Appearance;

Appearance loadAppearance(const QString &path) {
    const auto value = readPreference(path, QStringLiteral("appearance"));
    if (value == QStringLiteral("dark"))
        return Appearance::Dark;
    if (value == QStringLiteral("light"))
        return Appearance::Light;
    return Appearance::System;
}

bool saveAppearance(const QString &path, Appearance choice) {
    QString value = QStringLiteral("system");
    if (choice == Appearance::Light)
        value = QStringLiteral("light");
    else if (choice == Appearance::Dark)
        value = QStringLiteral("dark");
    return savePreference(path, QStringLiteral("appearance"), value);
}
} // namespace

AppearanceModel::AppearanceModel(bool systemDark, QObject *parent)
    : QObject(parent), systemDark_(systemDark) {}

AppearanceModel::AppearanceModel(Qt::ColorScheme scheme, const QString &preferences,
                                 QObject *parent)
    : AppearanceModel(scheme == Qt::ColorScheme::Dark, parent) {
    if (preferences.isEmpty() || !QDir::isAbsolutePath(preferences))
        return;
    appearance_ = loadAppearance(preferences);
    connect(this, &AppearanceModel::appearanceChanged, this, [this, preferences] {
        // A failed save leaves the current selection active for this session.
        const bool failed = !saveAppearance(preferences, appearance_);
        if (std::exchange(saveFailed_, failed) != failed)
            emit saveFailedChanged();
    });
}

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
