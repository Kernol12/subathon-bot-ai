// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace subathon::desktop {

// One key of the preferences file that the appearance and the language share. Without an absolute
// path nothing is read or saved. A missing, unreadable or damaged file reads as no text.
inline QString readPreference(const QString &path, const QString &key) {
    const QFileInfo file(path);
    if (!QDir::isAbsolutePath(path) || !file.isFile() || !file.isReadable())
        return {};
    const QSettings settings(path, QSettings::IniFormat);
    const auto value = settings.value(key);
    const bool text = value.typeId() == QMetaType::QString;
    return text && settings.status() == QSettings::NoError ? value.toString() : QString();
}

// Reads the file again and saves this key alone, so that the others stay. False: not saved.
inline bool savePreference(const QString &path, const QString &key, const QString &value) {
    const QFileInfo file(path);
    if (!QDir::isAbsolutePath(path) ||
        (file.exists() && (!file.isFile() || !file.isReadable() || !file.isWritable())) ||
        !QDir().mkpath(file.absolutePath()) || !QFileInfo(file.absolutePath()).isWritable())
        return false;
    QSettings settings(path, QSettings::IniFormat);
    if (!settings.isWritable())
        return false;
    settings.setValue(key, value);
    settings.sync();
    return settings.status() == QSettings::NoError;
}

} // namespace subathon::desktop
