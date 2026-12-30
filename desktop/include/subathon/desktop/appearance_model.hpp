// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>

namespace subathon::desktop {

// The user's Light/Dark/System choice (default System) and the effective dark flag the shell
// binds to. System follows the injected system appearance; every change applies immediately
// (specification §12). An empty preferences filename keeps the choice in memory only.
class AppearanceModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(Appearance appearance READ appearance WRITE setAppearance NOTIFY appearanceChanged)
    Q_PROPERTY(bool dark READ dark NOTIFY darkChanged)
    Q_PROPERTY(bool saveFailed READ saveFailed NOTIFY saveFailedChanged)

  public:
    enum class Appearance { System, Light, Dark };
    Q_ENUM(Appearance)

    // `systemDark` is the current system appearance; the platform adapter reports later
    // changes through setSystemDark().
    explicit AppearanceModel(bool systemDark, QObject *parent = nullptr);
    // Reads the choice from the file `preferences` now and saves it there on each change. An empty
    // or relative name keeps it in memory only.
    AppearanceModel(Qt::ColorScheme scheme, const QString &preferences, QObject *parent = nullptr);

    Appearance appearance() const;
    void setAppearance(Appearance appearance);
    bool dark() const;
    // The last choice could not be saved. Never true without a file to save it in.
    bool saveFailed() const { return saveFailed_; }

    Q_INVOKABLE void setSystemDark(bool systemDark);

  signals:
    void appearanceChanged();
    void darkChanged();
    void saveFailedChanged();

  private:
    // Applies a change and emits darkChanged only when the effective dark flag changed.
    void update(Appearance appearance, bool systemDark);

    Appearance appearance_ = Appearance::System;
    bool systemDark_ = false;
    bool saveFailed_ = false;
};

} // namespace subathon::desktop
