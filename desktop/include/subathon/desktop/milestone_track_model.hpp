// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_action_queue_model.hpp"

namespace subathon::desktop {

struct MilestoneTarget {
    QString milestone;
    QString threshold;
    QString text;
    QList<MilestoneActionDefinition> actions;
    bool operator==(const MilestoneTarget &) const = default;
};

struct MilestoneProgress {
    QString actualScore;
    QStringList completed;
    std::optional<QString> next;
    QString deficit;
    QString displayPercent;
    bool operator==(const MilestoneProgress &) const = default;
};

struct MilestoneTargetChange {
    QString milestone;
    QString original;
    QString revised;
    bool operator==(const MilestoneTargetChange &) const = default;
};

struct MilestoneTrackSnapshot {
    QList<MilestoneTarget> targets;
    MilestoneProgress progress;
    QList<MilestoneTargetChange> targetHistory;
    bool operator==(const MilestoneTrackSnapshot &) const = default;
};

class MilestoneTrackModel : public QObject {
    Q_OBJECT

  public:
    explicit MilestoneTrackModel(QObject *parent = nullptr);

    // Targets, score, deficit and progress are supplied together by the snapshot producer.
    void acceptSnapshot(const MilestoneTrackSnapshot &sample);
    std::optional<MilestoneTrackSnapshot> view() const;

  signals:
    void changed();

  private:
    std::optional<MilestoneTrackSnapshot> view_;
};

} // namespace subathon::desktop
