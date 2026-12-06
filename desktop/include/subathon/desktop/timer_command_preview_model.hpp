// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "subathon/desktop/timer_status_model.hpp"

#include <QtTypes>

#include <variant>

namespace subathon::desktop {

enum class TimerAction { Start, PauseManually, ResumeManually, ConfirmFinish };
enum class TimerGraceChoice { Reset, Retain };
enum class TimerPendingChoice { Resume, KeepDeferred, Skip };
enum class TimerGroupState { Pending, Resumed, Deferred, Skipped, Held, Performed };
enum class TimerRecoveryChoice { CountElapsed, Freeze };
enum class TimerRefundChoice { StopAtZero, CarryDebt, RequireReview };
enum class TimerCapChoice { Keep, Reduce, Abort };

struct KeepTimerSetting {
    bool operator==(const KeepTimerSetting &) const = default;
};

struct ClearTimerSetting {
    bool operator==(const ClearTimerSetting &) const = default;
};

template <typename Value>
using TimerSettingEdit = std::variant<KeepTimerSetting, Value, ClearTimerSetting>;

struct TimerPendingGroupChoice {
    QString group;
    TimerPendingChoice choice;
    bool operator==(const TimerPendingGroupChoice &) const = default;
};

struct ReopenTimer {
    TimerDuration remainingMain;
    TimerGraceChoice grace;
    std::optional<TimerDuration> debtCorrection;
    QList<TimerPendingGroupChoice> pendingGroups;
    TimerSettingEdit<QDateTime> hardEnd;
    bool operator==(const ReopenTimer &) const = default;
};

struct ReviewTimerRecovery {
    TimerRecoveryChoice choice;
    std::optional<TimerDuration> correction;
    bool operator==(const ReviewTimerRecovery &) const = default;
};

struct EditTimer {
    std::optional<TimerDuration> signedTimeChange;
    TimerSettingEdit<QDateTime> hardEnd;
    TimerSettingEdit<TimerDuration> cap;
    std::optional<TimerCapChoice> capChoice;
    bool operator==(const EditTimer &) const = default;
};

using TimerCommand =
    std::variant<TimerAction, ReopenTimer, ReviewTimerRecovery, TimerRefundChoice, EditTimer>;

struct TimerCommandRequest {
    QString operationId;
    quint64 expectedRevision;
    TimerCommand command;
    bool operator==(const TimerCommandRequest &) const = default;
};

struct TimerGroupPreview {
    QString group;
    TimerGroupState state;
    bool operator==(const TimerGroupPreview &) const = default;
};

struct TimerCapConsequence {
    TimerDuration main;
    TimerDuration cap;
    bool limitsFutureAdditions;
    bool auditedReduction;
    bool operator==(const TimerCapConsequence &) const = default;
};

struct TimerCapPreview {
    TimerCapConsequence keep;
    TimerCapConsequence reduce;
    TimerCapConsequence abort;
    bool operator==(const TimerCapPreview &) const = default;
};

struct TimerRecoveryPreview {
    TimerDuration gap;
    TimerDuration mainIfCountElapsed;
    TimerDuration mainIfFrozen;
    bool operator==(const TimerRecoveryPreview &) const = default;
};

struct TimerCommandPreview {
    TimerSnapshot current;
    TimerSnapshot proposed;
    std::optional<TimerDuration> currentDebt;
    std::optional<TimerDuration> proposedDebt;
    std::optional<QList<TimerGroupPreview>> pendingGroups;
    std::optional<TimerRecoveryPreview> recovery;
    // Presence signals that the scripted cap change needs an explicit choice.
    std::optional<TimerCapPreview> capWarning;
    std::optional<bool> adjustmentHeld;
    bool operator==(const TimerCommandPreview &) const = default;
};

enum class TimerCommandOutcome { Current, Stale, Rejected };

struct TimerCommandResult {
    TimerCommandOutcome outcome;
    std::optional<int> statusCode;
    QString detail;
    bool operator==(const TimerCommandResult &) const = default;
};

// Fixture seam. Both replies are authored by the in-process fake; no live transport or
// permission facts enter the model. A result supplies feedback and never changes timer state.
class TimerCommandSource {
  public:
    virtual ~TimerCommandSource() = default;
    virtual TimerCommandPreview preview(const TimerCommandRequest &request) = 0;
    virtual TimerCommandResult result(const TimerCommandRequest &request) = 0;
};

class TimerCommandPreviewModel : public QObject {
    Q_OBJECT

  public:
    explicit TimerCommandPreviewModel(TimerCommandSource &source, QObject *parent = nullptr);

    // Replace the shown preview and its request together.
    void showPreview(const TimerCommandRequest &request);
    std::optional<TimerCommandPreview> preview() const;
    // Ask the fake for feedback on the shown request, with its original operation ID and
    // revision. No automatic replay or refresh follows a stale or rejected result.
    void requestResult();
    std::optional<TimerCommandResult> result() const;

  signals:
    void changed();

  private:
    struct ShownPreview {
        TimerCommandRequest request;
        TimerCommandPreview reply;
    };

    TimerCommandSource &source_;
    std::optional<ShownPreview> shown_;
    std::optional<TimerCommandResult> result_;
};

} // namespace subathon::desktop
