// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/milestone_track_model.hpp"

#include <QtTypes>

#include <variant>

namespace subathon::desktop {

enum class MilestoneRelease { Run, Defer, Skip };
enum class MilestoneReplay { KeepPerformed, ReplayWhenEarned };
enum class MilestoneStop { Continue, Hold };
enum class MilestoneRefund { Continue, Review, Skip };
enum class MilestoneQueueAction { Pause, Resume };
enum class MilestonePlaybackStop { Requested, Unsupported };

struct EditMilestoneTarget {
    QString milestone;
    QString threshold;
    std::optional<MilestoneRelease> release;
    bool operator==(const EditMilestoneTarget &) const = default;
};

struct CompleteMilestones {
    QStringList milestones;
    QString actor;
    QString reason;
    std::optional<MilestoneRelease> release;
    bool operator==(const CompleteMilestones &) const = default;
};

struct ResetMilestones {
    QString first;
    std::optional<MilestoneReplay> replay;
    bool operator==(const ResetMilestones &) const = default;
};

struct SetMilestoneTiming {
    std::optional<QString> milestone; // Absent for the global setting.
    MilestoneTiming timing;
    bool operator==(const SetMilestoneTiming &) const = default;
};

struct SetMilestoneCountdownFollow {
    bool followsCountdown;
    bool operator==(const SetMilestoneCountdownFollow &) const = default;
};

struct ReplaceMilestoneActions {
    QString group;
    QList<MilestoneActionDefinition> replacements;
    bool operator==(const ReplaceMilestoneActions &) const = default;
};

struct StopMilestoneGroup {
    QString group;
    std::optional<MilestoneStop> next;
    bool operator==(const StopMilestoneGroup &) const = default;
};

struct ReviewMilestoneRefund {
    QString group;
    MilestoneRefund policy;
    bool operator==(const ReviewMilestoneRefund &) const = default;
};

using MilestoneCommand =
    std::variant<EditMilestoneTarget, CompleteMilestones, ResetMilestones, SetMilestoneTiming,
                 MilestoneQueueAction, SetMilestoneCountdownFollow, ReplaceMilestoneActions,
                 StopMilestoneGroup, ReviewMilestoneRefund>;

struct MilestoneCommandRequest {
    QString operationId;
    quint64 expectedRevision;
    MilestoneCommand command;
    bool operator==(const MilestoneCommandRequest &) const = default;
};

struct MilestoneProgressChange {
    MilestoneProgress current;
    MilestoneProgress proposed;
    bool operator==(const MilestoneProgressChange &) const = default;
};

struct MilestoneGroupDisposition {
    QString milestone;
    MilestoneGroupState state;
    bool operator==(const MilestoneGroupDisposition &) const = default;
};

struct MilestoneReleasePreview {
    QStringList newlyAchieved;
    QList<MilestoneRelease> choices;
    std::optional<MilestoneRelease> selected;
    QList<MilestoneGroupDisposition> groups;
    bool operator==(const MilestoneReleasePreview &) const = default;
};

struct MilestoneTargetEditPreview {
    MilestoneTargetChange target;
    MilestoneProgressChange progress;
    MilestoneReleasePreview release;
    bool operator==(const MilestoneTargetEditPreview &) const = default;
};

struct MilestoneManualPreview {
    MilestoneProgressChange progress;
    QString actor;
    QString reason;
    MilestoneReleasePreview release;
    bool operator==(const MilestoneManualPreview &) const = default;
};

struct MilestoneResetPreview {
    MilestoneProgressChange progress;
    QString first;
    QString firstTarget;
    QStringList affectedCompletions;
    bool scoreBelowFirstTarget;
    std::optional<QString> suggestedCorrectedScore;
    QStringList unstartedGroupsToCancel;
    QList<MilestoneActionGroup> historyToRetain;
    QList<MilestoneReplay> replayChoices;
    std::optional<MilestoneReplay> replay;
    bool operator==(const MilestoneResetPreview &) const = default;
};

struct MilestoneTimingPreview {
    MilestoneTimingSettings current;
    MilestoneTimingSettings proposed;
    bool operator==(const MilestoneTimingPreview &) const = default;
};

struct MilestoneQueueControlsPreview {
    MilestoneQueueControls current;
    MilestoneQueueControls proposed;
    bool operator==(const MilestoneQueueControlsPreview &) const = default;
};

struct MilestoneReplacementPreview {
    MilestoneActionGroup current;
    MilestoneActionGroup proposed;
    bool operator==(const MilestoneReplacementPreview &) const = default;
};

struct MilestonePlaybackStopPreview {
    QString action;
    MilestonePlaybackStop status;
    bool operator==(const MilestonePlaybackStopPreview &) const = default;
};

struct MilestoneStopPreview {
    MilestoneActionGroup current;
    MilestoneActionGroup proposed;
    MilestoneQueueControls controls;
    QList<MilestonePlaybackStopPreview> playback;
    QList<MilestoneStop> choices;
    MilestoneStop defaultChoice;
    std::optional<MilestoneStop> selected;
    bool operator==(const MilestoneStopPreview &) const = default;
};

struct MilestoneRefundPreview {
    MilestoneProgress progress;
    QList<MilestoneActionGroup> current;
    QList<MilestoneActionGroup> proposed;
    MilestoneQueueControls controls;
    QList<MilestoneRefund> choices;
    MilestoneRefund defaultPolicy;
    MilestoneRefund selected;
    bool operator==(const MilestoneRefundPreview &) const = default;
};

using MilestoneCommandPreview =
    std::variant<MilestoneTargetEditPreview, MilestoneManualPreview, MilestoneResetPreview,
                 MilestoneTimingPreview, MilestoneQueueControlsPreview, MilestoneReplacementPreview,
                 MilestoneStopPreview, MilestoneRefundPreview>;

enum class MilestoneCommandOutcome { Accepted, Rejected };

struct MilestoneCommandResult {
    MilestoneCommandOutcome outcome;
    std::optional<int> statusCode;
    QString detail;
    bool operator==(const MilestoneCommandResult &) const = default;
};

// Fixture seam. The in-process fake supplies both replies. A result supplies feedback
// and never changes milestone or queue state.
class MilestoneCommandSource {
  public:
    virtual ~MilestoneCommandSource() = default;
    virtual MilestoneCommandPreview preview(const MilestoneCommandRequest &request) = 0;
    virtual MilestoneCommandResult result(const MilestoneCommandRequest &request) = 0;
};

class MilestoneCommandPreviewModel : public QObject {
    Q_OBJECT

  public:
    explicit MilestoneCommandPreviewModel(MilestoneCommandSource &source,
                                          QObject *parent = nullptr);

    // Show the injected reply for this request. Only explicit submission asks for a result.
    // Replace the shown preview and its request together, clearing any earlier result.
    void showPreview(const MilestoneCommandRequest &request);
    std::optional<MilestoneCommandPreview> preview() const;
    // Ask the fake for feedback on the shown request, with its original operation ID and
    // revision. No automatic replay or refresh follows a rejected result.
    void requestResult();
    std::optional<MilestoneCommandResult> result() const;

  signals:
    void changed();

  private:
    struct ShownPreview {
        MilestoneCommandRequest request;
        MilestoneCommandPreview reply;
    };

    MilestoneCommandSource &source_;
    std::optional<ShownPreview> shown_;
    std::optional<MilestoneCommandResult> result_;
};

} // namespace subathon::desktop
