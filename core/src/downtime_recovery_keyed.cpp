// SPDX-License-Identifier: GPL-3.0-or-later
#include "downtime_recovery_internal.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>

namespace subathon::core {
namespace {
using namespace recovery_detail;
using Keyed = RecoveryKeyedUnavailable;

void require(bool condition) {
    if (!condition) {
        throw std::invalid_argument("Invalid keyed downtime recovery input");
    }
}

bool known(std::uint32_t version) { return version == recovery_keyed_version_v1; }

const RecoveryScheduleCoverage *coverage_of(const DowntimeRecoveryInput &input) {
    return std::get_if<RecoveryScheduleCoverage>(&input.schedule);
}

// ---- Caller inputs (header: input bounds and refusal order) ----

// The legacy charge of the original input, the keyed fields, and the schedule ceiling.
void charge_keyed_input(InputBudget &budget, const RecoveryKeyedInput &input) {
    charge(budget, input.original);
    const auto &delivery = input.delivery;
    budget.bytes(4); // version
    budget.references(delivery.delivery_basis_ref, delivery.epoch_ref);
    budget.bytes(8); // retained_delivery_keys
    budget.bytes(delivery.last_proved_frontier ? 9 : 1);
    budget.bytes(delivery.declared_unavailable ? 2 : 1);
    const auto *coverage = coverage_of(input.original);
    if (coverage && coverage->schedules.size() > recovery_keyed_max_schedules) {
        throw InputLimit{};
    }
}

// A caller-supplied keyed RecordRef: its reference plus the version.
void charge_record_ref(InputBudget &budget, const RecoveryKeyedRecordRef &ref) {
    budget.references(ref.record_ref);
    budget.bytes(4);
}

// Distinct #720 keys (schedule ref and occurrence) delivered or retained in the input.
std::size_t distinct_input_keys(const DowntimeRecoveryInput &input) {
    const auto *coverage = coverage_of(input);
    if (!coverage) {
        return 0;
    }
    std::set<std::tuple<std::string_view, std::int64_t, ScheduleFoldRun>> keys;
    const auto insert = [&keys](const std::string &ref, const ScheduleOccurrenceId &id) {
        keys.emplace(ref, id.nominal_local_start.time_since_epoch().count(), id.run);
    };
    for (const auto &rule : coverage->schedules) {
        for (const auto &id : rule.delivered) {
            insert(rule.schedule_ref, id);
        }
    }
    for (const auto &row : coverage->retained) {
        insert(row.schedule_ref, row.occurrence);
    }
    return keys.size();
}

// Legacy validation of the original input, then the keyed facts: both delivery refs are
// non-empty (1133.40), only the caller-owned reasons may be declared, and the retained key
// count covers every key in the input. Runs in full before any branch on the schedule fact
// or a missing UTC (R1133T2a-13).
void validate_keyed_input(const RecoveryKeyedInput &input) {
    validate(input.original);
    require(!input.delivery.delivery_basis_ref.empty() && !input.delivery.epoch_ref.empty());
    if (const auto declared = input.delivery.declared_unavailable) {
        require(*declared == Keyed::MultiEpoch || *declared == Keyed::Source ||
                *declared == Keyed::DeliveryCoverage || *declared == Keyed::UnresolvedFrontier);
    }
    require(input.delivery.retained_delivery_keys >= distinct_input_keys(input.original));
}

bool in_review(const RecoveryKeyedInput &input) {
    return input.original.pause.reasons.contains(PauseReason::RecoveryReview);
}

// ---- Output tariff (header: "Output tariff") ----

// Thrown when a preview's logical bytes exceed recovery_keyed_max_output_bytes, or a stored
// row reference exceeds recovery_max_reference_bytes.
struct OutputLimit {};

// Checked accounting against the v1 output ceiling. Each charge is compared with the
// remainder before it is subtracted, so no arithmetic can overflow.
class OutputBudget {
  public:
    void bytes(std::size_t count) {
        if (count > remaining_) {
            throw OutputLimit{};
        }
        remaining_ -= count;
    }

    void rows(std::size_t count, std::size_t width) {
        if (count > remaining_ / width) {
            throw OutputLimit{};
        }
        bytes(count * width);
    }

  private:
    std::size_t remaining_ = recovery_keyed_max_output_bytes;
};

template <typename T> std::size_t optional_width(const std::optional<T> &value) {
    return value ? 9 : 1;
}

// A proposal: timer 19, the pause (1 per reason, notice 1, each pending 1 or 9), 10 per
// transition and 16 per progression slice.
void tariff(OutputBudget &budget, const RecoveryTimerProposal &proposal) {
    const auto &pause = proposal.pause;
    budget.bytes(19);
    budget.rows(pause.reasons.size(), 1);
    budget.bytes(1 + optional_width(pause.stream_offline_pending_ms) +
                 optional_width(pause.client_disconnect_pending_ms) +
                 optional_width(pause.stream_unknown_pending_ms));
    budget.rows(proposal.transitions.size(), 10);
    budget.rows(proposal.progression.size(), 16);
}

// An optional proposal: tag 1 plus its content.
void tariff(OutputBudget &budget, const std::optional<RecoveryTimerProposal> &proposal) {
    budget.bytes(1);
    if (proposal) {
        tariff(budget, *proposal);
    }
}

// The legacy part: the four basis references, policy and deadline tags, the gap and
// schedule tags with their content, and the three proposals.
void tariff(OutputBudget &budget, const DowntimeRecoveryPreview &preview) {
    const auto &basis = preview.basis;
    budget.bytes(basis.timer_lineage.size());
    budget.bytes(basis.checkpoint_ref.size());
    budget.bytes(basis.configuration_revision.size());
    budget.bytes(basis.facts_bundle_ref.size());
    budget.bytes(2); // policy, deadline_at_restart
    budget.bytes(preview.gap_unavailable ? 2 : 1);
    budget.bytes(preview.schedule_unavailable ? 2 : 1);
    tariff(budget, preview.freeze);
    tariff(budget, preview.count_elapsed);
    tariff(budget, preview.review_hold);
}

// Every v1 field outside the keyed outcome's content: version 4, the two references, the
// legacy part, the keyed variant tag, 9 per trace entry and 1 per admitted choice.
void tariff_frame(OutputBudget &budget, const std::string &delivery_basis_ref,
                  const std::string &epoch_ref, const DowntimeRecoveryPreview &preview,
                  std::size_t trace_entries, std::size_t choices) {
    budget.bytes(4);
    budget.bytes(delivery_basis_ref.size());
    budget.bytes(epoch_ref.size());
    tariff(budget, preview);
    budget.bytes(1);
    budget.rows(trace_entries, 9);
    budget.rows(choices, 1);
}

// One closure row: its reference (at most recovery_max_reference_bytes), then nominal 8,
// run 1, window 16 and stop tag 1, plus 8 when stopped.
void tariff_row(OutputBudget &budget, const std::string &schedule_ref, bool stopped) {
    if (schedule_ref.size() > recovery_max_reference_bytes) {
        throw OutputLimit{};
    }
    budget.bytes(schedule_ref.size());
    budget.bytes(stopped ? 34 : 26);
}

// Unavailability: reason 1 plus the frontier, 1 or 9.
void tariff(OutputBudget &budget, const RecoveryKeyedUnavailability &unavailability) {
    budget.bytes(1 + optional_width(unavailability.last_proved_frontier));
}

// ---- Keyed closure ----

// Closure row order (r3 l.142-143): original UTC start, schedule ref bytes, nominal local
// start, then First before Second. Used for selected and retained rows alike.
auto row_order(const std::string &ref, const ScheduleOccurrenceId &id,
               const ScheduledPauseWindow &window) {
    return std::tuple{window.start_utc_ms, std::string_view{ref},
                      id.nominal_local_start.time_since_epoch().count(), id.run};
}

// The legacy schedule fact a keyed reason maps back to (header).
RecoveryScheduleUnavailable to_legacy(Keyed reason) {
    switch (reason) {
    case Keyed::DeliveryCoverage:
    case Keyed::UnresolvedFrontier:
        return RecoveryScheduleUnavailable::DeliveryContext;
    case Keyed::Source:
        return RecoveryScheduleUnavailable::Source;
    case Keyed::ReconstructionLimit:
        return RecoveryScheduleUnavailable::ReconstructionLimit;
    case Keyed::Coverage:
    case Keyed::MultiEpoch:
    case Keyed::MissingUtc:
        break;
    }
    return RecoveryScheduleUnavailable::Coverage;
}

// The keyed reason for a legacy schedule fact or a core reconstruction result (header).
Keyed from_legacy(RecoveryScheduleUnavailable reason) {
    switch (reason) {
    case RecoveryScheduleUnavailable::DeliveryContext:
        return Keyed::DeliveryCoverage;
    case RecoveryScheduleUnavailable::Source:
        return Keyed::Source;
    case RecoveryScheduleUnavailable::ReconstructionLimit:
        return Keyed::ReconstructionLimit;
    case RecoveryScheduleUnavailable::Coverage:
        break;
    }
    return Keyed::Coverage;
}

// Drops new keys starting at or after the hard end D when it is Reached at restart (r3
// l.160: the fence only starts strictly before D).
void fence_at_deadline(const DowntimeRecoveryInput &input, std::vector<SelectedPause> &selected) {
    const auto &deadline = input.config.hard_end_utc_ms;
    if (!deadline || input.restart.utc->ms < *deadline) {
        return;
    }
    std::erase_if(selected, [&deadline](const SelectedPause &pause) {
        return pause.window.start_utc_ms >= *deadline;
    });
}

// #720 delivery ceiling: retained distinct keys plus the newly selected keys.
bool exceeds_delivery_keys(std::size_t retained, std::size_t selected) {
    return retained > recovery_keyed_max_delivery_keys ||
           selected > recovery_keyed_max_delivery_keys - retained;
}

// The first applicable reason the closure cannot be proved, before output accounting, in
// the header's precedence: MissingUtc, declared, legacy fact, core Coverage, then
// ReconstructionLimit. With no reason, `reconstruction` holds the legacy windows and
// `selected` the fenced new keys.
std::optional<Keyed> unavailable_before_output(const RecoveryKeyedInput &input,
                                               Reconstruction &reconstruction,
                                               std::vector<SelectedPause> &selected) {
    const auto &original = input.original;
    if (!original.checkpoint.utc || !original.restart.utc) {
        return Keyed::MissingUtc;
    }
    if (input.delivery.declared_unavailable) {
        return *input.delivery.declared_unavailable;
    }
    if (const auto *fact = std::get_if<RecoveryScheduleUnavailable>(&original.schedule)) {
        return from_legacy(*fact);
    }
    reconstruction = reconstruct_schedule(original, &selected);
    if (const auto *core = std::get_if<RecoveryScheduleUnavailable>(&reconstruction)) {
        return from_legacy(*core);
    }
    fence_at_deadline(original, selected);
    if (exceeds_delivery_keys(input.delivery.retained_delivery_keys, selected.size())) {
        return Keyed::ReconstructionLimit;
    }
    return std::nullopt;
}

// An unavailable v1 preview: the legacy preview under the mapped schedule fact (Freeze keeps
// the original pause, no Count, the configured hold), no rows and no trace.
RecoveryKeyedPreview unavailable_preview(const RecoveryKeyedInput &input, Keyed reason) {
    auto preview = make_preview(input.original, Reconstruction{to_legacy(reason)});
    auto admitted = admitted_choices(preview);
    return {recovery_keyed_version_v1,
            input.delivery.delivery_basis_ref,
            input.delivery.epoch_ref,
            std::move(preview),
            RecoveryKeyedUnavailability{reason, input.delivery.last_proved_frontier},
            {},
            std::move(admitted)};
}

// The v1 preview of a validated input that is not already in Review. With an available
// closure, `preview` is the legacy preview of the same input.
RecoveryKeyedPreview compute_preview(const RecoveryKeyedInput &input) {
    const auto &original = input.original;
    Reconstruction reconstruction;
    std::vector<SelectedPause> selected;
    if (const auto reason = unavailable_before_output(input, reconstruction, selected)) {
        return unavailable_preview(input, *reason);
    }
    std::vector<RecoveryScheduleTraceEntry> trace;
    auto preview = make_preview(original, reconstruction, &trace);
    auto admitted = admitted_choices(preview);

    const auto &coverage = std::get<RecoveryScheduleCoverage>(original.schedule);
    std::vector<const RecoveryRetainedPause *> retained;
    retained.reserve(coverage.retained.size());
    for (const auto &row : coverage.retained) {
        retained.push_back(&row);
    }
    std::ranges::sort(retained, {}, [](const RecoveryRetainedPause *row) {
        return row_order(row->schedule_ref, row->occurrence, row->window);
    });
    std::ranges::sort(selected, {}, [](const SelectedPause &pause) {
        return row_order(*pause.schedule_ref, pause.occurrence, pause.window);
    });
    // Timer projection: the retained effective windows and the selected windows, merged.
    Windows merged;
    merged.reserve(retained.size() + selected.size());
    for (const auto *row : retained) {
        if (row->window.start_utc_ms < effective_end(*row)) {
            merged.push_back({row->window.start_utc_ms, effective_end(*row)});
        }
    }
    for (const auto &pause : selected) {
        merged.push_back(pause.window);
    }
    merge_windows(merged);

    // Account the would-be complete preview before any row is copied into the result.
    try {
        OutputBudget budget;
        tariff_frame(budget, input.delivery.delivery_basis_ref, input.delivery.epoch_ref, preview,
                     trace.size(), admitted.size());
        for (const auto *row : retained) {
            tariff_row(budget, row->schedule_ref, row->stopped_at.has_value());
        }
        for (const auto &pause : selected) {
            tariff_row(budget, *pause.schedule_ref, false);
        }
        budget.rows(merged.size(), 16);
    } catch (const OutputLimit &) {
        return unavailable_preview(input, Keyed::ReconstructionLimit);
    }

    RecoveryKeyedClosure closure;
    closure.retained.reserve(retained.size());
    for (const auto *row : retained) {
        closure.retained.push_back(
            {row->schedule_ref, row->occurrence, row->window, row->stopped_at});
    }
    closure.selected.reserve(selected.size());
    for (const auto &pause : selected) {
        closure.selected.push_back({*pause.schedule_ref, pause.occurrence, pause.window, {}});
    }
    closure.merged = std::move(merged);
    return {recovery_keyed_version_v1, input.delivery.delivery_basis_ref,
            input.delivery.epoch_ref,  std::move(preview),
            std::move(closure),        std::move(trace),
            std::move(admitted)};
}

// ---- Stored record ----

enum class StoredRefusal { InputLimit, InvalidInput, UnknownVersion };

std::size_t transition_count(const std::optional<RecoveryTimerProposal> &proposal) {
    return proposal ? proposal->transitions.size() : 0;
}

// Admits a stored record against the fixed v1 limits before any element is compared or
// copied: the counts, then the wrapper, then the preview alone at the output tariff, then
// an empty record_ref, then the two versions (header: stored record admission and refusal
// order; 1133.41).
std::optional<StoredRefusal> admit(const RecoveryKeyedRecord &record) {
    const auto &stored = record.preview;
    const auto &legacy = stored.preview;
    const auto *closure = std::get_if<RecoveryKeyedClosure>(&stored.keyed);
    if (closure &&
        (closure->retained.size() > recovery_max_schedule_windows ||
         closure->selected.size() > recovery_max_schedule_windows - closure->retained.size() ||
         closure->merged.size() > recovery_max_schedule_windows)) {
        return StoredRefusal::InputLimit;
    }
    if (stored.admitted_choices.size() > 2 || legacy.freeze.transitions.size() > 4 ||
        transition_count(legacy.count_elapsed) > 4 || transition_count(legacy.review_hold) > 4) {
        return StoredRefusal::InputLimit;
    }
    // The wrapper has its own limit outside the preview ceiling; its version adds 4.
    if (record.ref.record_ref.size() > recovery_max_reference_bytes) {
        return StoredRefusal::InputLimit;
    }
    try {
        OutputBudget budget;
        tariff_frame(budget, stored.delivery_basis_ref, stored.epoch_ref, legacy,
                     stored.count_schedule_trace.size(), stored.admitted_choices.size());
        if (closure) {
            for (const auto &row : closure->retained) {
                tariff_row(budget, row.schedule_ref, row.stopped_at.has_value());
            }
            for (const auto &row : closure->selected) {
                tariff_row(budget, row.schedule_ref, row.stopped_at.has_value());
            }
            budget.rows(closure->merged.size(), 16);
        } else {
            tariff(budget, std::get<RecoveryKeyedUnavailability>(stored.keyed));
        }
    } catch (const OutputLimit &) {
        return StoredRefusal::InputLimit;
    }
    if (record.ref.record_ref.empty()) {
        return StoredRefusal::InvalidInput;
    }
    if (!known(record.ref.version) || !known(stored.version)) {
        return StoredRefusal::UnknownVersion;
    }
    return std::nullopt;
}

// A stored-record refusal in the call's own enum (every keyed enum has all three names).
template <typename Refusal> Refusal stored_refusal(StoredRefusal refusal) {
    switch (refusal) {
    case StoredRefusal::InputLimit:
        return Refusal::InputLimit;
    case StoredRefusal::InvalidInput:
        return Refusal::InvalidInput;
    case StoredRefusal::UnknownVersion:
        break;
    }
    return Refusal::UnknownVersion;
}

// ---- Whole-record equality (header: "every ordered field and explicit tag") ----

bool same(const TimerState &left, const TimerState &right) {
    return left.lifecycle == right.lifecycle && left.phase == right.phase &&
           left.main_remaining_ms == right.main_remaining_ms &&
           left.grace_remaining_ms == right.grace_remaining_ms &&
           left.awaiting_confirmation == right.awaiting_confirmation;
}

bool same(const PauseState &left, const PauseState &right) {
    return left.reasons == right.reasons &&
           left.stream_offline_pending_ms == right.stream_offline_pending_ms &&
           left.client_disconnect_pending_ms == right.client_disconnect_pending_ms &&
           left.stream_unknown_pending_ms == right.stream_unknown_pending_ms &&
           left.stream_unknown_notice == right.stream_unknown_notice;
}

bool same(const RecoveryTransition &left, const RecoveryTransition &right) {
    return left.transition == right.transition && left.utc == right.utc &&
           left.basis == right.basis;
}

bool same(const RecoveryProgressSlice &left, const RecoveryProgressSlice &right) {
    return left.from == right.from && left.elapsed_ms == right.elapsed_ms;
}

bool same(const ScheduledPauseWindow &left, const ScheduledPauseWindow &right) {
    return left.start_utc_ms == right.start_utc_ms && left.end_utc_ms == right.end_utc_ms;
}

bool same(const RecoveryKeyedRow &left, const RecoveryKeyedRow &right) {
    return left.schedule_ref == right.schedule_ref && left.occurrence == right.occurrence &&
           same(left.original, right.original) && left.stopped_at == right.stopped_at;
}

// Element-wise equality of two ordered sequences, length included.
template <typename T> bool same(const std::vector<T> &left, const std::vector<T> &right) {
    return std::ranges::equal(left, right, [](const T &a, const T &b) { return same(a, b); });
}

bool same(const RecoveryTimerProposal &left, const RecoveryTimerProposal &right) {
    return same(left.timer, right.timer) && same(left.pause, right.pause) &&
           same(left.transitions, right.transitions) && same(left.progression, right.progression);
}

bool same(const std::optional<RecoveryTimerProposal> &left,
          const std::optional<RecoveryTimerProposal> &right) {
    return left.has_value() == right.has_value() && (!left || same(*left, *right));
}

bool same(const DowntimeRecoveryPreview &left, const DowntimeRecoveryPreview &right) {
    return left.basis.timer_lineage == right.basis.timer_lineage &&
           left.basis.checkpoint_ref == right.basis.checkpoint_ref &&
           left.basis.configuration_revision == right.basis.configuration_revision &&
           left.basis.facts_bundle_ref == right.basis.facts_bundle_ref &&
           left.policy == right.policy && same(left.freeze, right.freeze) &&
           same(left.count_elapsed, right.count_elapsed) &&
           same(left.review_hold, right.review_hold) &&
           left.deadline_at_restart == right.deadline_at_restart &&
           left.gap_unavailable == right.gap_unavailable &&
           left.schedule_unavailable == right.schedule_unavailable;
}

bool same(const RecoveryKeyedOutcome &left, const RecoveryKeyedOutcome &right) {
    if (left.index() != right.index()) {
        return false;
    }
    if (const auto *closure = std::get_if<RecoveryKeyedClosure>(&left)) {
        const auto &other = std::get<RecoveryKeyedClosure>(right);
        return same(closure->retained, other.retained) && same(closure->selected, other.selected) &&
               same(closure->merged, other.merged);
    }
    return std::get<RecoveryKeyedUnavailability>(left) ==
           std::get<RecoveryKeyedUnavailability>(right);
}

// The whole v1 preview, whatever the keyed outcome and whether or not Count is present.
bool same(const RecoveryKeyedPreview &left, const RecoveryKeyedPreview &right) {
    return left.version == right.version && left.delivery_basis_ref == right.delivery_basis_ref &&
           left.epoch_ref == right.epoch_ref && same(left.preview, right.preview) &&
           same(left.keyed, right.keyed) &&
           left.count_schedule_trace == right.count_schedule_trace &&
           left.admitted_choices == right.admitted_choices;
}

// The one whole-record comparison of replay, wait and resolve (R1133T2d-8). Recomputes the
// v1 preview of a validated input that is not in Review and returns it when it equals the
// admitted stored record; otherwise nothing, which each call reports as RecordMismatch.
std::optional<RecoveryKeyedPreview> replay_record(const RecoveryKeyedInput &input,
                                                  const RecoveryKeyedRecord &record) {
    auto replayed = compute_preview(input);
    if (!same(replayed, record.preview)) {
        return std::nullopt;
    }
    return replayed;
}

// The keyed refusal of the same name as a legacy resolution refusal.
RecoveryKeyedReviewRefusal keyed_refusal(RecoveryReviewRefusal refusal) {
    using R = RecoveryKeyedReviewRefusal;
    switch (refusal) {
    case RecoveryReviewRefusal::InputLimit:
        return R::InputLimit;
    case RecoveryReviewRefusal::InvalidInput:
        return R::InvalidInput;
    case RecoveryReviewRefusal::AccessDenied:
        return R::AccessDenied;
    case RecoveryReviewRefusal::AccessUnknown:
        return R::AccessUnknown;
    case RecoveryReviewRefusal::StaleReview:
        return R::StaleReview;
    case RecoveryReviewRefusal::NoReviewPending:
        return R::NoReviewPending;
    case RecoveryReviewRefusal::ChoiceUnavailable:
        return R::ChoiceUnavailable;
    case RecoveryReviewRefusal::DeadlineUnknown:
        return R::DeadlineUnknown;
    case RecoveryReviewRefusal::WaitObservationRequired:
        return R::WaitObservationRequired;
    case RecoveryReviewRefusal::CorrectionUnavailable:
        break;
    }
    return R::CorrectionUnavailable;
}
} // namespace

std::variant<RecoveryKeyedPreview, RecoveryKeyedPreviewRefusal>
preview_keyed_downtime_recovery(const RecoveryKeyedInput &input) {
    using Refusal = RecoveryKeyedPreviewRefusal;
    try {
        InputBudget budget;
        charge_keyed_input(budget, input);
        validate_keyed_input(input);
        if (!known(input.version)) {
            return Refusal::UnknownVersion;
        }
        if (in_review(input)) {
            return Refusal::ReviewAlreadyPending;
        }
        return compute_preview(input);
    } catch (const InputLimit &) {
        return Refusal::InputLimit;
    } catch (const std::invalid_argument &) {
        return Refusal::InvalidInput;
    }
}

std::variant<RecoveryKeyedPreview, RecoveryKeyedReplayRefusal>
replay_keyed_downtime_recovery(const RecoveryKeyedInput &input, const RecoveryKeyedRecord &record) {
    using Refusal = RecoveryKeyedReplayRefusal;
    try {
        InputBudget budget;
        charge_keyed_input(budget, input);
        validate_keyed_input(input);
        if (!known(input.version)) {
            return Refusal::UnknownVersion;
        }
        if (const auto refusal = admit(record)) {
            return stored_refusal<Refusal>(*refusal);
        }
        if (in_review(input)) {
            return Refusal::ReviewAlreadyPending;
        }
        auto replayed = replay_record(input, record);
        if (!replayed) {
            return Refusal::RecordMismatch;
        }
        return std::move(*replayed);
    } catch (const InputLimit &) {
        return Refusal::InputLimit;
    } catch (const std::invalid_argument &) {
        return Refusal::InvalidInput;
    }
}

std::variant<RecoveryReviewWait, RecoveryKeyedWaitRefusal>
observe_keyed_recovery_review_wait(const RecoveryKeyedInput &input,
                                   const RecoveryKeyedRecord &record,
                                   const RecoveryKeyedReviewSnapshot &snapshot) {
    using Refusal = RecoveryKeyedWaitRefusal;
    try {
        InputBudget budget;
        charge_keyed_input(budget, input);
        charge(budget, snapshot.review);
        charge_record_ref(budget, snapshot.record);
        validate_keyed_input(input);
        validate(snapshot.review);
        require(!snapshot.record.record_ref.empty());
        if (!known(input.version) || !known(snapshot.record.version)) {
            return Refusal::UnknownVersion;
        }
        if (const auto refusal = admit(record)) {
            return stored_refusal<Refusal>(*refusal);
        }
        if (in_review(input)) {
            return Refusal::ReviewAlreadyPending;
        }
        if (!replay_record(input, record)) {
            return Refusal::RecordMismatch;
        }
        const auto &basis = input.original.basis;
        if (snapshot.record != record.ref || snapshot.review.timer_lineage != basis.timer_lineage ||
            snapshot.review.facts_bundle_ref != basis.facts_bundle_ref) {
            return Refusal::RecordMismatch;
        }
        auto observed = observe_validated_wait(snapshot.review);
        if (auto *held = std::get_if<RecoveryReviewWait>(&observed)) {
            return std::move(*held);
        }
        // A validated snapshot's only legacy wait refusal.
        return Refusal::NoReviewPending;
    } catch (const InputLimit &) {
        return Refusal::InputLimit;
    } catch (const std::invalid_argument &) {
        return Refusal::InvalidInput;
    }
}

std::variant<RecoveryKeyedReviewResolution, RecoveryKeyedReviewRefusal, RecoveryCorrectionRefusal>
resolve_keyed_recovery_review(const RecoveryKeyedInput &input, const RecoveryKeyedRecord &record,
                              const RecoveryKeyedReviewSnapshot &snapshot,
                              const RecoveryKeyedReviewCommand &command,
                              const RecoveryKeyedReviewAccess &access) {
    using Refusal = RecoveryKeyedReviewRefusal;
    try {
        // Every caller input other than the stored record: bounds, validation, versions.
        const auto *authorization = std::get_if<RecoveryKeyedReviewAuthorization>(&access);
        InputBudget budget;
        charge_keyed_input(budget, input);
        charge(budget, snapshot.review);
        charge_record_ref(budget, snapshot.record);
        charge(budget, command.command);
        charge_record_ref(budget, command.expected_record);
        budget.bytes(1); // access variant tag
        if (authorization) {
            charge(budget, authorization->authorization);
            charge_record_ref(budget, authorization->record);
        } else {
            budget.bytes(1);
        }
        validate_keyed_input(input);
        validate(snapshot.review);
        validate(command.command);
        if (authorization) {
            validate(authorization->authorization);
        } else {
            const auto *refusal = std::get_if<RecoveryReviewAccessRefusal>(&access);
            require(refusal != nullptr);
            validate(*refusal);
        }
        require(!snapshot.record.record_ref.empty() &&
                !command.expected_record.record_ref.empty() &&
                (!authorization || !authorization->record.record_ref.empty()));
        if (!known(input.version) || !known(snapshot.record.version) ||
            !known(command.expected_record.version) ||
            (authorization && !known(authorization->record.version))) {
            return Refusal::UnknownVersion;
        }

        // Access, before anything derived from the stored record.
        if (!authorization) {
            return std::get<RecoveryReviewAccessRefusal>(access) ==
                           RecoveryReviewAccessRefusal::Denied
                       ? Refusal::AccessDenied
                       : Refusal::AccessUnknown;
        }
        if (const auto refusal = admit(record)) {
            return stored_refusal<Refusal>(*refusal);
        }

        // The record bindings, then the legacy binding, Review and replay checks.
        if (snapshot.record != record.ref) {
            return Refusal::RecordMismatch;
        }
        if (command.expected_record != record.ref || authorization->record != record.ref) {
            return Refusal::StaleReview;
        }
        const auto &granted = authorization->authorization;
        if (stale_review(input.original, snapshot.review, command.command, granted)) {
            return Refusal::StaleReview;
        }
        if (!snapshot.review.pause.reasons.contains(PauseReason::RecoveryReview)) {
            return Refusal::NoReviewPending;
        }
        auto replayed = replay_record(input, record);
        if (!replayed) {
            return Refusal::RecordMismatch;
        }

        // The legacy rules, against the record's admitted v1 result only.
        auto result =
            resolve_with_preview(input.original, snapshot.review, command.command, granted,
                                 std::move(replayed->preview), replayed->admitted_choices);
        if (auto *resolution = std::get_if<RecoveryReviewResolution>(&result)) {
            return RecoveryKeyedReviewResolution{std::move(*resolution), record.ref};
        }
        if (const auto *correction = std::get_if<RecoveryCorrectionRefusal>(&result)) {
            return *correction;
        }
        return keyed_refusal(std::get<RecoveryReviewRefusal>(result));
    } catch (const InputLimit &) {
        return Refusal::InputLimit;
    } catch (const std::invalid_argument &) {
        return Refusal::InvalidInput;
    }
}
} // namespace subathon::core
