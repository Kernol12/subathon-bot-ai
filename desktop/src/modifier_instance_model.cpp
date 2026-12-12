// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/modifier_instance_model.hpp"

namespace subathon::desktop {

ModifierInstanceModel::ModifierInstanceModel(QObject *parent) : QObject(parent) {}

void ModifierInstanceModel::acceptSnapshot(const ModifierSnapshot &sample) {
    if (view_ == sample)
        return;
    view_ = sample;
    emit changed();
}

std::optional<ModifierSnapshot> ModifierInstanceModel::view() const { return view_; }

ModifierCommandPreviewModel::ModifierCommandPreviewModel(ModifierCommandSource &source,
                                                         QObject *parent)
    : QObject(parent), source_(source) {}

void ModifierCommandPreviewModel::showPreview(const ModifierCommandRequest &request) {
    shown_ = ShownPreview{request, source_.preview(request)};
    result_.reset();
    emit changed();
}

std::optional<ModifierPreview> ModifierCommandPreviewModel::preview() const {
    if (!shown_)
        return std::nullopt;
    return shown_->reply;
}

void ModifierCommandPreviewModel::requestResult() {
    if (!shown_)
        return;
    // A stale result carries its own current preview alongside the one the user submitted.
    result_ = source_.result(shown_->request);
    emit changed();
}

std::optional<ModifierCommandResult> ModifierCommandPreviewModel::result() const { return result_; }

} // namespace subathon::desktop
