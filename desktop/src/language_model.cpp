// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/language_model.hpp"

#include "preferences.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QTranslator>

#include <utility>

namespace subathon::desktop {
namespace {

bool isSupported(const QString &language) { return language == u"en" || language == u"de"; }

QString initialLanguage(const QString &detectedLocale, const std::optional<QString> &saved) {
    if (saved && isSupported(*saved))
        return *saved;
    return QLocale(detectedLocale).language() == QLocale::German ? QStringLiteral("de")
                                                                 : QStringLiteral("en");
}

// Only these two spellings count. QLocale itself would make something of every text.
std::optional<QLocale> savedFormat(const QString &name) {
    if (name == u"en_US" || name == u"de_DE")
        return QLocale(name);
    return std::nullopt;
}

} // namespace

LanguageModel::LanguageModel(const QString &detectedLocale, std::optional<QString> savedLanguage,
                             QObject *parent)
    : QObject(parent) {
    setLanguage(initialLanguage(detectedLocale, savedLanguage));
}

std::unique_ptr<LanguageModel> LanguageModel::fromPreferences(const QString &detectedLocale,
                                                              const QString &path) {
    auto model = std::make_unique<LanguageModel>(detectedLocale,
                                                 readPreference(path, QStringLiteral("language")));
    model->formatLocale_ = savedFormat(readPreference(path, QStringLiteral("formatLocale")));
    model->preferences_ = path; // only now, so that starting saves nothing
    return model;
}

LanguageModel::~LanguageModel() {
    if (translator_)
        QCoreApplication::removeTranslator(translator_.get());
}

QString LanguageModel::language() const { return language_; }

// The catalogs are compiled from localization/generated/qt/*.ts at build time and embedded
// under :/i18n by the desktop CMake target.
bool LanguageModel::setLanguage(const QString &language) {
    if (!isSupported(language))
        return false;
    // A failed save leaves the choice active for this session.
    const bool failed = QDir::isAbsolutePath(preferences_) &&
                        !savePreference(preferences_, QStringLiteral("language"), language);
    if (std::exchange(saveFailed_, failed) != failed)
        emit saveFailedChanged();
    if (language == language_)
        return true;
    auto translator = std::make_unique<QTranslator>();
    if (!translator->load(QStringLiteral(":/i18n/messages_%1.qm").arg(language)))
        qWarning("LanguageModel: catalog for %s is missing", qPrintable(language));
    if (translator_)
        QCoreApplication::removeTranslator(translator_.get());
    translator_ = std::move(translator);
    QCoreApplication::installTranslator(translator_.get());
    language_ = language;
    emit languageChanged();
    emit displayChanged();
    return true;
}

void LanguageModel::setFormatChoice(const QString &name) {
    const auto format = savedFormat(name);
    if (!format && !name.isEmpty())
        return;
    const bool failed = QDir::isAbsolutePath(preferences_) &&
                        !savePreference(preferences_, QStringLiteral("formatLocale"), name);
    if (std::exchange(formatFailed_, failed) != failed)
        emit saveFailedChanged();
    if (std::exchange(formatLocale_, format) == format)
        return;
    emit formatChanged();
    emit displayChanged();
}

} // namespace subathon::desktop
