// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/timer_command_preview_model.hpp"

namespace subathon::desktop {

TimerCommandPreviewModel::TimerCommandPreviewModel(TimerCommandSource &, QObject *parent)
    : QObject(parent) {}

void TimerCommandPreviewModel::showPreview(const TimerCommandRequest &) {}

std::optional<TimerCommandPreview> TimerCommandPreviewModel::preview() const {
    return std::nullopt;
}

void TimerCommandPreviewModel::requestResult() {}

std::optional<TimerCommandResult> TimerCommandPreviewModel::result() const { return std::nullopt; }

} // namespace subathon::desktop
