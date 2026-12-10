// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/contribution_list_model.hpp"
#include "subathon/desktop/milestone_command_preview_model.hpp"
#include "subathon/desktop/timer_command_preview_model.hpp"

#include <QtTypes>

#include <variant>

namespace subathon::desktop {

enum class ContributionReviewDecision { Accept, Reject };
enum class ContributionAcceptanceMode { Normal, Silent };
enum class ContributionRefundExtent { Partial, Full };

struct ContributionMilestoneChoice {
    QString milestone;
    MilestoneRelease release;
    bool operator==(const ContributionMilestoneChoice &) const = default;
};

struct ReviewContributions {
    QStringList contributions;
    ContributionReviewDecision decision;
    std::optional<ContributionAcceptanceMode> mode; // Acceptance only.
    QList<ContributionMilestoneChoice> releases;
    std::optional<ContributionOverride> override;
    bool operator==(const ReviewContributions &) const = default;
};

struct ReverseContribution {
    QString contribution;
    ContributionRefundExtent extent;
    ContributionMoney refund;
    TimerRefundChoice overflow;
    MilestoneRefund milestonePolicy;
    bool operator==(const ReverseContribution &) const = default;
};

using ContributionCommand = std::variant<ReviewContributions, ReverseContribution>;

struct ContributionCommandRequest {
    QString operationId;
    quint64 expectedRevision;
    ContributionCommand command;
    bool operator==(const ContributionCommandRequest &) const = default;
};

struct ContributionReviewItem {
    QString contribution;
    ContributionStates states;
    QList<ContributionEffect> effects;
    QList<MilestoneGroupDisposition> milestones;
    QStringList ordinaryActions;
    bool operator==(const ContributionReviewItem &) const = default;
};

struct ContributionReviewPreview {
    QString actor;
    QList<MilestoneRelease> releaseOptions;
    QList<ContributionReviewItem> items;
    std::optional<ContributionOverride> calculationOverride;
    bool operator==(const ContributionReviewPreview &) const = default;
};

struct ContributionReversalEffect {
    ContributionEffect effect;
    QString cumulativeEntitlement;
    QString alreadyReversed;
    QString remaining;
    bool operator==(const ContributionReversalEffect &) const = default;
};

// Display both timer debt values using the supplied text and precision.
struct ContributionTimerDebt {
    QString current;
    QString proposed;
    bool operator==(const ContributionTimerDebt &) const = default;
};

struct ContributionRetainedMilestone {
    QString group;
    MilestoneGroupDisposition disposition;
    QString deficit;
    QStringList pendingActions;
    QStringList performedActions;
    bool operator==(const ContributionRetainedMilestone &) const = default;
};

struct ContributionReversalPreview {
    QString originalCredit;
    QString originalEvent;
    ContributionMoney originalMoney;
    std::optional<ContributionRate> originalRate;
    ReverseContribution decision;
    QList<ContributionReversalEffect> effects;
    ContributionTimerDebt debt;
    QList<ContributionRetainedMilestone> completed;
    QList<MilestoneReviewHold> reviewHolds;
    QStringList waitingGroups;
    bool operator==(const ContributionReversalPreview &) const = default;
};

using ContributionPreview = std::variant<ContributionReviewPreview, ContributionReversalPreview>;

struct ContributionConflict {
    quint64 revision;
    ContributionPreview current;
    bool operator==(const ContributionConflict &) const = default;
};

enum class ContributionCommandOutcome { Current, Rejected, Stale };

struct ContributionCommandResult {
    ContributionCommandOutcome outcome;
    std::optional<int> statusCode;
    QString detail;
    std::optional<ContributionConflict> conflict;
    bool operator==(const ContributionCommandResult &) const = default;
};

class ContributionCommandSource {
  public:
    virtual ~ContributionCommandSource() = default;
    virtual ContributionPreview preview(const ContributionCommandRequest &request) = 0;
    virtual ContributionCommandResult result(const ContributionCommandRequest &request) = 0;
};

class ContributionCommandPreviewModel : public QObject {
    Q_OBJECT

  public:
    explicit ContributionCommandPreviewModel(ContributionCommandSource &source,
                                             QObject *parent = nullptr);

    // Show the server's preview reply and retain its request for explicit submission.
    // Replace the shown preview and its request together, clearing any earlier result.
    void showPreview(const ContributionCommandRequest &request);
    std::optional<ContributionPreview> preview() const;
    // A result may carry a changed preview alongside the originally shown preview.
    void requestResult();
    std::optional<ContributionCommandResult> result() const;

  signals:
    void changed();

  private:
    struct ShownPreview {
        ContributionCommandRequest request;
        ContributionPreview reply;
    };

    ContributionCommandSource &source_;
    std::optional<ShownPreview> shown_;
    std::optional<ContributionCommandResult> result_;
};

} // namespace subathon::desktop
