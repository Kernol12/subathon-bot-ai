// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/timer_view_model.hpp"

namespace subathon::desktop {

TimerViewModel::TimerViewModel(ConnectionModel &, LoginModel &, TimerTransport &, Clock &,
                               TimerStatusModel::Clock, QObject *parent)
    : QObject(parent) {}

TimerStatusView TimerViewModel::view() const { return {}; }
bool TimerViewModel::visible() const { return false; }
QString TimerViewModel::statusId() const { return {}; }
QString TimerViewModel::phaseId() const { return {}; }
QStringList TimerViewModel::reasonIds() const { return {}; }
QString TimerViewModel::countdownText() const { return {}; }
QString TimerViewModel::readErrorId() const { return {}; }
QString TimerViewModel::commandMessageId() const { return {}; }
bool TimerViewModel::busy() const { return false; }
bool TimerViewModel::canStart() const { return false; }
bool TimerViewModel::canPause() const { return false; }
bool TimerViewModel::canResume() const { return false; }
bool TimerViewModel::canRetry() const { return false; }
void TimerViewModel::start() {}
void TimerViewModel::pause() {}
void TimerViewModel::resume() {}
void TimerViewModel::retry() {}

} // namespace subathon::desktop
