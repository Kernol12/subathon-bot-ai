// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-018 (#1297) tests-stage stub: both producers are intentionally unimplemented, so
// every row of the session-018 suite fails on this marker until the implementation lands.
#include <subathon/server/timer_command_authority.hpp>

#include <stdexcept>

namespace subathon::server {

std::variant<AdmittedTimerStart, TimerStartRefusal> admit_timer_start(const SqliteWorkSession &,
                                                                      const TimerStartCommand &,
                                                                      TimerCommandPorts &,
                                                                      const TimerCommandLimits &) {
    throw std::logic_error("SESSION-018 admit_timer_start is intentionally unimplemented");
}

core::RecoveryKeyedReviewAccess
establish_keyed_review_authority(const SqliteWorkSession &, const KeyedReviewAuthorityRequest &,
                                 TimerCommandPorts &, const TimerCommandLimits &) {
    throw std::logic_error(
        "SESSION-018 establish_keyed_review_authority is intentionally unimplemented");
}

} // namespace subathon::server
