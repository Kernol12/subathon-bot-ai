// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/modifier_instance_model.hpp"

namespace subathon::desktop {

ModifierInstanceModel::ModifierInstanceModel(QObject *parent) : QObject(parent) {}

void ModifierInstanceModel::acceptSnapshot(const ModifierSnapshot &) {}

std::optional<ModifierSnapshot> ModifierInstanceModel::view() const { return {}; }

ModifierCommandPreviewModel::ModifierCommandPreviewModel(ModifierCommandSource &, QObject *parent)
    : QObject(parent) {}

void ModifierCommandPreviewModel::showPreview(const ModifierCommandRequest &) {}

std::optional<ModifierPreview> ModifierCommandPreviewModel::preview() const { return {}; }

void ModifierCommandPreviewModel::requestResult() {}

std::optional<ModifierCommandResult> ModifierCommandPreviewModel::result() const { return {}; }

} // namespace subathon::desktop
