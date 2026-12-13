// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rule_command_preview_model.hpp"

namespace subathon::desktop {

RuleCommandPreviewModel::RuleCommandPreviewModel(RuleCommandSource &, QObject *parent)
    : QObject(parent) {}

void RuleCommandPreviewModel::showPreview(const RuleSaveRequest &) {}

std::optional<RuleEditPreview> RuleCommandPreviewModel::preview() const { return std::nullopt; }

void RuleCommandPreviewModel::requestSave() {}

std::optional<RuleSaveResult> RuleCommandPreviewModel::result() const { return std::nullopt; }

} // namespace subathon::desktop
