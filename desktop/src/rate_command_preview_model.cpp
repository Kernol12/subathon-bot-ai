// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rate_command_preview_model.hpp"

namespace subathon::desktop {

RateCommandPreviewModel::RateCommandPreviewModel(RateCommandSource &source, QObject *parent)
    : QObject(parent), source_(source) {}

void RateCommandPreviewModel::showPreview(const RateCommandRequest &request) {
    shown_ = ShownPreview{request, source_.preview(request)};
    result_.reset();
    emit changed();
}

std::optional<RateCommandPreview> RateCommandPreviewModel::preview() const {
    if (!shown_)
        return std::nullopt;
    return shown_->reply;
}

void RateCommandPreviewModel::requestSave() {
    if (!shown_)
        return;
    result_ = source_.save(shown_->request);
    emit changed();
}

std::optional<RateSaveResult> RateCommandPreviewModel::result() const { return result_; }

} // namespace subathon::desktop
