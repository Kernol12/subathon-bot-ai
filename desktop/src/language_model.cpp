// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/language_model.hpp"

namespace subathon::desktop {

// Tests-stage stubs (DESKTOP-001A): no language selected and no translator installed.
LanguageModel::LanguageModel(const QString &, std::optional<QString>, QObject *parent)
    : QObject(parent) {}
LanguageModel::~LanguageModel() = default;

QString LanguageModel::language() const { return {}; }
bool LanguageModel::setLanguage(const QString &) { return false; }

} // namespace subathon::desktop
