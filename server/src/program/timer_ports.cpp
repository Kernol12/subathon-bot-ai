// SPDX-License-Identifier: GPL-3.0-or-later
// #1468: the program's first Start, timer ports and provider gate (timer_ports.hpp).
// STUBS (phase T): compile-only; every port answers unavailable and the gate never opens.
#include "timer_ports.hpp"

#include <utility>

namespace subathon::server::program {

MemoryStartSource::MemoryStartSource(const ServerFileConfiguration &file,
                                     const detail::LiveStartObservation &observation)
    : file_(file), observation_(observation) {}
std::optional<TimerStartFacts> MemoryStartSource::facts(const ApplicationReferenceReadView &) {
    return std::nullopt; // stub
}
std::optional<std::string> MemoryStartSource::issue_lineage() { return std::nullopt; } // stub

ProgramTimerPermission::ProgramTimerPermission(const SqliteWorkSession &session,
                                               SessionLookupRequest request,
                                               CurrentSessionClock &clock)
    : session_(session), request_(std::move(request)), clock_(clock) {}
AccessDecision ProgramTimerPermission::check(const ApplicationReferenceReadView &,
                                             const ResolvedAccountSession &, TimerCommandOperation,
                                             std::string_view) {
    return ApplicationAccessUnknown{}; // stub
}

void ProviderGate::enroll(Connect connect) { waiting_.push_back(std::move(connect)); } // stub
bool ProviderGate::is_open() const { return open_; }
void ProviderGate::open() {} // stub

TimerPorts::TimerPorts(Program &program, SessionLookupRequest session,
                       CurrentSessionClock &session_clock)
    : program_(program), session_(std::move(session)), session_clock_(session_clock) {}
void TimerPorts::read_state(std::function<void(timer_lifecycle::StateRead)> done) {
    done(timer_lifecycle::StateUnavailable{}); // stub
}
void TimerPorts::start(ApplicationOperationKey,
                       std::function<void(timer_lifecycle::StartResult)> done) {
    done(detail::LiveUnavailable::stopped); // stub
}
std::optional<detail::LiveUnavailable> TimerPorts::clock_unavailable() const {
    return detail::LiveUnavailable::stopped; // stub
}
void TimerPorts::set_manual_pause(bool, detail::LiveClockStore::Done done) {
    done(detail::LiveOutcome{}); // stub
}

} // namespace subathon::server::program
