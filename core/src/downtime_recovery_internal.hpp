// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// CORE-006 internals shared with the CORE-009 keyed calls (downtime_recovery_keyed.cpp).
// The keyed v1 result equals the legacy result wherever its contract says so, so the keyed
// calls reuse these steps instead of copying them. Private to the downtime recovery library.
#include <subathon/core/downtime_recovery.hpp>
#include <subathon/core/downtime_recovery_keyed.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace subathon::core::recovery_detail {

// Thrown by InputBudget when a call's logical input exceeds its bounds.
struct InputLimit {};

// Charge logical field widths (including presence/variant tags), string payloads
// and each element of every supplied span, even when arguments share storage.
// One budget covers every caller input of one call.
class InputBudget {
  public:
    void bytes(std::size_t count) {
        if (count > remaining_) {
            throw InputLimit{};
        }
        remaining_ -= count;
    }

    template <typename... Strings> void references(const Strings &...values) {
        (reference(values), ...);
    }

    void optional_reference(const std::optional<std::string> &value) {
        bytes(1);
        if (value) {
            reference(*value);
        }
    }

    void entries(std::size_t count) {
        if (count > entries_remaining_) {
            throw InputLimit{};
        }
        entries_remaining_ -= count;
    }

    void rows(std::size_t count, std::size_t width) {
        if (count > remaining_ / width) {
            throw InputLimit{};
        }
        bytes(count * width);
    }

  private:
    void reference(const std::string &value) {
        if (value.size() > recovery_max_reference_bytes) {
            throw InputLimit{};
        }
        bytes(value.size());
    }

    std::size_t remaining_ = recovery_max_input_bytes;
    std::size_t entries_remaining_ = recovery_max_schedule_entries;
};

// Legacy input charges, in the legacy widths. The authorization overload charges no access
// variant tag; the access overload adds it.
void charge(InputBudget &budget, const DowntimeRecoveryInput &input);
void charge(InputBudget &budget, const RecoveryReviewSnapshot &snapshot);
void charge(InputBudget &budget, const RecoveryReviewCommand &command);
void charge(InputBudget &budget, const RecoveryReviewAuthorization &authorization);
void charge(InputBudget &budget, const RecoveryReviewAccess &access);

// Legacy validation. Each throws std::invalid_argument for an invalid input.
void validate(const DowntimeRecoveryInput &input);
void validate(const RecoveryReviewSnapshot &snapshot);
void validate(const RecoveryReviewCommand &command);
void validate(const RecoveryReviewAuthorization &authorization);
void validate(RecoveryReviewAccessRefusal refusal);
void validate(const RecoveryReviewAccess &access);

using Windows = std::vector<ScheduledPauseWindow>;

// One pause start that the legacy selection chose, with its #720 key. The schedule_ref
// points into the caller's input spans, which outlive the call.
struct SelectedPause {
    const std::string *schedule_ref;
    ScheduleOccurrenceId occurrence;
    ScheduledPauseWindow window;
};

// Merged legacy windows of a complete schedule, or why the schedule is unavailable.
using Reconstruction = std::variant<Windows, RecoveryScheduleUnavailable>;

// The legacy schedule reconstruction of a validated input. When `selected` is given, it
// also receives every newly selected pause in selection order.
[[nodiscard]] Reconstruction reconstruct_schedule(const DowntimeRecoveryInput &input,
                                                  std::vector<SelectedPause> *selected = nullptr);

// Sorts windows by start and merges overlapping or touching ones in place.
void merge_windows(Windows &windows);

// End of a retained row's effective window: its stop, or its original end.
[[nodiscard]] std::int64_t effective_end(const RecoveryRetainedPause &row);

// The legacy preview of a validated input for the given reconstruction. When `trace` is
// given and Count runs, it receives each Schedule membership change that Count applied.
[[nodiscard]] DowntimeRecoveryPreview
make_preview(const DowntimeRecoveryInput &input, const Reconstruction &reconstruction,
             std::vector<RecoveryScheduleTraceEntry> *trace = nullptr);

// The legacy preview in the base step order: deadline, Freeze, then the reconstruction.
// Used by the legacy entry points.
[[nodiscard]] DowntimeRecoveryPreview make_preview(const DowntimeRecoveryInput &input);

// The legacy wait observation on a validated snapshot.
[[nodiscard]] std::variant<RecoveryReviewWait, RecoveryWaitRefusal>
observe_validated_wait(const RecoveryReviewSnapshot &snapshot);

// The legacy StaleReview binding: the command, its trusted echo, the snapshot and the
// input must agree, and the input must not already be in RecoveryReview.
[[nodiscard]] bool stale_review(const DowntimeRecoveryInput &input,
                                const RecoveryReviewSnapshot &snapshot,
                                const RecoveryReviewCommand &command,
                                const RecoveryReviewAuthorization &authorization);

// The legacy resolution after binding and NoReviewPending: hold consistency, the decision
// deadline, the choice (which must be in `admitted` and present in `preview`), the current
// timer validity and the optional correction. Throws std::invalid_argument as the legacy
// call does.
[[nodiscard]] std::variant<RecoveryReviewResolution, RecoveryReviewRefusal,
                           RecoveryCorrectionRefusal>
resolve_with_preview(const DowntimeRecoveryInput &input, const RecoveryReviewSnapshot &snapshot,
                     const RecoveryReviewCommand &command,
                     const RecoveryReviewAuthorization &authorization,
                     DowntimeRecoveryPreview preview,
                     std::span<const RecoveryOfflineChoice> admitted);

// Freeze, then CountElapsed when the preview carries it.
[[nodiscard]] std::vector<RecoveryOfflineChoice>
admitted_choices(const DowntimeRecoveryPreview &preview);

} // namespace subathon::core::recovery_detail
