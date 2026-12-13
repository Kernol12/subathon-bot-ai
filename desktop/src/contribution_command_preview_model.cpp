// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/contribution_command_preview_model.hpp"

#include <utility>

namespace subathon::desktop {

ContributionCommandPreviewModel::ContributionCommandPreviewModel(ContributionCommandSource &source,
                                                                 QObject *parent)
    : QObject(parent), source_(source) {}

// Publish the request and its reply together before notifying observers.
void ContributionCommandPreviewModel::showPreview(const ContributionCommandRequest &request) {
    ShownPreview next{request, source_.preview(request)};
    shown_ = std::move(next);
    result_.reset();
    emit changed();
}

std::optional<ContributionPreview> ContributionCommandPreviewModel::preview() const {
    if (!shown_)
        return std::nullopt;
    return shown_->reply;
}

// Keep the result, including any conflict preview, alongside the shown preview.
void ContributionCommandPreviewModel::requestResult() {
    if (!shown_)
        return;
    result_ = source_.result(shown_->request);
    emit changed();
}

std::optional<ContributionCommandResult> ContributionCommandPreviewModel::result() const {
    return result_;
}

} // namespace subathon::desktop
