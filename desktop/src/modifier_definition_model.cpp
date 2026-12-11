// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/modifier_definition_model.hpp"

namespace subathon::desktop {

ModifierDefinitionModel::ModifierDefinitionModel(QObject *parent) : QObject(parent) {}

void ModifierDefinitionModel::acceptSnapshot(const QList<ModifierDefinition> &) {}

QList<ModifierDefinition> ModifierDefinitionModel::view() const { return {}; }

} // namespace subathon::desktop
