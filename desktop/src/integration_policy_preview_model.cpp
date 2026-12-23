// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/integration_policy_preview_model.hpp"

namespace subathon::desktop {

IntegrationPolicyPreviewModel::IntegrationPolicyPreviewModel(IntegrationPolicySource &source,
                                                             QObject *parent)
    : QObject(parent), source_(source) {}

void IntegrationPolicyPreviewModel::showPreview(const IntegrationPolicyRequest &request) {
    shown_ = ShownPreview{request, source_.preview(request)};
    result_.reset();
    emit changed();
}

std::optional<IntegrationPolicyPreview> IntegrationPolicyPreviewModel::preview() const {
    if (!shown_)
        return std::nullopt;
    return shown_->reply;
}

void IntegrationPolicyPreviewModel::requestSave() {
    if (!shown_)
        return;
    result_ = source_.save(shown_->request);
    emit changed();
}

std::optional<IntegrationSaveResult> IntegrationPolicyPreviewModel::result() const {
    return result_;
}

} // namespace subathon::desktop
