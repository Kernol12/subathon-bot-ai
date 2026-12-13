// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rule_editor_model.hpp"

namespace subathon::desktop {

RuleEditorModel::RuleEditorModel(QObject *parent) : QObject(parent) {}

void RuleEditorModel::acceptSnapshot(const RuleEditorSnapshot &) {}

std::optional<RuleEditorSnapshot> RuleEditorModel::view() const { return std::nullopt; }

} // namespace subathon::desktop
