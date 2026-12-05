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
// v1 ceiling for the logical bytes of one keyed preview, including a stored one
// supplied back as a record (r3 l.147-148, "v1 16 MiB keyed/preview/trace output").
inline constexpr std::size_t recovery_keyed_max_output_bytes = 16'777'216;
// Maximum logical size of a stored record: the preview at its ceiling plus the record
// wrapper (record_ref at most recovery_max_reference_bytes, version 4). The logical
// record has no further framing; a physical encoding is #835's, which must accept
// exactly this maximum.
inline constexpr std::size_t recovery_keyed_max_record_bytes =
    recovery_keyed_max_output_bytes + recovery_max_reference_bytes + 4;

// Input bounds of every keyed call (r3 l.146, l.154, l.235-237). One combined budget of
// recovery_max_input_bytes, with recovery_max_reference_bytes per reference and the
// legacy entry ceiling, charges every caller input except the stored record: the
// original input at the legacy widths; version 4; delivery_basis_ref and epoch_ref as
// references; retained_delivery_keys 8; last_proved_frontier and declared_unavailable
// 1 plus 8 or 1 when present; the snapshot, command and access at the legacy widths;
// and each keyed RecordRef (snapshot, command, authorization) as a reference plus 4.
//
// A stored record supplied to replay, wait or resolve is admitted against the fixed v1
// limits before any element is read, compared or copied. First the counts: retained
// plus selected rows and merged windows each at most recovery_max_schedule_windows, at
// most two admitted choices and four transitions per proposal. Then the wrapper under
// its own limits, outside the preview ceiling: record_ref within
// recovery_max_reference_bytes, plus 4 for the version. Then the stored preview alone
// at the output tariff below, each row ref within recovery_max_reference_bytes,
// against recovery_keyed_max_output_bytes exactly as at production (r3 l.147-148),
// stopping at the first excess. Any excess is InputLimit. So every preview that
// production admits replays under any valid record_ref.
//
// Output tariff (checked arithmetic, accounted before any copy). Every field the
// preview holds is charged once. Enum and presence tags 1, instants and durations 8,
// as in the legacy input budget (downtime_recovery.cpp). version 4 (ASSUMPTION: no
// legacy width). References: their bytes. preview.basis: its four references. Policy,
// deadline_at_restart and the keyed variant tag 1 each; gap_unavailable,
// schedule_unavailable, count_elapsed and review_hold: tag 1 plus their content.
// A proposal: timer state 19 (legacy width) plus its pause (1 per reason, notice 1,
// each pending 1 or 9, the legacy width), 10 per transition (enum, instant, basis) and
// 16 per progression slice (instant, duration). Closure rows: schedule_ref bytes plus
// 26 (nominal 8, run 1, window 16, stop tag 1), plus 8 when stopped; 16 per merged
// window. Unavailability: reason 1 plus frontier 1 or 9. 9 per trace entry; 1 per
// admitted choice. Vector lengths are not charged (ASSUMPTION: elements carry them).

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
// the deadline is Reached at restart (r3 l.160); a key starting exactly at D is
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

// Refusal order in every keyed call: InputLimit, InvalidInput, UnknownVersion for the
// caller inputs other than the stored record; then (resolve only) the access refusal;
// then the stored record. An empty delivery_basis_ref, epoch_ref or caller record_ref
// (snapshot, command, authorization) is caller InvalidInput. The stored-record block
// order is InputLimit (v1 limits above), InvalidInput (empty stored record_ref),
// UnknownVersion (record ref or preview version), then ReviewAlreadyPending (replay,
// wait), then the binding and replay checks in the legacy order; after caller inputs
// and, in resolve, after access refusal. Bounds and legacy-input validation do not
// depend on the version, and nothing derived from the stored record is returned to a
// denied or unknown caller; every order fails closed.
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
// ReconstructionLimit. The would-be complete preview is charged at the output tariff
// above and accounted before any group is copied into the result.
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

// Replay first. Then the snapshot must belong to the admitted record: snapshot.record
// equals record.ref, and the snapshot's timer_lineage and facts_bundle_ref equal the
// original input's basis; otherwise RecordMismatch, before any wait result. Then the
// legacy wait observation on the snapshot. Waiting debits nothing and elects no keys.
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
// access refuses before any stored-record bound, version or comparison result. A
// replay difference or a snapshot record other than record.ref is RecordMismatch. A
// command expected_record or authorization record other than record.ref is
// StaleReview, as is an original input already in RecoveryReview (legacy rule).
// Otherwise the legacy binding, deadline and correction rules apply unchanged. No
// refusal applies a partial selection or correction.
[[nodiscard]] std::variant<RecoveryKeyedReviewResolution, RecoveryKeyedReviewRefusal,
                           RecoveryCorrectionRefusal>
resolve_keyed_recovery_review(const RecoveryKeyedInput &input, const RecoveryKeyedRecord &record,
                              const RecoveryKeyedReviewSnapshot &snapshot,
                              const RecoveryKeyedReviewCommand &command,
                              const RecoveryKeyedReviewAccess &access);

} // namespace subathon::core
