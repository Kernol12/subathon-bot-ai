// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/modifier_definition_model.hpp"

namespace subathon::desktop {

ModifierDefinitionModel::ModifierDefinitionModel(QObject *parent) : QObject(parent) {}

void ModifierDefinitionModel::acceptSnapshot(const QList<ModifierDefinition> &sample) {
    if (view_ == sample)
        return;
    view_ = sample;
    emit changed();
}

QList<ModifierDefinition> ModifierDefinitionModel::view() const { return view_; }

} // namespace subathon::desktop
