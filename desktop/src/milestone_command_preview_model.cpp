// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_command_preview_model.hpp"

namespace subathon::desktop {

MilestoneCommandPreviewModel::MilestoneCommandPreviewModel(MilestoneCommandSource &,
                                                           QObject *parent)
    : QObject(parent) {}

void MilestoneCommandPreviewModel::showPreview(const MilestoneCommandRequest &) {}

std::optional<MilestoneCommandPreview> MilestoneCommandPreviewModel::preview() const {
    return std::nullopt;
}

void MilestoneCommandPreviewModel::requestResult() {}

std::optional<MilestoneCommandResult> MilestoneCommandPreviewModel::result() const {
    return std::nullopt;
}

} // namespace subathon::desktop
