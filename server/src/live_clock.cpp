// SPDX-License-Identifier: GPL-3.0-or-later
// #1328 STORAGE-003b live clock runtime: the contract is live_clock.hpp and rows RT1-RT20 of
// tests/qt/storage_836/EXAMPLES.md. Tests stage: stubs that compile and do nothing useful.
#include "live_clock.hpp"

#include <QTimer>

namespace subathon::server::detail {

struct LiveClock::State {};

QtLiveScheduler::QtLiveScheduler() = default;
QtLiveScheduler::~QtLiveScheduler() = default;
void QtLiveScheduler::arm(std::int64_t, std::function<void()>) {}
void QtLiveScheduler::cancel() {}

LiveClock::LiveClock(SqliteWriter &, LiveClockPorts) : state_(std::make_shared<State>()) {}
LiveClock::~LiveClock() = default;
void LiveClock::enter() {}
std::variant<LiveStartObservation, LiveUnavailable> LiveClock::issue_start() {
    return LiveUnavailable::stopped;
}
void LiveClock::started() {}
std::variant<LiveCut, LiveUnavailable> LiveClock::project(const ApplicationStateSnapshot &) {
    return LiveUnavailable::stopped;
}
void LiveClock::set_manual_pause(bool, LiveClockStore::Done done) { done(LiveOutcome{}); }
std::optional<LiveUnavailable> LiveClock::unavailable() const { return std::nullopt; }

LiveRuleCreditClock::LiveRuleCreditClock(LiveClock &clock) : clock_(clock) {}
std::optional<RuleCreditCut> LiveRuleCreditClock::advance(const SqliteWorkSession &,
                                                          const ApplicationStateSnapshot &) {
    return std::nullopt;
}

} // namespace subathon::server::detail
