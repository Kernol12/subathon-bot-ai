// SPDX-License-Identifier: GPL-3.0-or-later
#include "subathon/desktop/timer_status_model.hpp"

#include <type_traits>
#include <utility>

namespace subathon::desktop {
namespace {

// Derive the display label from the sample. A known hold freezes either phase.
std::optional<TimerStatus> displayStatus(const TimerSnapshot &sample) {
    if (!sample.lifecycle)
        return std::nullopt;
    if (*sample.lifecycle == TimerLifecycle::Ready)
        return TimerStatus::Ready;
    if (*sample.lifecycle == TimerLifecycle::Finished)
        return TimerStatus::Finished;

    if (!sample.holds)
        return std::nullopt;
    if (!sample.holds->empty())
        return TimerStatus::Paused;
    if (!sample.waitingForFinishConfirmation)
        return std::nullopt;
    if (*sample.waitingForFinishConfirmation)
        return TimerStatus::AwaitingConfirmation;
    if (!sample.phase)
        return std::nullopt;
    return *sample.phase == TimerPhase::Main ? TimerStatus::Running : TimerStatus::Grace;
}

// Project one display value from its original sample and clamp it at zero.
TimerDuration countdown(TimerDuration remaining, TimerDuration sampledAt, TimerDuration now) {
    if (remaining <= TimerDuration::zero())
        return TimerDuration::zero();
    if (now <= sampledAt)
        return remaining;

    // The distance between two clock readings can exceed the signed duration range.
    using UnsignedTicks = std::make_unsigned_t<TimerDuration::rep>;
    const auto elapsed =
        static_cast<UnsignedTicks>(now.count()) - static_cast<UnsignedTicks>(sampledAt.count());
    if (elapsed >= static_cast<UnsignedTicks>(remaining.count()))
        return TimerDuration::zero();
    return remaining - TimerDuration(static_cast<TimerDuration::rep>(elapsed));
}

} // namespace

TimerStatusModel::TimerStatusModel(Clock clock, QObject *parent)
    : QObject(parent), clock_(std::move(clock)) {}

// A new sample replaces the whole view and reanchors the local display clock.
void TimerStatusModel::acceptSnapshot(const TimerSnapshot &sample) {
    TimerStatusView next{sample, displayStatus(sample), sample.remainingMain,
                         sample.remainingGrace};
    sampledAt_ = clock_();
    if (next == view_)
        return;
    view_ = std::move(next);
    emit changed();
}

// Refresh only the displayed duration of the phase that the server sampled as advancing.
void TimerStatusModel::refresh() {
    if (view_.status != TimerStatus::Running && view_.status != TimerStatus::Grace)
        return;

    const bool main = view_.status == TimerStatus::Running;
    const auto &sampled = main ? view_.sample->remainingMain : view_.sample->remainingGrace;
    auto &displayed = main ? view_.displayedMain : view_.displayedGrace;
    if (!sampled)
        return;

    const auto next = countdown(*sampled, sampledAt_, clock_());
    if (displayed == next)
        return;
    displayed = next;
    emit changed();
}

// Read the original sample and the display values together.
TimerStatusView TimerStatusModel::view() const { return view_; }

} // namespace subathon::desktop
