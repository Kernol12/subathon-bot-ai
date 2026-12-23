// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/appearance_model.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace subathon::desktop {

namespace {
using Appearance = AppearanceModel::Appearance;

Appearance loadAppearance(const QString &path) {
    const QFileInfo file(path);
    if (!file.isFile() || !file.isReadable())
        return Appearance::System;

    QSettings settings(path, QSettings::IniFormat);
    const auto value = settings.value(QStringLiteral("appearance"));
    if (settings.status() != QSettings::NoError || value.typeId() != QMetaType::QString)
        return Appearance::System;
    if (value.toString() == QStringLiteral("dark"))
        return Appearance::Dark;
    if (value.toString() == QStringLiteral("light"))
        return Appearance::Light;
    return Appearance::System;
}

bool saveAppearance(const QString &path, Appearance choice) {
    const QFileInfo file(path);
    if (file.exists() && (!file.isFile() || !file.isReadable() || !file.isWritable()))
        return false;
    if (!QDir().mkpath(file.absolutePath()) || !QFileInfo(file.absolutePath()).isWritable())
        return false;

    QSettings settings(path, QSettings::IniFormat);
    if (!settings.isWritable())
        return false;
    QString value = QStringLiteral("system");
    if (choice == Appearance::Light)
        value = QStringLiteral("light");
    else if (choice == Appearance::Dark)
        value = QStringLiteral("dark");
    settings.setValue(QStringLiteral("appearance"), value);
    settings.sync();
    return settings.status() == QSettings::NoError;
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
        (void)saveAppearance(preferences, appearance_);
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
