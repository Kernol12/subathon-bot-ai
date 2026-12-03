// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <subathon/core/downtime_recovery.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace subathon::core {

// CORE-009 keyed downtime preview/resolver v1 (STORAGE-003 r3 l.134-157). Pure
// proposals beside the legacy CORE-006 calls, which keep their interfaces and
// semantics. The keyed calls never fall back to the legacy preview for a decision:
// wait and resolution replay the stored v1 record and use only its admitted result.
inline constexpr std::uint32_t recovery_keyed_version_v1 = 1;

// #720 delivery ceiling: retained distinct keys plus newly selected keys.
inline constexpr std::size_t recovery_keyed_max_delivery_keys = 16'384;
// #720 rule ceiling per configuration, applied to the captured schedules.
inline constexpr std::size_t recovery_keyed_max_schedules = 128;
// v1 ceiling for the logical bytes of one keyed preview (rows, windows and traces).
inline constexpr std::size_t recovery_keyed_max_output_bytes = 16'777'216;

// Typed reasons for a keyed closure that cannot be proved. Coverage, MissingUtc and
// ReconstructionLimit are derived by core. MultiEpoch, Source, DeliveryCoverage and
// UnresolvedFrontier are #720 facts that only the caller can establish.
// The first applicable reason wins: MissingUtc (either observation has no UTC), then
// the declared #720 reason, then the original legacy schedule fact (Coverage, Source
// and ReconstructionLimit keep their name; DeliveryContext becomes DeliveryCoverage),
// then core zone Coverage, then ReconstructionLimit. The preview's legacy
// schedule_unavailable is mapped back: Coverage, MultiEpoch and MissingUtc to Coverage;
// DeliveryCoverage and UnresolvedFrontier to DeliveryContext; Source and
// ReconstructionLimit to themselves.
enum class RecoveryKeyedUnavailable {
    Coverage,
    MultiEpoch,
    Source,
    DeliveryCoverage,
    UnresolvedFrontier,
    MissingUtc,
    ReconstructionLimit
};

// #720 delivery and limit basis captured for the checkpoint.
struct RecoveryKeyedDeliveryBasis {
    // Immutable #720 ledger revision and delivery-limit basis.
    std::string delivery_basis_ref;
    // The one captured #181-representable epoch and zone binding.
    std::string epoch_ref;
    // Distinct #720 keys already retained for this lineage, including stopped, expired,
    // replay-only and demoted keys outside this input. Never less than the distinct
    // delivered and retained keys present in the input.
    std::size_t retained_delivery_keys{};
    // Last #720 frontier proved before this restart, echoed unchanged. Absent: none.
    // Not validated by core; relation defined by #835.
    std::optional<RecoveryUtcInstant> last_proved_frontier;
    // A caller-owned #720 reason (MultiEpoch, Source, DeliveryCoverage or
    // UnresolvedFrontier) that makes the keyed closure unavailable.
    std::optional<RecoveryKeyedUnavailable> declared_unavailable;
};

// The full original #181 input plus its #720 basis. The legacy input's spans must
// stay alive and unchanged for the duration of each call.
struct RecoveryKeyedInput {
    std::uint32_t version{recovery_keyed_version_v1};
    DowntimeRecoveryInput original;
    RecoveryKeyedDeliveryBasis delivery;
};

// One exact #720 key with its original half-open UTC interval.
struct RecoveryKeyedRow {
    std::string schedule_ref;
    ScheduleOccurrenceId occurrence;
    ScheduledPauseWindow original;
    // Retained rows only: the retained stop; selected rows never carry one.
    std::optional<RecoveryUtcInstant> stopped_at;
};

// Complete keyed closure. `retained` echoes every input RecoveryRetainedPause 1:1 with
// its stopped_at, including a row whose stop has emptied its effective window (advisor
// 1133.2; r3 l.135-143: "retained effective windows/stops", "the complete keyed
// closure", "full original #181 input/facts", "Retained rows/stops are tagged
// separately"). Selected rows are ordered by original UTC start, schedule ref bytes,
// nominal local start, then First before Second (r3 l.142-143); retained rows use the
// same order (ASSUMPTION: r3 orders only new rows). Selected rows are new keys
// whose start lies in (checkpoint, restart], and strictly before the hard end D when
// the deadline is Reached at restart (r3 l.159); a key starting exactly at D is
// dropped. Merged windows are the timer projection of the retained effective windows
// and the selected windows, sorted and merged.
struct RecoveryKeyedClosure {
    std::vector<RecoveryKeyedRow> retained;
    std::vector<RecoveryKeyedRow> selected;
    std::vector<ScheduledPauseWindow> merged;
};

// No prefix: an unavailable closure carries no rows, only its reason and frontier.
struct RecoveryKeyedUnavailability {
    RecoveryKeyedUnavailable reason;
    std::optional<RecoveryUtcInstant> last_proved_frontier;

    bool operator==(const RecoveryKeyedUnavailability &) const = default;
};

using RecoveryKeyedOutcome = std::variant<RecoveryKeyedUnavailability, RecoveryKeyedClosure>;

enum class RecoveryScheduleMembership { Entered, Left };

// One Schedule membership change that Count actually applied while still Active.
struct RecoveryScheduleTraceEntry {
    RecoveryUtcInstant utc;
    RecoveryScheduleMembership change;

    bool operator==(const RecoveryScheduleTraceEntry &) const = default;
};

// The v1 preview. With an available closure, `preview` equals the legacy
// preview_downtime_recovery result for the same original input. With an unavailable
// closure, Freeze keeps the original countdown and pause (Schedule uncertain) subject
// to the independent hard end, CountElapsed is absent, schedule_unavailable carries
// the mapped legacy reason, and configured Count or Review takes the Review hold.
// The basis is held once, in preview.basis.
struct RecoveryKeyedPreview {
    std::uint32_t version{recovery_keyed_version_v1};
    std::string delivery_basis_ref;
    std::string epoch_ref;
    DowntimeRecoveryPreview preview;
    RecoveryKeyedOutcome keyed;
    // Empty unless CountElapsed is present.
    std::vector<RecoveryScheduleTraceEntry> count_schedule_trace;
    // Fixed for the episode: Freeze, then CountElapsed when present.
    std::vector<RecoveryOfflineChoice> admitted_choices;
};

// Refusal order in every keyed call: InputLimit, InvalidInput, UnknownVersion, then
// (resolve) access, then record and binding checks in the legacy order. Bounds and
// legacy-input validation do not depend on the version; every order here fails closed.
enum class RecoveryKeyedPreviewRefusal {
    InputLimit,
    InvalidInput,
    UnknownVersion,
    ReviewAlreadyPending
};

// One bounded pass over the legacy selection (same CORE-004 calls, delivered IDs,
// zone, retained windows and (checkpoint, restart] slices). Input bounds are the
// legacy ones plus recovery_keyed_max_schedules (r3 l.146) and refuse with InputLimit
// before any selection, even where the legacy preview accepts the same input.
// Exceeding the delivery-key or output-byte ceiling is not a refusal: it yields
// ReconstructionLimit. Output bytes charge, once each: the bytes of every reference
// the preview holds (the four preview.basis refs, delivery_basis_ref and epoch_ref),
// each row's schedule_ref bytes plus 26 (plus 8 when stopped), 16 per merged window and
// progression slice, 10 per lifecycle transition, 9 per trace entry, and 1 per pause
// reason in each proposal and per admitted choice. Checked before copying. Other
// fixed-width scalars are not charged.
[[nodiscard]] std::variant<RecoveryKeyedPreview, RecoveryKeyedPreviewRefusal>
preview_keyed_downtime_recovery(const RecoveryKeyedInput &input);

// The immutable durable record: a storage reference bound to the exact preview.
struct RecoveryKeyedRecordRef {
    std::string record_ref;
    std::uint32_t version{recovery_keyed_version_v1};

    bool operator==(const RecoveryKeyedRecordRef &) const = default;
};

struct RecoveryKeyedRecord {
    RecoveryKeyedRecordRef ref;
    RecoveryKeyedPreview preview;
};

enum class RecoveryKeyedReplayRefusal {
    InputLimit,
    InvalidInput,
    UnknownVersion,
    ReviewAlreadyPending,
    RecordMismatch
};

// Reload validation. Recompute the v1 preview from the original input and require
// equality with the record in every ordered field and explicit tag, including on
// unavailability. Returns the replayed preview; any difference is RecordMismatch.
// An original input already in RecoveryReview cannot be recomputed and is
// ReviewAlreadyPending, as in the preview.
[[nodiscard]] std::variant<RecoveryKeyedPreview, RecoveryKeyedReplayRefusal>
replay_keyed_downtime_recovery(const RecoveryKeyedInput &input, const RecoveryKeyedRecord &record);

// The current Review snapshot bound to the episode's keyed record.
struct RecoveryKeyedReviewSnapshot {
    RecoveryReviewSnapshot review;
    RecoveryKeyedRecordRef record;
};

enum class RecoveryKeyedWaitRefusal {
    InputLimit,
    InvalidInput,
    UnknownVersion,
    ReviewAlreadyPending,
    RecordMismatch,
    NoReviewPending
};

// Replay first, then the legacy wait observation on the snapshot. A snapshot record
// other than record.ref is RecordMismatch. Waiting debits nothing and elects no keys.
[[nodiscard]] std::variant<RecoveryReviewWait, RecoveryKeyedWaitRefusal>
observe_keyed_recovery_review_wait(const RecoveryKeyedInput &input,
                                   const RecoveryKeyedRecord &record,
                                   const RecoveryKeyedReviewSnapshot &snapshot);

struct RecoveryKeyedReviewCommand {
    RecoveryReviewCommand command;
    RecoveryKeyedRecordRef expected_record;
};

// Trusted echo of the exact keyed command and record binding. Core compares every
// field; the command service establishes actual authority.
struct RecoveryKeyedReviewAuthorization {
    RecoveryReviewAuthorization authorization;
    RecoveryKeyedRecordRef record;
};

using RecoveryKeyedReviewAccess =
    std::variant<RecoveryReviewAccessRefusal, RecoveryKeyedReviewAuthorization>;

enum class RecoveryKeyedReviewRefusal {
    InputLimit,
    InvalidInput,
    UnknownVersion,
    AccessDenied,
    AccessUnknown,
    RecordMismatch,
    StaleReview,
    NoReviewPending,
    ChoiceUnavailable,
    DeadlineUnknown,
    WaitObservationRequired,
    CorrectionUnavailable
};

struct RecoveryKeyedReviewResolution {
    RecoveryReviewResolution resolution;
    RecoveryKeyedRecordRef record;
};

// Resolve against the record's admitted v1 result only. The choice must be in
// admitted_choices; resolution elects no new keys or coverage. Denied or unknown
// access refuses before any record comparison is disclosed. A replay difference or a
// snapshot record other than record.ref is RecordMismatch. A command expected_record or
// authorization record other than record.ref is StaleReview, as is an original input
// already in RecoveryReview (legacy rule). Otherwise the legacy binding, deadline and
// correction rules apply unchanged. No refusal applies a partial selection or correction.
[[nodiscard]] std::variant<RecoveryKeyedReviewResolution, RecoveryKeyedReviewRefusal,
                           RecoveryCorrectionRefusal>
resolve_keyed_recovery_review(const RecoveryKeyedInput &input, const RecoveryKeyedRecord &record,
                              const RecoveryKeyedReviewSnapshot &snapshot,
                              const RecoveryKeyedReviewCommand &command,
                              const RecoveryKeyedReviewAccess &access);

} // namespace subathon::core
