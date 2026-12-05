// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// CORE-009 keyed v1 test fixture (#1133), shared by the T2a preview tests and the T2b
// replay, wait and resolve tests. Test-only: synthetic inputs from the frozen oracle
// (examples-b9d7e177.md, section B), whole-value comparison helpers, the shared refusal
// mapping and the caller-input fault table. Nothing here calls a keyed function.
#include <gtest/gtest.h>
#include <subathon/core/downtime_recovery_keyed.hpp>

#include <chrono>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace keyed_fixture {
using namespace subathon::core;
using Choice = RecoveryOfflineChoice;
using Keyed = RecoveryKeyedUnavailable;
using Policy = DowntimePolicy;
using std::nullopt;

inline constexpr std::int64_t t0 = 1'767'225'600'000; // 2026-01-01T00:00:00.000Z = offset 0
inline constexpr std::int64_t day = 86'400'000;
inline const std::string long_ref(recovery_max_reference_bytes + 1, 'x');
inline const std::vector<Policy> policies{Policy::Freeze, Policy::CountElapsed, Policy::Review};
// No declaration, then each valid declared reason (R1133T2a-12, -15, -16).
inline const std::vector<std::optional<RecoveryKeyedUnavailable>> declared_states{
    std::nullopt, RecoveryKeyedUnavailable::MultiEpoch, RecoveryKeyedUnavailable::Source,
    RecoveryKeyedUnavailable::DeliveryCoverage, RecoveryKeyedUnavailable::UnresolvedFrontier};

inline RecoveryUtcInstant at(std::int64_t offset) { return {t0 + offset}; }
inline ScheduleOccurrenceId key(std::int64_t local, ScheduleFoldRun run = ScheduleFoldRun::First) {
    return {ScheduleLocalTime{std::chrono::milliseconds{t0 + local}}, run};
}
inline TimerState main_at(std::int64_t main) {
    return {TimerLifecycle::Active, CountdownPhase::Main, main, 3'000, false};
}

// Fixture F: Active Main 3,500 / Fresh Grace 3,000, checkpoint 0, restart 8,500, schedule
// S daily at 00:00:02 for 4,000 ms in UTC, CountElapsed, deadline disabled, refs D and E,
// retained keys 0, frontier 0.
struct Fixture {
    TimerState timer = main_at(3'500);
    TimerConfig config{TimerEndMode::Grace, 3'000, GraceReuse::Fresh, nullopt};
    Policy policy = Policy::CountElapsed;
    PauseState pause{};
    std::int64_t restart = 8'500;
    bool restart_utc = true, gap = true;
    std::optional<RecoveryScheduleUnavailable> legacy_unavailable;
    std::vector<RecoveryRecurringPause> schedules;
    std::vector<std::vector<ScheduleOccurrenceId>> delivered;
    std::vector<RecoveryRetainedPause> retained;
    RecoveryKeyedDeliveryBasis delivery{"D", "E", 0, at(0), nullopt};
    std::uint32_t version = recovery_keyed_version_v1;
    ScheduleZoneRules zone{t0 - 10 * day, t0 + 400'000'000'000, 0, {}};

    Fixture() { add("S", 2'000, 4'000); }
    void add(std::string ref, std::int64_t local, std::int64_t duration,
             std::vector<ScheduleOccurrenceId> ids = {}) {
        schedules.push_back({std::move(ref),
                             {.local_time = std::chrono::milliseconds{local}},
                             std::chrono::milliseconds{duration},
                             {}});
        delivered.push_back(std::move(ids));
    }
    // The returned input's spans point into this fixture, which must outlive it.
    RecoveryKeyedInput input() {
        for (std::size_t i = 0; i < schedules.size(); ++i)
            schedules[i].delivered = delivered[i];
        RecoveryGapClock clock = RecoveryGapUnavailable::Unknown;
        if (gap)
            clock = RecoveryContinuousGap{"gap", at(0), at(restart)};
        RecoveryScheduleFacts facts =
            RecoveryScheduleCoverage{"facts", "deliveries", zone, schedules, retained};
        if (legacy_unavailable)
            facts = *legacy_unavailable;
        return {version,
                {{"L", "C", "R", "F"},
                 policy,
                 timer,
                 config,
                 pause,
                 {"o-checkpoint", at(0)},
                 {"o-restart",
                  restart_utc ? std::optional{at(restart)} : std::optional<RecoveryUtcInstant>{}},
                 clock,
                 facts},
                delivery};
    }
};

// K02: restart 4,000 inside S's window, with the given retained key count.
inline Fixture k02(std::size_t retained_keys) {
    Fixture f;
    f.restart = 4'000;
    f.delivery.retained_delivery_keys = retained_keys;
    return f;
}
// K05: one schedule with a 4,096-byte ref, daily 00:00:01 for 1,000 ms, Freeze, gap
// Unknown; restart on the start of day `last_day`, so last_day + 1 rows are selected.
inline Fixture k05(std::int64_t last_day) {
    Fixture f;
    f.schedules.clear();
    f.delivered.clear();
    f.add(std::string(recovery_max_reference_bytes, 'k'), 1'000, 1'000);
    f.policy = Policy::Freeze;
    f.gap = false;
    f.restart = last_day * day + 1'000;
    return f;
}

inline DowntimeRecoveryPreview legacy_of(const DowntimeRecoveryInput &input) {
    auto result = preview_downtime_recovery(input);
    if (auto *preview = std::get_if<DowntimeRecoveryPreview>(&result))
        return std::move(*preview);
    ADD_FAILURE() << "legacy preview refused";
    return {};
}
inline const RecoveryKeyedClosure *closure_of(const RecoveryKeyedPreview &preview) {
    return std::get_if<RecoveryKeyedClosure>(&preview.keyed);
}

inline void expect_timer(const TimerState &actual, const TimerState &expected) {
    EXPECT_EQ(actual.lifecycle, expected.lifecycle);
    EXPECT_EQ(actual.phase, expected.phase);
    EXPECT_EQ(actual.main_remaining_ms, expected.main_remaining_ms);
    EXPECT_EQ(actual.grace_remaining_ms, expected.grace_remaining_ms);
    EXPECT_EQ(actual.awaiting_confirmation, expected.awaiting_confirmation);
}
inline void expect_pause(const PauseState &actual, const PauseState &expected) {
    EXPECT_EQ(actual.reasons, expected.reasons);
    EXPECT_EQ(actual.stream_offline_pending_ms, expected.stream_offline_pending_ms);
    EXPECT_EQ(actual.client_disconnect_pending_ms, expected.client_disconnect_pending_ms);
    EXPECT_EQ(actual.stream_unknown_pending_ms, expected.stream_unknown_pending_ms);
    EXPECT_EQ(actual.stream_unknown_notice, expected.stream_unknown_notice);
}
inline void expect_proposal(const RecoveryTimerProposal &actual,
                            const RecoveryTimerProposal &expected) {
    expect_timer(actual.timer, expected.timer);
    expect_pause(actual.pause, expected.pause);
    ASSERT_EQ(actual.transitions.size(), expected.transitions.size());
    for (std::size_t i = 0; i < expected.transitions.size(); ++i) {
        EXPECT_EQ(actual.transitions[i].transition, expected.transitions[i].transition);
        EXPECT_EQ(actual.transitions[i].utc, expected.transitions[i].utc);
        EXPECT_EQ(actual.transitions[i].basis, expected.transitions[i].basis);
    }
    ASSERT_EQ(actual.progression.size(), expected.progression.size());
    for (std::size_t i = 0; i < expected.progression.size(); ++i) {
        EXPECT_EQ(actual.progression[i].from, expected.progression[i].from);
        EXPECT_EQ(actual.progression[i].elapsed_ms, expected.progression[i].elapsed_ms);
    }
}
inline void expect_optional(const std::optional<RecoveryTimerProposal> &actual,
                            const std::optional<RecoveryTimerProposal> &expected) {
    ASSERT_EQ(actual.has_value(), expected.has_value());
    if (expected)
        expect_proposal(*actual, *expected);
}
// The whole legacy preview: basis, tags and every proposal field.
inline void expect_legacy(const DowntimeRecoveryPreview &actual,
                          const DowntimeRecoveryPreview &expected) {
    EXPECT_EQ(actual.basis.timer_lineage, expected.basis.timer_lineage);
    EXPECT_EQ(actual.basis.checkpoint_ref, expected.basis.checkpoint_ref);
    EXPECT_EQ(actual.basis.configuration_revision, expected.basis.configuration_revision);
    EXPECT_EQ(actual.basis.facts_bundle_ref, expected.basis.facts_bundle_ref);
    EXPECT_EQ(actual.policy, expected.policy);
    EXPECT_EQ(actual.deadline_at_restart, expected.deadline_at_restart);
    EXPECT_EQ(actual.gap_unavailable, expected.gap_unavailable);
    EXPECT_EQ(actual.schedule_unavailable, expected.schedule_unavailable);
    expect_proposal(actual.freeze, expected.freeze);
    expect_optional(actual.count_elapsed, expected.count_elapsed);
    expect_optional(actual.review_hold, expected.review_hold);
}
// A row as offsets from t0; an expected stop is an absolute instant.
inline RecoveryKeyedRow row(std::string ref, ScheduleOccurrenceId id, std::int64_t start,
                            std::int64_t end, std::optional<RecoveryUtcInstant> stop = nullopt) {
    return {std::move(ref), id, {t0 + start, t0 + end}, stop};
}
inline void expect_rows(const std::vector<RecoveryKeyedRow> &actual,
                        const std::vector<RecoveryKeyedRow> &expected) {
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        SCOPED_TRACE(testing::Message() << "row " << i);
        EXPECT_EQ(actual[i].schedule_ref, expected[i].schedule_ref);
        EXPECT_EQ(actual[i].occurrence, expected[i].occurrence);
        EXPECT_EQ(actual[i].original.start_utc_ms, expected[i].original.start_utc_ms);
        EXPECT_EQ(actual[i].original.end_utc_ms, expected[i].original.end_utc_ms);
        EXPECT_EQ(actual[i].stopped_at, expected[i].stopped_at);
    }
}
inline void expect_merged(const std::vector<ScheduledPauseWindow> &actual,
                          const std::vector<ScheduledPauseWindow> &expected) {
    ASSERT_EQ(actual.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(actual[i].start_utc_ms, expected[i].start_utc_ms);
        EXPECT_EQ(actual[i].end_utc_ms, expected[i].end_utc_ms);
    }
}
inline ScheduledPauseWindow window(std::int64_t start, std::int64_t end) {
    return {t0 + start, t0 + end};
}
// Every ordered field and explicit tag of two keyed previews.
inline void expect_same(const RecoveryKeyedPreview &actual, const RecoveryKeyedPreview &expected) {
    EXPECT_EQ(actual.version, expected.version);
    EXPECT_EQ(actual.delivery_basis_ref, expected.delivery_basis_ref);
    EXPECT_EQ(actual.epoch_ref, expected.epoch_ref);
    expect_legacy(actual.preview, expected.preview);
    ASSERT_EQ(actual.keyed.index(), expected.keyed.index());
    if (const auto *closure = closure_of(expected)) {
        expect_rows(closure_of(actual)->retained, closure->retained);
        expect_rows(closure_of(actual)->selected, closure->selected);
        expect_merged(closure_of(actual)->merged, closure->merged);
    } else {
        EXPECT_EQ(std::get<RecoveryKeyedUnavailability>(actual.keyed),
                  std::get<RecoveryKeyedUnavailability>(expected.keyed));
    }
    EXPECT_EQ(actual.count_schedule_trace, expected.count_schedule_trace);
    EXPECT_EQ(actual.admitted_choices, expected.admitted_choices);
}
inline void expect_unavailable(const RecoveryKeyedPreview &preview, Keyed reason) {
    const auto *unavailable = std::get_if<RecoveryKeyedUnavailability>(&preview.keyed);
    ASSERT_NE(unavailable, nullptr);
    EXPECT_EQ(*unavailable, (RecoveryKeyedUnavailability{reason, at(0)}));
}

// One expected refusal name, mapped onto each keyed call's refusal enum (they share names).
enum class Want {
    InputLimit,
    InvalidInput,
    UnknownVersion,
    ReviewAlreadyPending,
    RecordMismatch,
    NoReviewPending,
    AccessDenied,
    AccessUnknown,
    StaleReview,
    ChoiceUnavailable,
    DeadlineUnknown,
    WaitObservationRequired,
    CorrectionUnavailable
};
#define KEYED_FIXTURE_WANT(name)                                                                   \
    if constexpr (requires { R::name; })                                                           \
        if (want == Want::name)                                                                    \
            return R::name;
template <typename R> R as(Want want) {
    KEYED_FIXTURE_WANT(InputLimit)
    KEYED_FIXTURE_WANT(InvalidInput)
    KEYED_FIXTURE_WANT(UnknownVersion)
    KEYED_FIXTURE_WANT(ReviewAlreadyPending)
    KEYED_FIXTURE_WANT(RecordMismatch)
    KEYED_FIXTURE_WANT(NoReviewPending)
    KEYED_FIXTURE_WANT(AccessDenied)
    KEYED_FIXTURE_WANT(AccessUnknown)
    KEYED_FIXTURE_WANT(StaleReview)
    KEYED_FIXTURE_WANT(ChoiceUnavailable)
    KEYED_FIXTURE_WANT(DeadlineUnknown)
    KEYED_FIXTURE_WANT(WaitObservationRequired)
    KEYED_FIXTURE_WANT(CorrectionUnavailable)
    ADD_FAILURE() << "refusal not in this call's enum";
    return R{};
}
#undef KEYED_FIXTURE_WANT
template <typename R, typename... A>
void expect_refused(const std::variant<A...> &result, Want want) {
    const auto *refusal = std::get_if<R>(&result);
    ASSERT_NE(refusal, nullptr) << "variant index " << result.index();
    EXPECT_EQ(*refusal, as<R>(want));
}

// `count` retained rows of 4,096-byte refs that end before the checkpoint, each 4,122
// input bytes at the legacy width (ref + 25 + stop tag 1), with matching retained keys.
inline void add_budget_rows(Fixture &f, std::int64_t count) {
    for (std::int64_t i = 1; i <= count; ++i)
        f.retained.push_back({std::string(recovery_max_reference_bytes, 'q'), key(-i * day),
                              window(-i * day, -i * day + 1'000), nullopt});
    f.delivery.retained_delivery_keys = static_cast<std::size_t>(count);
}

// A fault changes exactly one caller input (a fixture rebuild changes one fact).
struct InputCase {
    const char *name;
    std::function<void(Fixture &, RecoveryKeyedInput &)> fault;
    Want want;
};
// One expired retained row (or several) added with a matching retained-key count.
inline void add_retained(Fixture &f, RecoveryKeyedInput &in,
                         std::vector<RecoveryRetainedPause> rows, std::size_t keys) {
    f.retained.insert(f.retained.end(), rows.begin(), rows.end());
    f.delivery.retained_delivery_keys = keys;
    in = f.input();
}
inline RecoveryRetainedPause expired(std::string ref, std::int64_t start, std::int64_t end,
                                     std::optional<RecoveryUtcInstant> stop = nullopt) {
    return {std::move(ref), key(start), window(start, end), stop};
}
inline RecoveryScheduleCoverage &coverage(RecoveryKeyedInput &in) {
    return std::get<RecoveryScheduleCoverage>(in.original.schedule);
}
inline RecoveryContinuousGap &gap_of(RecoveryKeyedInput &in) {
    return std::get<RecoveryContinuousGap>(in.original.gap);
}

// Inherited legacy bounds and validation that header l.35-37 and l.177-193 keep: the
// legacy InputBudget charges and validate(...) in core/src/downtime_recovery.cpp. Each
// case changes one field of the original input; K10 checks the reviewed legacy preview
// refuses the same original input with the same refusal.
#define KEYED_LEGACY(name, want, ...)                                                              \
    InputCase {                                                                                    \
        name,                                                                                      \
            [](Fixture &f, RecoveryKeyedInput &in) {                                               \
                (void)f;                                                                           \
                auto &o = in.original;                                                             \
                (void)o;                                                                           \
                __VA_ARGS__;                                                                       \
            },                                                                                     \
            Want::want                                                                             \
    }
inline std::vector<InputCase> legacy_faults() {
    // 65 strictly increasing transitions inside coverage at offset 0: only the count fails.
    static const auto sixty_five = [] {
        std::vector<ScheduleZoneTransition> rows;
        for (std::int64_t i = 1; i <= 65; ++i)
            rows.push_back({t0 - 10 * day + i, 0});
        return rows;
    }();
    static const std::vector<ScheduleZoneTransition> at_start{{t0 - 10 * day, 0}};
    static const std::vector<ScheduleZoneTransition> after_end{{t0 + 400'000'000'001, 0}};
    static const std::vector<ScheduleZoneTransition> wide_offset{{t0, 86'401}};
    // Local intervals [S, S+3h), [S+2h, S+2h30m) and [S+1h30m, ...): S+2h is covered
    // three times (validate_zone's at-most-two rule).
    static const std::vector<ScheduleZoneTransition> triple{{t0 - 10 * day + 10'800'000, -3'600},
                                                            {t0 - 10 * day + 12'600'000, -7'200}};
    return {
        // Per-reference limit (charge: references) and the entry ceiling (charge: entries).
        KEYED_LEGACY("checkpoint_ref over the limit", InputLimit,
                     o.basis.checkpoint_ref = long_ref),
            KEYED_LEGACY("configuration_revision over the limit", InputLimit,
                         o.basis.configuration_revision = long_ref),
            KEYED_LEGACY("facts_bundle_ref over the limit", InputLimit,
                         o.basis.facts_bundle_ref = long_ref),
            KEYED_LEGACY("checkpoint observation ref over the limit", InputLimit,
                         o.checkpoint.observation_ref = long_ref),
            KEYED_LEGACY("restart observation ref over the limit", InputLimit,
                         o.restart.observation_ref = long_ref),
            KEYED_LEGACY("gap evidence ref over the limit", InputLimit,
                         gap_of(in).evidence_ref = long_ref),
            KEYED_LEGACY("coverage facts_ref over the limit", InputLimit,
                         coverage(in).facts_ref = long_ref),
            KEYED_LEGACY("coverage delivery_revision over the limit", InputLimit,
                         coverage(in).delivery_revision = long_ref),
            KEYED_LEGACY("schedule ref over the limit", InputLimit,
                         f.schedules[0].schedule_ref = long_ref;
                         in = f.input()),
            KEYED_LEGACY("retained ref over the limit", InputLimit,
                         add_retained(f, in, {expired(long_ref, -day, 1'000 - day)}, 1)),
            // validate(DowntimeRecoveryInput): basis, policy and valid_timer.
            KEYED_LEGACY("empty checkpoint_ref", InvalidInput, o.basis.checkpoint_ref.clear()),
            KEYED_LEGACY("empty configuration_revision", InvalidInput,
                         o.basis.configuration_revision.clear()),
            KEYED_LEGACY("empty facts_bundle_ref", InvalidInput, o.basis.facts_bundle_ref.clear()),
            KEYED_LEGACY("unnamed policy", InvalidInput, o.policy = static_cast<Policy>(99)),
            KEYED_LEGACY("unnamed lifecycle", InvalidInput,
                         o.timer.lifecycle = static_cast<TimerLifecycle>(99)),
            KEYED_LEGACY("unnamed phase", InvalidInput, o.timer.main_remaining_ms = 0;
                         o.timer.phase =
                             static_cast<CountdownPhase>(99)), // Main 0: Grace clause holds
            KEYED_LEGACY("unnamed end mode", InvalidInput,
                         o.config.end_mode = static_cast<TimerEndMode>(99)),
            KEYED_LEGACY("unnamed grace reuse", InvalidInput,
                         o.config.grace_reuse = static_cast<GraceReuse>(99)),
            KEYED_LEGACY("negative Main", InvalidInput, o.timer.main_remaining_ms = -1),
            KEYED_LEGACY("negative Grace", InvalidInput, o.timer.grace_remaining_ms = -1),
            KEYED_LEGACY("negative grace duration", InvalidInput, o.config.grace_duration_ms = -1),
            KEYED_LEGACY("Grace phase with Main left", InvalidInput,
                         o.timer.phase = CountdownPhase::Grace),
            KEYED_LEGACY("confirmation wait with Main left", InvalidInput,
                         o.timer.awaiting_confirmation = true),
            // validate_pause.
            KEYED_LEGACY("unnamed pause reason", InvalidInput,
                         o.pause.reasons = {static_cast<PauseReason>(99)}),
            KEYED_LEGACY("StreamOffline with own pending", InvalidInput,
                         o.pause = {.reasons = {PauseReason::StreamOffline},
                                    .stream_offline_pending_ms = 5}),
            KEYED_LEGACY("negative pending", InvalidInput,
                         o.pause = {.client_disconnect_pending_ms = -1}),
            // validate_pending per field (pause_policy.cpp l.7-12, R1133T2c-3).
            KEYED_LEGACY("negative StreamOffline pending", InvalidInput,
                         o.pause = {.stream_offline_pending_ms = -1}),
            KEYED_LEGACY(
                "negative StreamStatusUnknown pending", InvalidInput,
                o.pause = {.stream_unknown_pending_ms = -1, .stream_unknown_notice = true}),
            KEYED_LEGACY("client pending while DesignatedClientDisconnected is active",
                         InvalidInput,
                         o.pause = {.reasons = {PauseReason::DesignatedClientDisconnected},
                                    .client_disconnect_pending_ms = 5}),
            KEYED_LEGACY("Unknown pending while StreamStatusUnknown is active", InvalidInput,
                         o.pause = {.reasons = {PauseReason::StreamStatusUnknown},
                                    .stream_unknown_pending_ms = 5,
                                    .stream_unknown_notice = true}),
            KEYED_LEGACY("Unknown pending without notice", InvalidInput,
                         o.pause = {.stream_unknown_pending_ms = 1}),
            // validate_clock.
            KEYED_LEGACY("empty checkpoint observation ref", InvalidInput,
                         o.checkpoint.observation_ref.clear()),
            KEYED_LEGACY("empty gap evidence ref", InvalidInput, gap_of(in).evidence_ref.clear()),
            KEYED_LEGACY("gap endpoint not the restart observation", InvalidInput,
                         gap_of(in).restart = at(8'499)),
            // V1133T2c-1: checkpoint INT64_MAX, restart INT64_MIN, endpoints matching, schedule
            // facts unavailable. Unsigned distance() is 2^63 - (2^63 - 1) = 1, so only the gap
            // ordering (l.222) fails, not the span bound (l.223-224) or l.291.
            KEYED_LEGACY("restart before checkpoint", InvalidInput,
                         f.legacy_unavailable = RecoveryScheduleUnavailable::Coverage;
                         in = f.input();
                         in.original.checkpoint.utc = gap_of(in).checkpoint =
                             RecoveryUtcInstant{std::numeric_limits<std::int64_t>::max()};
                         in.original.restart.utc = gap_of(in).restart =
                             RecoveryUtcInstant{std::numeric_limits<std::int64_t>::min()}),
            // R1133T2c-2 (a): validate_schedule's own ordering, with no gap asserted.
            KEYED_LEGACY("coverage restart UTC before checkpoint UTC", InvalidInput, f.gap = false;
                         f.restart = -1; in = f.input()),
            KEYED_LEGACY("gap beyond the signed range", InvalidInput,
                         o.checkpoint.utc =
                             gap_of(in).checkpoint = {std::numeric_limits<std::int64_t>::min()}),
            KEYED_LEGACY("unnamed gap reason", InvalidInput,
                         o.gap = static_cast<RecoveryGapUnavailable>(99)),
            // validate_schedule, validate_zone.
            KEYED_LEGACY("unnamed schedule reason", InvalidInput,
                         o.schedule = static_cast<RecoveryScheduleUnavailable>(99)),
            KEYED_LEGACY("coverage without restart UTC", InvalidInput,
                         f.restart_utc = f.gap = false;
                         in = f.input()),
            KEYED_LEGACY("empty coverage facts_ref", InvalidInput, coverage(in).facts_ref.clear()),
            KEYED_LEGACY("empty delivery_revision", InvalidInput,
                         coverage(in).delivery_revision.clear()),
            KEYED_LEGACY("zone coverage ends before it starts", InvalidInput,
                         coverage(in).zone->coverage_end_utc_ms = t0 - 11 * day),
            KEYED_LEGACY("zone offset beyond 24 hours", InvalidInput,
                         coverage(in).zone->offset_at_start_seconds = 86'401),
            KEYED_LEGACY("65 zone transitions", InvalidInput,
                         coverage(in).zone->transitions = sixty_five),
            KEYED_LEGACY("zone transition at coverage start", InvalidInput,
                         coverage(in).zone->transitions = at_start),
            KEYED_LEGACY("empty schedule ref", InvalidInput, f.schedules[0].schedule_ref.clear();
                         in = f.input()),
            KEYED_LEGACY("zero duration", InvalidInput,
                         f.schedules[0].duration = std::chrono::milliseconds{0};
                         in = f.input()),
            KEYED_LEGACY("local time at 24 hours", InvalidInput,
                         f.schedules[0].recurrence.local_time = std::chrono::milliseconds{day};
                         in = f.input()),
            KEYED_LEGACY("unnamed gap policy", InvalidInput,
                         f.schedules[0].recurrence.gap_policy = static_cast<ScheduleGapPolicy>(99);
                         in = f.input()),
            KEYED_LEGACY("unnamed fold policy", InvalidInput,
                         f.schedules[0].recurrence.fold_policy =
                             static_cast<ScheduleFoldPolicy>(99);
                         in = f.input()),
            KEYED_LEGACY("duplicate schedule ref", InvalidInput, f.add("S", 43'200'000, 1'000);
                         in = f.input()),
            KEYED_LEGACY("duplicate delivered key", InvalidInput,
                         f.delivered[0] = {key(2'000 - day), key(2'000 - day)};
                         f.delivery.retained_delivery_keys = 1; in = f.input()),
            KEYED_LEGACY("empty retained ref", InvalidInput,
                         add_retained(f, in, {expired("", -day, 1'000 - day)}, 1)),
            // The window is open at the checkpoint, so the Schedule pause keeps l.327-328 true.
            KEYED_LEGACY("retained start after checkpoint", InvalidInput,
                         f.pause = {.reasons = {PauseReason::Schedule}};
                         add_retained(f, in, {expired("U", 1'000, 2'000)}, 1)),
            KEYED_LEGACY("retained empty window", InvalidInput,
                         add_retained(f, in, {expired("U", -day, -day)}, 1)),
            KEYED_LEGACY(
                "retained stop after its window", InvalidInput,
                add_retained(f, in, {expired("U", -day, 1'000 - day, at(2'000 - day))}, 1)),
            KEYED_LEGACY(
                "duplicate retained key", InvalidInput,
                add_retained(
                    f, in, {expired("U", -day, 1'000 - day), expired("U", -day, 2'000 - day)}, 1)),
            KEYED_LEGACY("retained key of a configured schedule not delivered", InvalidInput,
                         add_retained(f, in, {expired("S", 2'000 - day, 6'000 - day)}, 1)),
            KEYED_LEGACY("Schedule pause without an open retained window", InvalidInput,
                         o.pause = {.reasons = {PauseReason::Schedule}}),
            // Completing the sweep of the same legacy checks (t2c-refusal-sweep.md).
            KEYED_LEGACY("zone transition after coverage end", InvalidInput,
                         coverage(in).zone->transitions = after_end),
            KEYED_LEGACY("zone transition offset beyond 24 hours", InvalidInput,
                         coverage(in).zone->transitions = wide_offset),
            KEYED_LEGACY("zone local time covered three times", InvalidInput,
                         coverage(in).zone->transitions = triple),
            KEYED_LEGACY("Ready timer in Grace phase", InvalidInput,
                         o.timer = {TimerLifecycle::Ready, CountdownPhase::Grace, 0, 3'000, false}),
            KEYED_LEGACY("gap endpoint not the checkpoint observation", InvalidInput,
                         gap_of(in).checkpoint = at(1)),
            KEYED_LEGACY("coverage without checkpoint UTC", InvalidInput, o.checkpoint.utc.reset();
                         o.gap = RecoveryGapUnavailable::Unknown),
            KEYED_LEGACY("negative local time", InvalidInput,
                         f.schedules[0].recurrence.local_time = std::chrono::milliseconds{-1};
                         in = f.input()),
            KEYED_LEGACY("retained stop before its window", InvalidInput,
                         add_retained(f, in, {expired("U", -day, 1'000 - day, at(-day - 1))}, 1)),
            KEYED_LEGACY("open retained window without the Schedule pause", InvalidInput,
                         add_retained(f, in, {expired("U", -1'000, 2'000)}, 1)),
            KEYED_LEGACY("unnamed fold run in a retained key", InvalidInput, // R1133T2c-2 (b)
                         add_retained(f, in,
                                      {{"U", key(-day, static_cast<ScheduleFoldRun>(99)),
                                        window(-day, 1'000 - day), nullopt}},
                                      1)),
            KEYED_LEGACY("unnamed fold run in a delivered key", InvalidInput,
                         f.delivered[0] = {key(2'000 - day, static_cast<ScheduleFoldRun>(99))};
                         f.delivery.retained_delivery_keys = 1; in = f.input()),
    };
}
#undef KEYED_LEGACY

// Caller inputs other than the stored record: header l.35-41 (bounds), l.94-95 (key
// count), l.67-68 and l.100-101 (declared reasons), l.177-178 (version), l.224-225.
inline std::vector<InputCase> input_faults() {
    std::vector<InputCase> cases{
        {"timer_lineage over the reference limit",
         [](Fixture &, RecoveryKeyedInput &in) { in.original.basis.timer_lineage = long_ref; },
         Want::InputLimit},
        {"epoch_ref over the reference limit",
         [](Fixture &, RecoveryKeyedInput &in) { in.delivery.epoch_ref = long_ref; },
         Want::InputLimit},
        {"delivery_basis_ref over the reference limit",
         [](Fixture &, RecoveryKeyedInput &in) { in.delivery.delivery_basis_ref = long_ref; },
         Want::InputLimit},
        {"129 schedules",
         [](Fixture &f, RecoveryKeyedInput &in) {
             for (int i = 0; i < 128; ++i)
                 f.add("S" + std::to_string(1'000 + i), 43'200'000, 1'000);
             in = f.input();
         },
         Want::InputLimit},
        {"combined input over 8 MiB: 2,100 retained rows of 4,096-byte refs",
         [](Fixture &f, RecoveryKeyedInput &in) {
             add_budget_rows(f, 2'100);
             in = f.input();
         },
         Want::InputLimit},
        // R1133T2a-1, l.35-41: the combined budget also charges the keyed fields. Legacy F is
        // 161 (refs 4, fixed 22, config 11, pause 4, observations 21 + 18, gap 19, coverage
        // refs 15, zone 21, S 26); 2,035 rows of 4,122 make 8,388,431. Keyed fields add
        // 4 + 1 + |epoch_ref| + 8 + 9 + 1: 154 bytes reach exactly 8,388,608, 155 exceed it.
        {"combined input over 8 MiB only through keyed fields: epoch_ref of 155 bytes",
         [](Fixture &f, RecoveryKeyedInput &in) {
             add_budget_rows(f, 2'035);
             f.delivery.epoch_ref.assign(155, 'e');
             in = f.input();
         },
         Want::InputLimit},
        // V1133T2a-2: the legacy entry ceiling also counts retained rows (charge: entries):
        // one schedule plus 16,384 short, distinct, expired rows is 16,385 entries in about
        // 442 KB, with a matching retained-key count.
        {"16,384 retained entries beside one schedule",
         [](Fixture &f, RecoveryKeyedInput &in) {
             for (std::int64_t i = 1; i <= 16'384; ++i)
                 f.retained.push_back(
                     {"q", key(-i * day), window(-i * day, 1'000 - i * day), nullopt});
             f.delivery.retained_delivery_keys = 16'384;
             in = f.input();
         },
         Want::InputLimit},
        // V1133T2a-2: legacy validate_clock requires a restart observation reference (l.181).
        {"empty restart observation ref",
         [](Fixture &, RecoveryKeyedInput &in) { in.original.restart.observation_ref.clear(); },
         Want::InvalidInput},
        // R1133T2a-15, l.39-40: no frontier (1 byte); keyed 4+1+epoch+8+1+(1, or 2 declared), so
        // 8,388,431 + 15 + 163 (or 16 + 162 declared) = 8,388,609; one byte less fits (K10).
        {"absent frontier, combined input one byte over",
         [](Fixture &f, RecoveryKeyedInput &in) {
             add_budget_rows(f, 2'035);
             f.delivery.last_proved_frontier.reset();
             f.delivery.epoch_ref.assign(f.delivery.declared_unavailable ? 162 : 163, 'e');
             in = f.input();
         },
         Want::InputLimit},
        {"16,385 delivered entries",
         [](Fixture &f, RecoveryKeyedInput &in) {
             for (std::int64_t i = 1; i <= 16'385; ++i)
                 f.delivered[0].push_back(key(2'000 - i * day));
             f.delivery.retained_delivery_keys = 16'385;
             in = f.input();
         },
         Want::InputLimit},
        {"empty timer_lineage",
         [](Fixture &, RecoveryKeyedInput &in) { in.original.basis.timer_lineage.clear(); },
         Want::InvalidInput},
        // R1133I9-4 (1133.40, C1133-8): empty keyed references are caller InvalidInput.
        {"empty delivery_basis_ref",
         [](Fixture &, RecoveryKeyedInput &in) { in.delivery.delivery_basis_ref.clear(); },
         Want::InvalidInput},
        {"empty epoch_ref",
         [](Fixture &, RecoveryKeyedInput &in) { in.delivery.epoch_ref.clear(); },
         Want::InvalidInput},
        {"retained keys below distinct input keys",
         [](Fixture &f, RecoveryKeyedInput &in) {
             f.delivered[0] = {key(2'000 - day)};
             in = f.input();
         },
         Want::InvalidInput},
        {"input version 0", [](Fixture &, RecoveryKeyedInput &in) { in.version = 0; },
         Want::UnknownVersion},
        {"input version 2", [](Fixture &, RecoveryKeyedInput &in) { in.version = 2; },
         Want::UnknownVersion},
        {"original pause already in RecoveryReview",
         [](Fixture &, RecoveryKeyedInput &in) {
             in.original.pause.reasons = {PauseReason::RecoveryReview};
         },
         Want::ReviewAlreadyPending}};
    // K10 (a): only the four caller-owned reasons may be declared (l.67-68, l.100-101).
    for (const auto &[reason, name] :
         {std::pair{Keyed::Coverage, "declared Coverage"},
          std::pair{Keyed::MissingUtc, "declared MissingUtc"},
          std::pair{Keyed::ReconstructionLimit, "declared ReconstructionLimit"},
          std::pair{static_cast<Keyed>(99), "declared unnamed 99"}})
        cases.push_back({name,
                         [reason](Fixture &, RecoveryKeyedInput &in) {
                             in.delivery.declared_unavailable = reason;
                         },
                         Want::InvalidInput});
    // V1133T2a-1, l.38-40: a present declaration charges tag 1 + enum 1, absent only 1. The
    // exact 8,388,608 fixture (2,035 rows, 154-byte epoch_ref) plus only a valid declaration
    // is 8,388,609 for every caller-owned reason.
    for (const auto &[reason, name] :
         {std::pair{Keyed::MultiEpoch, "exact budget + declared MultiEpoch"},
          std::pair{Keyed::Source, "exact budget + declared Source"},
          std::pair{Keyed::DeliveryCoverage, "exact budget + declared DeliveryCoverage"},
          std::pair{Keyed::UnresolvedFrontier, "exact budget + declared UnresolvedFrontier"}})
        cases.push_back({name,
                         [reason](Fixture &f, RecoveryKeyedInput &in) {
                             add_budget_rows(f, 2'035);
                             f.delivery.epoch_ref.assign(154, 'e');
                             f.delivery.declared_unavailable = reason;
                             in = f.input();
                         },
                         Want::InputLimit});
    // T2c (advisor 1133.8): the remaining inherited legacy bounds and validation.
    const auto legacy = legacy_faults();
    cases.insert(cases.end(), legacy.begin(), legacy.end());
    return cases;
}
} // namespace keyed_fixture
