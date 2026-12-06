// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/timer_status_model.hpp"

namespace subathon::desktop {

TimerStatusModel::TimerStatusModel(Clock, QObject *parent) : QObject(parent) {}

void TimerStatusModel::acceptSnapshot(const TimerSnapshot &) {}

void TimerStatusModel::refresh() {}

TimerStatusView TimerStatusModel::view() const { return {}; }

} // namespace subathon::desktop
