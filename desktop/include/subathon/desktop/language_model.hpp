// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QString>

#include <memory>
#include <optional>

class QTranslator;

namespace subathon::desktop {

// Interface language: "en" or "de". A saved choice wins; otherwise the detected locale's
// language is used, falling back to English. The model installs the generated catalog for the
// language as an application QTranslator (looked up with qtTrId) and swaps it live. It never
// changes the number/date locale (specification §12). Persisting the choice is outside
// DESKTOP-001A. The translator is removed again when the model is destroyed.
class LanguageModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)

  public:
    // `detectedLocale` is a QLocale name such as "de_DE".
    LanguageModel(const QString &detectedLocale, std::optional<QString> savedLanguage,
                  QObject *parent = nullptr);
    ~LanguageModel() override;

    QString language() const;

    // Switches to "en" or "de" immediately and returns true; refuses anything else.
    Q_INVOKABLE bool setLanguage(const QString &language);

  signals:
    void languageChanged();

  private:
    QString language_;
    std::unique_ptr<QTranslator> translator_;
};

} // namespace subathon::desktop
