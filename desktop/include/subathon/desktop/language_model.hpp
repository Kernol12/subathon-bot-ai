// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLocale>
#include <QObject>
#include <QString>

#include <memory>
#include <optional>

class QTranslator;

namespace subathon::desktop {

// Interface language: "en" or "de". A saved choice wins; otherwise the detected locale's
// language is used, falling back to English. The model installs the generated catalog for the
// language as an application QTranslator (looked up with qtTrId) and swaps it live. It never
// changes the number/date locale (specification §12). Only fromPreferences() keeps the choice in
// a file, and beside it the format of numbers and dates, which is a choice of its own. The
// translator is removed again when the model is destroyed.
class LanguageModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)
    Q_PROPERTY(QString formatChoice READ formatChoice WRITE setFormatChoice NOTIFY formatChanged)
    Q_PROPERTY(bool saveFailed READ saveFailed NOTIFY saveFailedChanged)

  public:
    // `detectedLocale` is a QLocale name such as "de_DE".
    LanguageModel(const QString &detectedLocale, std::optional<QString> savedLanguage,
                  QObject *parent = nullptr);
    ~LanguageModel() override;

    // Starts with the language saved in the file `path`, else with the detected one, and saves
    // nothing. Later each accepted setLanguage() is saved there, also for the language in use. With
    // an empty or relative path, or after a failed save, the choice lasts only for this session.
    static std::unique_ptr<LanguageModel> fromPreferences(const QString &detectedLocale,
                                                          const QString &path);

    QString language() const;
    // Without a chosen format each view keeps its own way.
    const std::optional<QLocale> &formatLocale() const { return formatLocale_; }
    QString formatChoice() const { return formatLocale_ ? formatLocale_->name() : QString(); }
    // Takes "en_US", "de_DE" or nothing, and saves it as setLanguage() does. Ignores anything else.
    void setFormatChoice(const QString &name);
    // As in AppearanceModel, for either choice. Only the same one, once it is saved, ends it.
    bool saveFailed() const { return saveFailed_ || formatFailed_; }

    // Switches to "en" or "de" immediately and returns true; refuses anything else.
    Q_INVOKABLE bool setLanguage(const QString &language);

  signals:
    void languageChanged();
    void formatChanged();
    void displayChanged(); // after either
    void saveFailedChanged();

  private:
    QString language_;
    QString preferences_;
    std::optional<QLocale> formatLocale_;
    bool saveFailed_ = false, formatFailed_ = false;
    std::unique_ptr<QTranslator> translator_;
};

} // namespace subathon::desktop
