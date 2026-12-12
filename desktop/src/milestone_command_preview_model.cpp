// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/milestone_command_preview_model.hpp"

#include <utility>

namespace subathon::desktop {

MilestoneCommandPreviewModel::MilestoneCommandPreviewModel(MilestoneCommandSource &source,
                                                           QObject *parent)
    : QObject(parent), source_(source) {}

void MilestoneCommandPreviewModel::showPreview(const MilestoneCommandRequest &request) {
    ShownPreview next{request, source_.preview(request)};
    shown_ = std::move(next);
    result_.reset();
    emit changed();
}

std::optional<MilestoneCommandPreview> MilestoneCommandPreviewModel::preview() const {
    if (!shown_)
        return std::nullopt;
    return shown_->reply;
}

void MilestoneCommandPreviewModel::requestResult() {
    if (!shown_)
        return;
    result_ = source_.result(shown_->request);
    emit changed();
}

std::optional<MilestoneCommandResult> MilestoneCommandPreviewModel::result() const {
    return result_;
}

} // namespace subathon::desktop
