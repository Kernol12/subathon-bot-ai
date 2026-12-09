// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <chrono>
#include <optional>

namespace subathon::desktop {

using MilestoneDuration = std::chrono::milliseconds;

enum class MilestoneSender { Default, Bot, Broadcaster };
enum class MilestoneActionKind { Time, Animation, Audio, Chat, Modifier };
enum class MilestoneActionState { Unstarted, Started, Completed, Cancelled, Interrupted };
enum class MilestoneGroupState { Queued, Deferred, Skipped, Performed, Held, Interrupted };

struct MilestoneActionDefinition {
    QString action;
    MilestoneActionKind kind;
    QString value;
    std::optional<MilestoneSender> sender;
    bool operator==(const MilestoneActionDefinition &) const = default;
};

struct MilestoneQueuedAction {
    MilestoneActionDefinition captured;
    MilestoneActionState state;
    bool operator==(const MilestoneQueuedAction &) const = default;
};

struct MilestonePerformedEffect {
    QString action;
    MilestoneActionKind kind;
    QString actual;
    bool operator==(const MilestonePerformedEffect &) const = default;
};

struct MilestoneActionGroup {
    QString group;
    QString milestone;
    MilestoneGroupState state;
    QList<MilestoneQueuedAction> actions;
    QList<MilestonePerformedEffect> performedEffects;
    bool operator==(const MilestoneActionGroup &) const = default;
};

struct MilestoneTiming {
    MilestoneDuration duration;
    MilestoneDuration gap;
    bool operator==(const MilestoneTiming &) const = default;
};

struct MilestoneTimingOverride {
    QString milestone;
    MilestoneTiming timing;
    bool operator==(const MilestoneTimingOverride &) const = default;
};

struct MilestoneTimingSettings {
    MilestoneTiming global;
    QList<MilestoneTimingOverride> overrides;
    bool operator==(const MilestoneTimingSettings &) const = default;
};

struct MilestoneReviewHold {
    QString hold;
    QString group;
    bool operator==(const MilestoneReviewHold &) const = default;
};

struct MilestoneQueueControls {
    bool manuallyPaused;
    bool followsCountdown;
    bool countdownPaused;
    std::optional<QString> interruptionHold;
    QList<MilestoneReviewHold> reviewHolds;
    QStringList waitingGroups;
    bool operator==(const MilestoneQueueControls &) const = default;
};

struct MilestoneTimelineSnapshot {
    MilestoneDuration observedAt;
    std::optional<QString> presentedMilestone;
    MilestoneTimingSettings timing;
    MilestoneQueueControls controls;
    QList<MilestoneActionGroup> groups;
    bool operator==(const MilestoneTimelineSnapshot &) const = default;
};

class MilestoneActionQueueModel : public QObject {
    Q_OBJECT

  public:
    explicit MilestoneActionQueueModel(QObject *parent = nullptr);

    // Install an injected observation in full. Presentation advances only with a new sample.
    void acceptSnapshot(const MilestoneTimelineSnapshot &sample);
    std::optional<MilestoneTimelineSnapshot> view() const;

  signals:
    void changed();

  private:
    std::optional<MilestoneTimelineSnapshot> view_;
};

} // namespace subathon::desktop
