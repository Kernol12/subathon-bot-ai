// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/timer_command_preview_model.hpp"

#include <utility>

namespace subathon::desktop {

TimerCommandPreviewModel::TimerCommandPreviewModel(TimerCommandSource &source, QObject *parent)
    : QObject(parent), source_(source) {}

// The request and scripted reply replace the previous preview as one pair.
void TimerCommandPreviewModel::showPreview(const TimerCommandRequest &request) {
    ShownPreview next{request, source_.preview(request)};
    shown_ = std::move(next);
    result_.reset();
    emit changed();
}

// Return the source's reply in full for display.
std::optional<TimerCommandPreview> TimerCommandPreviewModel::preview() const {
    if (!shown_)
        return std::nullopt;
    return shown_->reply;
}

// Submit the shown request unchanged and retain the source's feedback for display.
void TimerCommandPreviewModel::requestResult() {
    if (!shown_)
        return;
    result_ = source_.result(shown_->request);
    emit changed();
}

// Read the last feedback associated with the preview currently shown.
std::optional<TimerCommandResult> TimerCommandPreviewModel::result() const { return result_; }

} // namespace subathon::desktop
