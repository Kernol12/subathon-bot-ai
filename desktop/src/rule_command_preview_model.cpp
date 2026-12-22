// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/rule_command_preview_model.hpp"

namespace subathon::desktop {

RuleCommandPreviewModel::RuleCommandPreviewModel(RuleCommandSource &source, QObject *parent)
    : QObject(parent), source_(source) {}

void RuleCommandPreviewModel::showPreview(const RuleSaveRequest &request) {
    shown_ = ShownPreview{request, source_.preview(request)};
    result_.reset();
    emit changed();
}

std::optional<RuleEditPreview> RuleCommandPreviewModel::preview() const {
    if (!shown_)
        return std::nullopt;
    return shown_->reply;
}

void RuleCommandPreviewModel::requestSave() {
    if (!shown_)
        return;
    result_ = source_.save(shown_->request);
    emit changed();
}

std::optional<RuleSaveResult> RuleCommandPreviewModel::result() const { return result_; }

} // namespace subathon::desktop
