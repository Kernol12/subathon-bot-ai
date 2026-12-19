// SPDX-License-Identifier: GPL-3.0-or-later
// API-002 (#280): the timer lifecycle routes. Tests stage: fail-closed stubs. Every route answers
// a fixed wrong reply and no port is called; the admission reads nothing and refuses.
#include "timer_lifecycle_routes.hpp"

namespace subathon::server::timer_lifecycle {

Dispatcher::Dispatcher(bool enabled, Ports &ports) : enabled_(enabled), ports_(ports) {}

void Dispatcher::execute(std::uint32_t, std::span<const std::byte>,
                         std::function<void(std::optional<api_negotiation::Reply>)> done) {
    (void)enabled_;
    (void)ports_;
    done(api_negotiation::Reply{500, {}, "{}"}); // stub: a fixed wrong reply
}

StartObservationClock::StartObservationClock(const detail::LiveStartObservation &observation)
    : utc_ms_(observation.utc_ms) {}

SessionClockResolution StartObservationClock::sample_current() {
    (void)utc_ms_;
    return SessionSourceUnavailable{}; // stub
}

std::variant<AdmittedTimerStart, TimerStartRefusal>
admit_observed_start(const SqliteWorkSession &, const TimerStartCommand &,
                     const detail::LiveStartObservation &, const ServerFileResolution &,
                     CurrentSessionClock &, TimerCommandPermission &, const TimerCommandLimits &) {
    return TimerStartRefusal::configuration_unavailable; // stub
}

} // namespace subathon::server::timer_lifecycle
