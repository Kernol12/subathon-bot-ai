// SPDX-License-Identifier: GPL-3.0-or-later
#include "clock_start_checkpoint.hpp"

namespace subathon::server {

// Intended-red stub of the tests commit: refuses every stage and writes nothing.
std::variant<detail::TimerStartStageResult, WorkError>
detail::stage_timer_start(const SqliteWorkSession &, const TimerStartStage &) {
    return TimerStartStageResult::store_refused;
}

} // namespace subathon::server
