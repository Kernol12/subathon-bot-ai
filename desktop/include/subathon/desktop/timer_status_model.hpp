// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QTime>

#include <chrono>
#include <functional>
#include <optional>
#include <set>
#include <variant>

namespace subathon::desktop {

using TimerDuration = std::chrono::milliseconds;

enum class TimerLifecycle { Ready, Active, Finished };
enum class TimerPhase { Main, Grace };
enum class TimerHold { Manual, Scheduled, Offline, ClientDisconnect, Recovery, Other };
enum class TimerStatus { Ready, Running, Paused, Grace, AwaitingConfirmation, Finished };
enum class TimerEndMode { Immediate, Grace, Confirm };
enum class TimerGraceBudget { Fresh, Shared };
enum class TimerDowntime { CountElapsed, Freeze, Review };
enum class TimerSignalState { Available, Unavailable, Unknown };
enum class TimerGapPolicy { Shift, Skip };
enum class TimerRepeatPolicy { Once, Twice };

struct DisabledTimerLimit {
    bool operator==(const DisabledTimerLimit &) const = default;
};

// An unavailable sample field is distinct from an explicitly disabled limit.
template <typename Value> using TimerLimit = std::optional<std::variant<DisabledTimerLimit, Value>>;

struct TimerDisconnectStatus {
    std::optional<TimerSignalState> signal;
    std::optional<TimerDuration> configuredDelay;
    std::optional<TimerDuration> pendingDelay;
    std::optional<bool> established;
    bool operator==(const TimerDisconnectStatus &) const = default;
};

struct TimerSchedule {
    std::optional<QTime> localTime;
    std::optional<QString> timeZone;
    std::optional<TimerGapPolicy> gapPolicy;
    std::optional<TimerRepeatPolicy> repeatPolicy;
    std::optional<QList<QDateTime>> upcomingUtc;
    bool operator==(const TimerSchedule &) const = default;
};

struct TimerSnapshot {
    std::optional<QDateTime> observationUtc;
    std::optional<TimerDuration> clockReference;
    std::optional<TimerLifecycle> lifecycle;
    std::optional<TimerPhase> phase;
    std::optional<bool> waitingForFinishConfirmation;
    std::optional<TimerDuration> remainingMain;
    std::optional<TimerDuration> remainingGrace;
    std::optional<std::set<TimerHold>> holds;
    TimerLimit<TimerDuration> cap;
    TimerLimit<QDateTime> hardEndUtc;
    std::optional<TimerEndMode> endMode;
    std::optional<TimerDuration> graceDuration;
    std::optional<TimerGraceBudget> graceBudget;
    std::optional<TimerDuration> unusedSharedGrace;
    TimerDisconnectStatus offline;
    TimerDisconnectStatus clientDisconnect;
    std::optional<TimerDuration> unknownTimeout;
    std::optional<TimerSchedule> schedule;
    std::optional<TimerDowntime> downtime;
    std::optional<TimerDuration> checkpointInterval;
    std::optional<TimerDuration> recoveryGap;
    bool operator==(const TimerSnapshot &) const = default;
};

struct TimerStatusView {
    std::optional<TimerSnapshot> sample;
    std::optional<TimerStatus> status;
    std::optional<TimerDuration> displayedMain;
    std::optional<TimerDuration> displayedGrace;
    bool operator==(const TimerStatusView &) const = default;
};

class TimerStatusModel : public QObject {
    Q_OBJECT

  public:
    // The clock is local and monotonic. The server clock reference remains part of the sample.
    using Clock = std::function<TimerDuration()>;
    explicit TimerStatusModel(Clock clock, QObject *parent = nullptr);

    // Anchor this sample at the current local reading. Only snapshots change sampled state.
    void acceptSnapshot(const TimerSnapshot &sample);
    // Reproject the advancing countdown at the current local reading, stopping display at zero.
    // Active without a known phase, hold set or wait flag cannot assume an advancing countdown.
    void refresh();
    TimerStatusView view() const;

  signals:
    void changed();

  private:
    Clock clock_;
    TimerDuration sampledAt_{0};
    TimerStatusView view_;
};

} // namespace subathon::desktop
