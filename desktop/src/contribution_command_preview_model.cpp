// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/contribution_command_preview_model.hpp"

namespace subathon::desktop {

ContributionCommandPreviewModel::ContributionCommandPreviewModel(ContributionCommandSource &source,
                                                                 QObject *parent)
    : QObject(parent), source_(source) {}

void ContributionCommandPreviewModel::showPreview(const ContributionCommandRequest &) {}

std::optional<ContributionPreview> ContributionCommandPreviewModel::preview() const {
    return std::nullopt;
}

void ContributionCommandPreviewModel::requestResult() {}

std::optional<ContributionCommandResult> ContributionCommandPreviewModel::result() const {
    return std::nullopt;
}

} // namespace subathon::desktop
