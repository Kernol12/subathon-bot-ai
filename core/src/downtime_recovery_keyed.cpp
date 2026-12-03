// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/core/core_seam_not_implemented.hpp>
#include <subathon/core/downtime_recovery_keyed.hpp>

namespace subathon::core {
// CORE-009 test-stage stubs for the keyed v1 calls; the implementation stage replaces
// them. They throw and never return a refusal value.
std::variant<RecoveryKeyedPreview, RecoveryKeyedPreviewRefusal>
preview_keyed_downtime_recovery(const RecoveryKeyedInput &) {
    throw CoreSeamNotImplemented{};
}

std::variant<RecoveryKeyedPreview, RecoveryKeyedReplayRefusal>
replay_keyed_downtime_recovery(const RecoveryKeyedInput &, const RecoveryKeyedRecord &) {
    throw CoreSeamNotImplemented{};
}

std::variant<RecoveryReviewWait, RecoveryKeyedWaitRefusal>
observe_keyed_recovery_review_wait(const RecoveryKeyedInput &, const RecoveryKeyedRecord &,
                                   const RecoveryKeyedReviewSnapshot &) {
    throw CoreSeamNotImplemented{};
}

std::variant<RecoveryKeyedReviewResolution, RecoveryKeyedReviewRefusal, RecoveryCorrectionRefusal>
resolve_keyed_recovery_review(const RecoveryKeyedInput &, const RecoveryKeyedRecord &,
                              const RecoveryKeyedReviewSnapshot &,
                              const RecoveryKeyedReviewCommand &,
                              const RecoveryKeyedReviewAccess &) {
    throw CoreSeamNotImplemented{};
}
} // namespace subathon::core
