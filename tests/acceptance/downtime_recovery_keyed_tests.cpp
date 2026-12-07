// SPDX-License-Identifier: GPL-3.0-or-later
// CORE-009 T2a: keyed downtime preview v1 (#1133). One test per frozen oracle row K01-K15
// (examples-b9d7e177.md), K16 for r3 l.160 (R1133C-8), and the preview refusal sweep (K10,
// every policy). Expected values come from the oracle, r3 and the reviewed legacy CORE-006
// preview, never from the keyed preview under test.
#include "downtime_recovery_keyed_fixture.hpp"

#include <string_view>
#include <tuple>

namespace {
using namespace keyed_fixture;

RecoveryKeyedPreview preview_of(const RecoveryKeyedInput &input) {
    auto result = preview_keyed_downtime_recovery(input);
    if (auto *preview = std::get_if<RecoveryKeyedPreview>(&result))
        return std::move(*preview);
    ADD_FAILURE() << "keyed preview refused, variant index " << result.index();
    return {};
}
void refuses_preview(const RecoveryKeyedInput &input, Want want) {
    expect_refused<RecoveryKeyedPreviewRefusal>(preview_keyed_downtime_recovery(input), want);
}
const RecoveryKeyedRow s_row = row("S", key(2'000), 2'000, 6'000);

TEST(DowntimeRecoveryKeyed, K01ClosureMergedPreviewAndCountTrace) {
    Fixture f;
    const auto input = f.input();
    const auto p = preview_of(input);
    EXPECT_EQ(p.version, recovery_keyed_version_v1);
    EXPECT_EQ(p.delivery_basis_ref, "D");
    EXPECT_EQ(p.epoch_ref, "E");
    const auto *c = closure_of(p);
    ASSERT_NE(c, nullptr);
    expect_rows(c->retained, {});
    expect_rows(c->selected, {s_row});
    expect_merged(c->merged, {window(2'000, 6'000)});
    ASSERT_TRUE(p.preview.count_elapsed);
    const auto &count = *p.preview.count_elapsed;
    expect_timer(count.timer, {TimerLifecycle::Active, CountdownPhase::Grace, 0, 2'000, false});
    expect_pause(count.pause, {});
    ASSERT_EQ(count.transitions.size(), 2U);
    EXPECT_EQ(count.transitions[0].transition, TimerTransition::MainExpired);
    EXPECT_EQ(count.transitions[1].transition, TimerTransition::GraceStarted);
    EXPECT_EQ(count.transitions[0].utc, at(7'500));
    EXPECT_EQ(count.transitions[1].utc, at(7'500));
    EXPECT_EQ(p.count_schedule_trace, (std::vector<RecoveryScheduleTraceEntry>{
                                          {at(2'000), RecoveryScheduleMembership::Entered},
                                          {at(6'000), RecoveryScheduleMembership::Left}}));
    expect_timer(p.preview.freeze.timer, main_at(3'500));
    expect_pause(p.preview.freeze.pause, {});
    EXPECT_EQ(p.admitted_choices, (std::vector{Choice::Freeze, Choice::CountElapsed}));
    expect_legacy(p.preview, legacy_of(input.original));
}

TEST(DowntimeRecoveryKeyed, K02RestartInsideWindow) {
    auto f = k02(0);
    const auto p = preview_of(f.input());
    ASSERT_TRUE(p.preview.count_elapsed);
    expect_timer(p.preview.count_elapsed->timer, main_at(1'500));
    EXPECT_EQ(p.preview.count_elapsed->pause.reasons, PauseReasons{PauseReason::Schedule});
    expect_timer(p.preview.freeze.timer, main_at(3'500));
    EXPECT_EQ(p.preview.freeze.pause.reasons, PauseReasons{PauseReason::Schedule});
    ASSERT_NE(closure_of(p), nullptr);
    expect_rows(closure_of(p)->selected, {s_row});
    EXPECT_EQ(p.count_schedule_trace, (std::vector<RecoveryScheduleTraceEntry>{
                                          {at(2'000), RecoveryScheduleMembership::Entered}}));
}

TEST(DowntimeRecoveryKeyed, K03KeyedOnlyDeliveryLimitLeavesFreezeAndHold) {
    auto f = k02(16'384);
    const auto input = f.input();
    const auto p = preview_of(input);
    expect_unavailable(p, Keyed::ReconstructionLimit);
    EXPECT_FALSE(p.preview.count_elapsed);
    EXPECT_EQ(p.preview.schedule_unavailable, RecoveryScheduleUnavailable::ReconstructionLimit);
    expect_timer(p.preview.freeze.timer, main_at(3'500));
    expect_pause(p.preview.freeze.pause, {});
    ASSERT_TRUE(p.preview.review_hold);
    EXPECT_EQ(p.preview.review_hold->pause.reasons, PauseReasons{PauseReason::RecoveryReview});
    EXPECT_EQ(p.admitted_choices, std::vector{Choice::Freeze});
    const auto legacy = legacy_of(input.original);
    ASSERT_TRUE(legacy.count_elapsed);
    expect_timer(legacy.count_elapsed->timer, main_at(1'500));
}

TEST(DowntimeRecoveryKeyed, K04DeliveryLimitBoundaryIsAvailable) {
    auto f = k02(16'383);
    EXPECT_NE(closure_of(preview_of(f.input())), nullptr);
}

TEST(DowntimeRecoveryKeyed, K05OutputByteBoundaryAt4054Rows) {
    auto fits = k05(4'053);
    const auto p = preview_of(fits.input());
    ASSERT_NE(closure_of(p), nullptr);
    EXPECT_EQ(closure_of(p)->selected.size(), 4'054U);
    EXPECT_EQ(closure_of(p)->merged.size(), 4'054U);
    EXPECT_EQ(closure_of(p)->selected.back().original.start_utc_ms, t0 + 4'053 * day + 1'000);
    auto over = k05(4'054);
    expect_unavailable(preview_of(over.input()), Keyed::ReconstructionLimit);
}

// Oracle row: MultiEpoch. Header l.70-76 maps every caller-owned reason the same way.
TEST(DowntimeRecoveryKeyed, K06DeclaredUnavailabilityForEveryCallerOwnedReason) {
    for (const auto &[reason, legacy] :
         {std::pair{Keyed::MultiEpoch, RecoveryScheduleUnavailable::Coverage},
          std::pair{Keyed::Source, RecoveryScheduleUnavailable::Source},
          std::pair{Keyed::DeliveryCoverage, RecoveryScheduleUnavailable::DeliveryContext},
          std::pair{Keyed::UnresolvedFrontier, RecoveryScheduleUnavailable::DeliveryContext}}) {
        SCOPED_TRACE(testing::Message() << "declared " << static_cast<int>(reason));
        Fixture f;
        f.delivery.declared_unavailable = reason;
        const auto p = preview_of(f.input());
        expect_unavailable(p, reason);
        EXPECT_FALSE(p.preview.count_elapsed);
        EXPECT_EQ(p.preview.schedule_unavailable, legacy);
        EXPECT_TRUE(p.preview.review_hold);
    }
}

TEST(DowntimeRecoveryKeyed, K07MissingRestartUtc) {
    Fixture f;
    f.restart_utc = f.gap = false;
    f.legacy_unavailable = RecoveryScheduleUnavailable::Coverage;
    f.config.hard_end_utc_ms = t0 + 100'000;
    const auto p = preview_of(f.input());
    expect_unavailable(p, Keyed::MissingUtc);
    EXPECT_EQ(p.preview.deadline_at_restart, RecoveryDeadlineStatus::Unknown);
    EXPECT_FALSE(p.preview.count_elapsed);
    EXPECT_TRUE(p.preview.review_hold);
    EXPECT_EQ(p.admitted_choices, std::vector{Choice::Freeze});
}

// K08 and K11: Count cuts at D-1 = 6,999 (C04), so Main 3,500 - 2,000 - 999 = 501.
void expect_deadline_fence(std::int64_t second_start) {
    Fixture f;
    f.add("S2", second_start, 500);
    f.config.hard_end_utc_ms = t0 + 7'000;
    const auto input = f.input();
    const auto p = preview_of(input);
    ASSERT_NE(closure_of(p), nullptr);
    expect_rows(closure_of(p)->selected, {s_row});
    expect_merged(closure_of(p)->merged, {window(2'000, 6'000)});
    ASSERT_TRUE(p.preview.count_elapsed);
    const auto &count = *p.preview.count_elapsed;
    EXPECT_EQ(count.timer.lifecycle, TimerLifecycle::Finished);
    EXPECT_EQ(count.timer.main_remaining_ms, 501);
    ASSERT_EQ(count.transitions.size(), 2U);
    EXPECT_EQ(count.transitions[0].transition, TimerTransition::HardEndReached);
    EXPECT_EQ(count.transitions[1].transition, TimerTransition::Finished);
    EXPECT_EQ(count.transitions[0].utc, at(7'000));
    expect_legacy(p.preview, legacy_of(input.original));
}

TEST(DowntimeRecoveryKeyed, K08FenceOnlyStartsBeforeReachedDeadline) {
    expect_deadline_fence(7'200);
}

TEST(DowntimeRecoveryKeyed, K09NoScheduleCountAndFreeze) {
    Fixture f;
    f.schedules.clear();
    f.delivered.clear();
    f.timer = main_at(9'000);
    f.restart = 4'000;
    f.policy = Policy::Review;
    const auto p = preview_of(f.input());
    ASSERT_NE(closure_of(p), nullptr);
    expect_rows(closure_of(p)->retained, {});
    expect_rows(closure_of(p)->selected, {});
    expect_merged(closure_of(p)->merged, {});
    ASSERT_TRUE(p.preview.count_elapsed);
    expect_timer(p.preview.count_elapsed->timer, main_at(5'000));
    expect_timer(p.preview.freeze.timer, main_at(9'000));
    EXPECT_TRUE(p.preview.review_hold);
    EXPECT_EQ(p.admitted_choices, (std::vector{Choice::Freeze, Choice::CountElapsed}));
}

// Preview refusal sweep: each input fault alone on a baseline shown valid, every policy.
TEST(DowntimeRecoveryKeyed, K10PreviewRefusalsForEveryPolicy) {
    // R1133T2a-12: every refusal also wins while a valid reason is declared (l.177-182).
    for (const auto policy : policies)
        for (const auto reason : declared_states) {
            SCOPED_TRACE(testing::Message()
                         << "policy " << static_cast<int>(policy) << ", declared "
                         << (reason ? static_cast<int>(*reason) : -1));
            Fixture base;
            base.policy = policy;
            base.delivery.declared_unavailable = reason;
            ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(
                preview_keyed_downtime_recovery(base.input())));
            add_budget_rows(base, 2'035); // R1133T2a-15 control: exactly 8,388,608 fits
            base.delivery.last_proved_frontier.reset();
            base.delivery.epoch_ref.assign(reason ? 161 : 162, 'e');
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(
                preview_keyed_downtime_recovery(base.input())));
            if (policy == Policy::CountElapsed && !reason) { // V1133T2a-6: keyed closure available
                EXPECT_NE(closure_of(preview_of(base.input())), nullptr);
            }
            for (const auto &fault : input_faults()) {
                SCOPED_TRACE(fault.name);
                Fixture f;
                f.policy = policy;
                f.delivery.declared_unavailable = reason;
                auto input = f.input();
                fault.fault(f, input);
                refuses_preview(input, fault.want);
            }
        }
    // Control for the 8 MiB case: 2,000 such rows fit the combined input budget.
    Fixture fits;
    add_budget_rows(fits, 2'000);
    EXPECT_NE(closure_of(preview_of(fits.input())), nullptr);
    // R1133T2a-1 (l.35-41): 2,035 rows with a 154-byte epoch_ref total exactly 8,388,608
    // (arithmetic at the budget case in input_faults) and fit; with 155 bytes legacy alone
    // (8,388,431) still accepts the same original input.
    Fixture exact;
    add_budget_rows(exact, 2'035);
    exact.delivery.epoch_ref.assign(154, 'e');
    EXPECT_NE(closure_of(preview_of(exact.input())), nullptr);
    exact.delivery.epoch_ref.assign(155, 'e');
    EXPECT_TRUE(std::holds_alternative<DowntimeRecoveryPreview>(
        preview_downtime_recovery(exact.input().original)));
}

// T2c fixture self-check (advisor 1133.8): each inherited legacy case is a legacy refusal of
// the stated type: the reviewed legacy preview refuses the same original input with that
// refusal, for every policy. No keyed call. It cannot show that a case is a single fault;
// that comes from construction and the per-case driver (t2c-refusal-sweep.md).
TEST(DowntimeRecoveryKeyed, K10InheritedCasesAreLegacyRefusals) {
    for (const auto policy : policies)
        for (const auto &fault : legacy_faults()) {
            SCOPED_TRACE(testing::Message()
                         << fault.name << ", policy " << static_cast<int>(policy));
            Fixture f;
            f.policy = policy;
            auto input = f.input();
            fault.fault(f, input);
            expect_refused<RecoveryPreviewRefusal>(preview_downtime_recovery(input.original),
                                                   fault.want);
        }
}

// Order where header l.177-178 states it: InputLimit, then InvalidInput, then UnknownVersion.
TEST(DowntimeRecoveryKeyed, K10PreviewRefusalOrder) {
    for (const auto policy : policies) { // R1133T2c-10: every DowntimePolicy value
        SCOPED_TRACE(testing::Message() << "policy " << static_cast<int>(policy));
        Fixture f;
        f.policy = policy;
        auto limit = f.input();
        limit.original.basis.timer_lineage = long_ref;
        limit.original.basis.checkpoint_ref.clear();
        refuses_preview(limit, Want::InputLimit);
        auto invalid = f.input();
        invalid.original.basis.checkpoint_ref.clear();
        invalid.version = 2;
        refuses_preview(invalid, Want::InvalidInput);
        // R1133T2a-3: keyed-only bounds are InputLimit too, before validation (l.177-178,
        // l.192-193 "refuse with InputLimit before any selection").
        auto epoch = f.input();
        epoch.delivery.epoch_ref = long_ref;
        epoch.original.basis.checkpoint_ref.clear();
        refuses_preview(epoch, Want::InputLimit);
        Fixture many = f; // f is unchanged: a default fixture under this policy
        for (int i = 0; i < 128; ++i)
            many.add("S" + std::to_string(1'000 + i), 43'200'000, 1'000);
        auto schedules = many.input();
        schedules.original.basis.checkpoint_ref.clear();
        refuses_preview(schedules, Want::InputLimit);
        // R1133T2a-7: the keyed-only InvalidInput checks, the declared-reason domain
        // (l.67-68, l.100-101) and the distinct-key count (l.94-95), sit between InputLimit
        // and UnknownVersion (l.177-178). Each pair has exactly these two faults.
        auto declared = f.input();
        declared.delivery.declared_unavailable = Keyed::Coverage;
        Fixture keys = f;
        keys.delivered[0] = {key(2'000 - day)}; // one distinct key, 0 retained keys
        for (const auto &keyed_invalid : {declared, keys.input()}) {
            auto limit_pair = keyed_invalid;
            limit_pair.delivery.epoch_ref = long_ref;
            refuses_preview(limit_pair, Want::InputLimit);
            auto version_pair = keyed_invalid;
            version_pair.version = 2;
            refuses_preview(version_pair, Want::InvalidInput);
        }
        // R1133T2a-8 (advisor 1133.9): ReviewAlreadyPending comes last, after InputLimit,
        // InvalidInput and UnknownVersion. Source: the oracle's ASSUMPTION refusal-order row
        // (examples-b9d7e177.md l.103-104, "... then legacy") and legacy parity
        // (preview_downtime_recovery charges, validates, then checks pending).
        auto pending = f.input();
        pending.original.pause.reasons = {PauseReason::RecoveryReview};
        auto pending_limit = pending;
        pending_limit.delivery.epoch_ref = long_ref;
        refuses_preview(pending_limit, Want::InputLimit);
        auto pending_invalid = pending;
        pending_invalid.original.basis.checkpoint_ref.clear();
        refuses_preview(pending_invalid, Want::InvalidInput);
        auto pending_version = pending;
        pending_version.version = 2;
        refuses_preview(pending_version, Want::UnknownVersion);
    }
}

// R1133T2a-11 (advisor 1133.12): every InputLimit precedes every later refusal (header
// l.177-178; pending last per 1133.9). Each row has exactly the two named faults.
TEST(DowntimeRecoveryKeyed, K10InputLimitOrderPairs) {
    using Edit = std::function<void(Fixture &)>;
    const std::vector<std::pair<const char *, Edit>> limits{
        // V1133T2c-2: the original input fits; only the keyed fields go over (see below).
        {"8 MiB combined budget", [](Fixture &f) { add_budget_rows(f, 2'035); }},
        {"entry ceiling",
         [](Fixture &f) {
             for (std::int64_t i = 1; i <= 16'384; ++i)
                 f.retained.push_back(
                     {"q", key(-i * day), window(-i * day, 1'000 - i * day), nullopt});
             f.delivery.retained_delivery_keys = 16'384;
         }},
        {"129 schedules", [](Fixture &f) {
             for (int i = 0; i < 128; ++i)
                 f.add("S" + std::to_string(1'000 + i), 43'200'000, 1'000);
         }}};
    // Each partner's extra bytes: legacy (+1 reason, +9 delivered ID) or keyed (+1 enum).
    // With 2,035 rows the original is 8,388,431 plus at most 9, under 8,388,608; epoch_ref
    // 155 - extra keeps the combined input at 8,388,431 + extra + 23 + 155 - extra =
    // 8,388,609, exactly one byte over (header l.35-41).
    const std::vector<std::tuple<const char *, Edit, std::size_t>> later{
        {"negative grace duration (legacy InvalidInput)",
         [](Fixture &f) { f.config.grace_duration_ms = -1; }, 0},
        {"declared Coverage (keyed InvalidInput)",
         [](Fixture &f) { f.delivery.declared_unavailable = Keyed::Coverage; }, 1},
        {"key count below distinct keys (keyed InvalidInput)",
         [](Fixture &f) { f.delivered[0].push_back(key(2'000 - 2 * day)); }, 9},
        {"version 2 (UnknownVersion)", [](Fixture &f) { f.version = 2; }, 0},
        {"RecoveryReview pending (ReviewAlreadyPending)",
         [](Fixture &f) { f.pause.reasons.insert(PauseReason::RecoveryReview); }, 1}};
    for (const auto policy : policies) // R1133T2c-7: the policy is a fixed 1-byte charge
        for (std::size_t l = 0; l < limits.size(); ++l)
            for (std::size_t r = 0; r < later.size(); ++r) {
                // The 129-schedule limit pairs with the keyed-only InvalidInput checks.
                if (l == 2 && r != 1 && r != 2)
                    continue;
                const auto &[name, edit, extra] = later[r];
                SCOPED_TRACE(testing::Message() << limits[l].first << " + " << name << ", policy "
                                                << static_cast<int>(policy));
                Fixture f;
                f.policy = policy;
                limits[l].second(f);
                edit(f);
                if (l == 0) {
                    f.delivery.epoch_ref.assign(155 - extra, 'e');
                    // Precondition: the original input alone is within the legacy budget.
                    const auto legacy = preview_downtime_recovery(f.input().original);
                    const auto *refusal = std::get_if<RecoveryPreviewRefusal>(&legacy);
                    EXPECT_TRUE(refusal == nullptr ||
                                *refusal != RecoveryPreviewRefusal::InputLimit);
                }
                refuses_preview(f.input(), Want::InputLimit);
            }
}

// R1133T2a-14 (advisor 1133.12): header l.70-73, "The first applicable reason wins:
// MissingUtc ..., then the declared #720 reason, then the original legacy schedule fact
// ..., then core zone Coverage, then ReconstructionLimit". One row per pair that can occur
// together. A legacy fact replaces the coverage facts, so it never meets core Coverage, and a
// valid MissingUtc needs unavailable schedule facts (l.290), so neither meets core Coverage.
TEST(DowntimeRecoveryKeyed, K14ReasonPrecedencePairs) {
    const auto missing_utc = [](Fixture &f) { // K07's input
        f.restart_utc = f.gap = false;
        f.legacy_unavailable = RecoveryScheduleUnavailable::Coverage;
        f.config.hard_end_utc_ms = t0 + 100'000;
    };
    const auto over_keys = [](Fixture &f) { f.delivery.retained_delivery_keys = 16'385; };
    const auto short_zone = [](Fixture &f) { f.zone.coverage_end_utc_ms = t0 + 8'500; };
    using Edit = std::function<void(Fixture &)>;
    const std::vector<std::tuple<const char *, std::vector<Edit>, Keyed>> rows{
        {"MissingUtc over declared",
         {missing_utc, [](Fixture &f) { f.delivery.declared_unavailable = Keyed::MultiEpoch; }},
         Keyed::MissingUtc},
        {"MissingUtc over the legacy fact", {missing_utc}, Keyed::MissingUtc},
        {"MissingUtc over ReconstructionLimit", {missing_utc, over_keys}, Keyed::MissingUtc},
        {"declared over the legacy fact",
         {[](Fixture &f) {
             f.legacy_unavailable = RecoveryScheduleUnavailable::DeliveryContext;
             f.delivery.declared_unavailable = Keyed::Source;
         }},
         Keyed::Source},
        {"declared over core Coverage",
         {short_zone, [](Fixture &f) { f.delivery.declared_unavailable = Keyed::MultiEpoch; }},
         Keyed::MultiEpoch},
        {"declared over ReconstructionLimit",
         {over_keys, [](Fixture &f) { f.delivery.declared_unavailable = Keyed::MultiEpoch; }},
         Keyed::MultiEpoch},
        {"legacy fact over ReconstructionLimit",
         {over_keys,
          [](Fixture &f) { f.legacy_unavailable = RecoveryScheduleUnavailable::DeliveryContext; }},
         Keyed::DeliveryCoverage},
        {"core Coverage over ReconstructionLimit", {short_zone, over_keys}, Keyed::Coverage}};
    for (const auto policy : policies) // V1133T2c-4
        for (const auto &[name, edits, winner] : rows) {
            SCOPED_TRACE(testing::Message() << name << ", policy " << static_cast<int>(policy));
            Fixture f;
            f.policy = policy;
            for (const auto &edit : edits)
                edit(f);
            expect_unavailable(preview_of(f.input()), winner);
            // V1133T2c-4: MissingUtc from the checkpoint observation alone. With schedule facts
            // unavailable no UTC is required (legacy l.290), so the input stays valid.
            if (std::string_view{name} == "MissingUtc over the legacy fact") {
                Fixture checkpoint_only;
                checkpoint_only.policy = policy;
                checkpoint_only.gap = false;
                checkpoint_only.legacy_unavailable = RecoveryScheduleUnavailable::Coverage;
                auto input = checkpoint_only.input();
                input.original.checkpoint.utc.reset();
                expect_unavailable(preview_of(input), Keyed::MissingUtc);
            }
        }
}

TEST(DowntimeRecoveryKeyed, K11KeyStartingExactlyAtDeadlineIsDropped) {
    expect_deadline_fence(7'000);
}
TEST(DowntimeRecoveryKeyed, K12KeyedRefuses129SchedulesLegacyAccepts) {
    Fixture f;
    for (int i = 0; i < 128; ++i)
        f.add("S" + std::to_string(1'000 + i), 43'200'000, 1'000);
    const auto input = f.input();
    refuses_preview(input, Want::InputLimit);
    Fixture k01;
    expect_legacy(legacy_of(input.original), legacy_of(k01.input().original));
    // R1133T2a-6: exactly recovery_keyed_max_schedules (128) is accepted (l.24, l.192).
    Fixture limit;
    for (int i = 0; i < 127; ++i)
        limit.add("S" + std::to_string(1'000 + i), 43'200'000, 1'000);
    EXPECT_NE(closure_of(preview_of(limit.input())), nullptr);
}

// K13 and K15 share schedule T (23:59:59 daily, 3,000 ms) with T's 2025-12-31 key delivered.
Fixture with_t(std::vector<RecoveryRetainedPause> retained, std::size_t keys) {
    Fixture f;
    f.add("T", 86'399'000, 3'000, {key(-1'000)});
    f.retained = std::move(retained);
    f.pause = {.reasons = {PauseReason::Schedule}};
    f.delivery.retained_delivery_keys = keys;
    return f;
}
void expect_retained_projection(const RecoveryKeyedPreview &p,
                                const std::vector<RecoveryKeyedRow> &retained) {
    ASSERT_NE(closure_of(p), nullptr);
    expect_rows(closure_of(p)->retained, retained);
    expect_rows(closure_of(p)->selected, {s_row});
    expect_merged(closure_of(p)->merged, {window(-1'000, 6'000)});
    ASSERT_TRUE(p.preview.count_elapsed);
    expect_timer(p.preview.count_elapsed->timer, main_at(1'000));
    EXPECT_EQ(p.count_schedule_trace, (std::vector<RecoveryScheduleTraceEntry>{
                                          {at(6'000), RecoveryScheduleMembership::Left}}));
    expect_timer(p.preview.freeze.timer, main_at(3'500));
    expect_pause(p.preview.freeze.pause, {});
}

TEST(DowntimeRecoveryKeyed, K13RetainedRowsEchoedWithStops) {
    const RecoveryRetainedPause a{"T", key(-1'000), window(-1'000, 2'000), nullopt};
    const RecoveryRetainedPause b{"U", key(-60'000), window(-60'000, 60'000), at(-60'000)};
    auto f = with_t({a, b}, 2);
    expect_retained_projection(preview_of(f.input()),
                               {row("U", key(-60'000), -60'000, 60'000, at(-60'000)),
                                row("T", key(-1'000), -1'000, 2'000)});
    for (const auto policy : policies) // R1133T2a-9, R1133T2a-16
        for (const auto reason : declared_states) {
            SCOPED_TRACE(testing::Message() << "policy " << static_cast<int>(policy));
            auto control = with_t({a, b}, 1);
            control.policy = policy;
            control.delivery.declared_unavailable = reason;
            refuses_preview(control.input(), Want::InvalidInput);
        }
}

// Oracle row: DeliveryContext. Header l.70-76 maps every legacy schedule fact.
TEST(DowntimeRecoveryKeyed, K14LegacyScheduleFactMapsForEveryValue) {
    for (const auto &[legacy, reason] :
         {std::pair{RecoveryScheduleUnavailable::DeliveryContext, Keyed::DeliveryCoverage},
          std::pair{RecoveryScheduleUnavailable::Coverage, Keyed::Coverage},
          std::pair{RecoveryScheduleUnavailable::Source, Keyed::Source},
          std::pair{RecoveryScheduleUnavailable::ReconstructionLimit,
                    Keyed::ReconstructionLimit}}) {
        SCOPED_TRACE(testing::Message() << "legacy fact " << static_cast<int>(legacy));
        Fixture f;
        f.legacy_unavailable = legacy;
        const auto input = f.input();
        const auto p = preview_of(input);
        expect_unavailable(p, reason);
        EXPECT_EQ(p.preview.schedule_unavailable, legacy);
        EXPECT_FALSE(p.preview.count_elapsed);
        expect_timer(p.preview.freeze.timer, main_at(3'500));
        expect_pause(p.preview.freeze.pause, {});
        ASSERT_TRUE(p.preview.review_hold);
        EXPECT_EQ(p.preview.review_hold->pause.reasons, PauseReasons{PauseReason::RecoveryReview});
        EXPECT_EQ(p.admitted_choices, std::vector{Choice::Freeze});
        expect_legacy(p.preview, legacy_of(input.original));
    }
}

TEST(DowntimeRecoveryKeyed, K15RetainedTieBreakOrder) {
    const RecoveryRetainedPause x{"T", key(-1'000), window(-1'000, 2'000), nullopt};
    const RecoveryRetainedPause y{"R", key(-1'000), window(-1'000, 1'000), nullopt};
    const RecoveryRetainedPause z{"R", key(-30'000), window(-1'000, 500), nullopt};
    auto f = with_t({x, y, z}, 3);
    expect_retained_projection(preview_of(f.input()), {row("R", key(-30'000), -1'000, 500),
                                                       row("R", key(-1'000), -1'000, 1'000),
                                                       row("T", key(-1'000), -1'000, 2'000)});
    // R1133T2a-2: a key is schedule_ref plus occurrence (l.113-116), so three distinct keys
    // share two occurrence IDs; 2 retained keys is below them (l.94-95).
    for (const auto policy : policies) // R1133T2a-9, R1133T2a-16
        for (const auto reason : declared_states) {
            SCOPED_TRACE(testing::Message() << "policy " << static_cast<int>(policy));
            auto control = with_t({x, y, z}, 2);
            control.policy = policy;
            control.delivery.declared_unavailable = reason;
            refuses_preview(control.input(), Want::InvalidInput);
        }
}

// R1133T2a-17 (in T2c, advisor 1133.15): accept-exactly-at-limit controls for every policy
// and declaration state: exactly 128 schedules (l.24, l.192); a key both delivered and
// retained counted once (K13: 2 distinct keys, count 2); a count equal to the distinct keys
// (K15: 3 and 3; l.94-95). Each produces a preview.
TEST(DowntimeRecoveryKeyed, K12K13K15AcceptExactlyAtLimitsEveryState) {
    const RecoveryRetainedPause a{"T", key(-1'000), window(-1'000, 2'000), nullopt};
    const RecoveryRetainedPause b{"U", key(-60'000), window(-60'000, 60'000), at(-60'000)};
    const RecoveryRetainedPause y{"R", key(-1'000), window(-1'000, 1'000), nullopt};
    const RecoveryRetainedPause z{"R", key(-30'000), window(-1'000, 500), nullopt};
    const std::vector<std::optional<Keyed>> declared{nullopt, Keyed::MultiEpoch, Keyed::Source,
                                                     Keyed::DeliveryCoverage,
                                                     Keyed::UnresolvedFrontier};
    for (const auto policy : policies)
        for (const auto reason : declared) {
            SCOPED_TRACE(testing::Message()
                         << "policy " << static_cast<int>(policy) << ", declared "
                         << (reason ? static_cast<int>(*reason) : -1));
            Fixture limit;
            for (int i = 0; i < 127; ++i)
                limit.add("S" + std::to_string(1'000 + i), 43'200'000, 1'000);
            auto duplicate = with_t({a, b}, 2);
            auto equal = with_t({a, y, z}, 3);
            for (auto *f : {&limit, &duplicate, &equal}) {
                f->policy = policy;
                f->delivery.declared_unavailable = reason;
                EXPECT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(
                    preview_keyed_downtime_recovery(f->input())));
            }
        }
}

// r3 l.160 (R1133C-8): Main 1,000 with Immediate end finishes at 1,000, before S starts at
// 2,000. The fence range is not shortened, and Count applies no later Schedule edge (l.161).
TEST(DowntimeRecoveryKeyed, K16NaturalFinishDoesNotShortenFence) {
    Fixture f;
    f.timer = main_at(1'000);
    f.config.end_mode = TimerEndMode::Immediate;
    const auto p = preview_of(f.input());
    ASSERT_NE(closure_of(p), nullptr);
    expect_rows(closure_of(p)->selected, {s_row});
    expect_merged(closure_of(p)->merged, {window(2'000, 6'000)});
    ASSERT_TRUE(p.preview.count_elapsed);
    EXPECT_EQ(p.preview.count_elapsed->timer.lifecycle, TimerLifecycle::Finished);
    EXPECT_TRUE(p.count_schedule_trace.empty());
}

// R1133I-3 (M5b): the declared reason is validated with a legacy schedule fact too. Only
// caller-owned reasons may be declared (header l.67-69, l.100-101); validation precedes
// every refusal but InputLimit (l.177-178). The base (K14) is valid.
TEST(DowntimeRecoveryKeyed, I4DeclaredCoreReasonRefusedWithLegacyFact) {
    for (const auto policy : policies) {
        SCOPED_TRACE(testing::Message() << "policy " << static_cast<int>(policy));
        Fixture f;
        f.policy = policy;
        f.legacy_unavailable = RecoveryScheduleUnavailable::DeliveryContext;
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(
            preview_keyed_downtime_recovery(f.input())));
        f.delivery.declared_unavailable = Keyed::Coverage;
        refuses_preview(f.input(), Want::InvalidInput);
    }
}

// Charge table: the original input's branches not in fixture F (base charge l.83-139).
// F with 2,035 budget rows is 8,388,431 and the keyed fields 23 + |epoch_ref|.
// I10, against that: input hard end 1 -> 9 (+8, l.84); three input pendings 1 -> 9 (+24,
// l.89-91); one zone transition (+12, l.127); one delivered ID (+9, l.133); one retained
// stop 1 -> 9 (+8, l.137). +61, so epoch_ref 93 fits exactly; 94 is InputLimit.
TEST(DowntimeRecoveryKeyed, I10PreviewBudgetWithPresentInputBranches) {
    for (const bool over : {false, true}) {
        SCOPED_TRACE(over ? "one byte over" : "exact fit");
        Fixture f;
        add_budget_rows(f, 2'035);
        f.config.hard_end_utc_ms = t0 + 1'000'000'000;
        f.pause = {.stream_offline_pending_ms = 1,
                   .client_disconnect_pending_ms = 1,
                   .stream_unknown_pending_ms = 1,
                   .stream_unknown_notice = true};
        static const std::vector<ScheduleZoneTransition> one{{t0 - 5 * day, 0}};
        f.zone.transitions = one;
        f.delivered[0] = {key(2'000 - day)};
        f.retained[0].stopped_at = at(-day + 500);
        f.delivery.retained_delivery_keys = 2'036;
        f.delivery.epoch_ref.assign(over ? 94 : 93, 'e');
        const auto result = preview_keyed_downtime_recovery(f.input());
        if (over)
            expect_refused<RecoveryKeyedPreviewRefusal>(result, Want::InputLimit);
        else
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(result));
    }
}

// I11: no schedule (-26, l.131-132), no zone 21 -> 1 (-20, l.124-126), gap unavailable
// "gap" 3 + 16 -> 1 (-18, l.109-114): 8,388,367, so epoch_ref 218 fits; 219 is over.
TEST(DowntimeRecoveryKeyed, I11PreviewBudgetWithoutZoneOrGap) {
    for (const bool over : {false, true}) {
        SCOPED_TRACE(over ? "one byte over" : "exact fit");
        Fixture f;
        f.schedules.clear();
        f.delivered.clear();
        f.gap = false;
        add_budget_rows(f, 2'035);
        f.delivery.epoch_ref.assign(over ? 219 : 218, 'e');
        auto input = f.input();
        coverage(input).zone.reset();
        const auto result = preview_keyed_downtime_recovery(input);
        if (over)
            expect_refused<RecoveryKeyedPreviewRefusal>(result, Want::InputLimit);
        else
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(result));
    }
}

// R1133I3-1: the legacy entry ceiling (recovery_max_schedule_entries 16,384; "covers
// captured schedules, delivered IDs and retained rows", downtime_recovery.hpp; header
// l.36-37) is charged at three sites: schedules (base l.121), retained rows (l.122) and
// each schedule's delivered IDs (l.130). F has 1 schedule and no retained rows, so 16,383
// delivered IDs reach exactly 16,384 entries and give a preview; 16,384 IDs are 16,385,
// InputLimit. The retained key count stays 16,384, so only the delivered count changes.
TEST(DowntimeRecoveryKeyed, I12DeliveredIdsReachEntryCeiling) {
    for (const std::int64_t count : {16'383, 16'384}) {
        SCOPED_TRACE(count);
        Fixture f;
        for (std::int64_t i = 1; i <= count; ++i)
            f.delivered[0].push_back(key(2'000 - i * day));
        f.delivery.retained_delivery_keys = 16'384;
        const auto result = preview_keyed_downtime_recovery(f.input());
        if (count == 16'384)
            expect_refused<RecoveryKeyedPreviewRefusal>(result, Want::InputLimit);
        else
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(result));
    }
}

// Tariff table, production site (header l.54-65): K05 with a qualified gap, configured
// Count, three input pendings and one retained stopped row "U" (stop = start, so no
// merged window). Proposal bytes are the tariff of the legacy preview's own proposals
// (an available preview equals it, header l.159-160): 19 + 1 per reason + notice 1 + each
// pending 9 + 10 per transition + 16 per slice. Fixed 36: version 4, "D" 1, basis 4,
// policy and deadline 2, gap and schedule tags 2, Count, hold and keyed tags 3, trace 2 x 9
// (Count enters S at 1,000 and leaves at 2,000, then finishes at 7,500 before day 1's
// window, as in K01), choices 2. Rows: "U" 1 + 34, then 4,054 x (4,096 + 26 + 16). The
// epoch_ref fills the rest exactly; one byte more is ReconstructionLimit (l.190-193).
TEST(DowntimeRecoveryKeyed, I13ProductionTariffWithCountPendingsAndStop) {
    auto f = k05(4'053);
    f.policy = Policy::CountElapsed;
    f.gap = true;
    f.pause = {.stream_offline_pending_ms = 1,
               .client_disconnect_pending_ms = 1,
               .stream_unknown_pending_ms = 1,
               .stream_unknown_notice = true};
    f.retained = {{"U", key(-day), window(-day, 1'000 - day), at(-day)}};
    f.delivery.retained_delivery_keys = 1;
    const auto legacy = legacy_of(f.input().original);
    ASSERT_TRUE(legacy.count_elapsed);
    EXPECT_EQ(legacy.count_elapsed->timer.lifecycle, TimerLifecycle::Finished);
    const auto proposal = [](const RecoveryTimerProposal &p) {
        return 19 + p.pause.reasons.size() + 1 + 3 * 9 + 10 * p.transitions.size() +
               16 * p.progression.size();
    };
    // R1133I4-4, stated independently: Freeze 19 + {Schedule} 1 + notice 1 + 3 x 9 = 48 (no
    // transitions or slices); Count 19 + 0 reasons + 1 + 27 + 4 x 10 (two at 4,500, two at
    // 7,500) + 3 x 16 (0-1,000, 2,000-4,500, 4,500-7,500) = 135; epoch_ref 1,510.
    EXPECT_EQ(proposal(legacy.freeze), 48U);
    EXPECT_EQ(proposal(*legacy.count_elapsed), 135U);
    const auto used = 36 + proposal(legacy.freeze) + proposal(*legacy.count_elapsed) + 35 +
                      std::size_t{4'054} * 4'138;
    const auto epoch = recovery_keyed_max_output_bytes - used;
    ASSERT_GT(epoch, 0U);
    ASSERT_LT(epoch, recovery_max_reference_bytes);
    EXPECT_EQ(epoch, 1'510U);
    f.delivery.epoch_ref.assign(epoch, 'e');
    EXPECT_NE(closure_of(preview_of(f.input())), nullptr);
    f.delivery.epoch_ref.assign(epoch + 1, 'e');
    expect_unavailable(preview_of(f.input()), Keyed::ReconstructionLimit);
}

// Tariff table, production site: K05 itself (gap Unknown, no pendings) at an exact fit.
// Oracle K05: fixed 43 with a 1-byte epoch_ref, rows and merged windows 4,054 x 4,138 =
// 16,775,452; an epoch_ref of 1,722 bytes reaches 16,777,216, and 1,723 is one over.
TEST(DowntimeRecoveryKeyed, I16ProductionTariffK05ExactFit) {
    auto f = k05(4'053);
    f.delivery.epoch_ref.assign(1'722, 'e');
    EXPECT_NE(closure_of(preview_of(f.input())), nullptr);
    f.delivery.epoch_ref.assign(1'723, 'e');
    expect_unavailable(preview_of(f.input()), Keyed::ReconstructionLimit);
}

// R1133I4-1/-2 (1133.30), production site under Review with the hard end at restart:
// K05 (4,037 days, policy Review, qualified gap), input pause {Manual} (and, in the second
// case, three pendings), hard end D = restart, one unstopped retained row "U" whose window
// ends before the checkpoint. The key at D is fenced (r3 l.160), so 4,036 rows are
// selected. Freeze: Active and Reached, so HardEndReached and Finished, pause unchanged:
// 19 + {Manual} 1 + notice 1 + pendings 3 (or 27) + 2 x 10 = 44 (68). Count is paused by
// Manual: Schedule edges only, Entered and Left on days 0-4,035 (8,072 trace entries), then
// the hard end at D: 44 (68) with no slice. Hold: Freeze + RecoveryReview = 45 (69). Fixed
// 18: version 4, "D" 1, basis 4, policy and deadline 2, gap and schedule tags 2, Count,
// hold and keyed tags 3, choices 2. Rows: "U" 1 + 26, 4,036 x 4,122, merged 4,037 x 16,
// trace 8,072 x 9. Total 16,773,810 + epoch_ref: 3,406 (3,334) fits; one more byte is over.
TEST(DowntimeRecoveryKeyed, I17ProductionTariffReviewHoldAtHardEnd) {
    for (const bool pending : {false, true}) {
        SCOPED_TRACE(pending ? "pendings" : "no pendings");
        auto f = k05(4'036);
        f.policy = Policy::Review;
        f.gap = true;
        f.config.hard_end_utc_ms = t0 + f.restart;
        f.pause = {.reasons = {PauseReason::Manual}, .stream_unknown_notice = pending};
        if (pending)
            f.pause.stream_offline_pending_ms = f.pause.client_disconnect_pending_ms =
                f.pause.stream_unknown_pending_ms = 1;
        f.retained = {{"U", key(-day), window(-day, 1'000 - day), nullopt}};
        f.delivery.retained_delivery_keys = 1;
        const auto legacy = legacy_of(f.input().original);
        ASSERT_TRUE(legacy.count_elapsed && legacy.review_hold);
        EXPECT_EQ(legacy.freeze.transitions.size(), 2U);
        EXPECT_EQ(legacy.count_elapsed->transitions.size(), 2U);
        EXPECT_EQ(legacy.count_elapsed->pause.reasons, PauseReasons{PauseReason::Manual});
        EXPECT_TRUE(legacy.count_elapsed->progression.empty());
        const std::size_t epoch = pending ? 3'334 : 3'406;
        f.delivery.epoch_ref.assign(epoch, 'e');
        EXPECT_NE(closure_of(preview_of(f.input())), nullptr);
        f.delivery.epoch_ref.assign(epoch + 1, 'e');
        expect_unavailable(preview_of(f.input()), Keyed::ReconstructionLimit);
    }
}

// Round 9 (advisor 1133.40, C1133-1..-4): closure content and order. Every keyed entry
// computes the same preview, so the preview rows pin the content. Checks the whole closure
// and the legacy preview of the same input (header l.159-160).
void expect_closure(const RecoveryKeyedInput &input, const std::vector<RecoveryKeyedRow> &retained,
                    const std::vector<RecoveryKeyedRow> &selected,
                    const std::vector<ScheduledPauseWindow> &merged) {
    const auto p = preview_of(input);
    ASSERT_NE(closure_of(p), nullptr);
    expect_rows(closure_of(p)->retained, retained);
    expect_rows(closure_of(p)->selected, selected);
    expect_merged(closure_of(p)->merged, merged);
    expect_legacy(p.preview, legacy_of(input.original));
}

// C1133-1, l.131-132: merged uses the retained effective window. T is stopped at 500, inside
// (-1,000, 2,000), so it projects (-1,000, 500), apart from S. Count runs Main 3,500 over
// [500, 2,000) and [6,000, 8,000), then Grace 500 of 3,000 up to the restart at 8,500.
TEST(DowntimeRecoveryKeyed, I26MergedProjectsStopInsideRetainedWindow) {
    auto f = with_t({{"T", key(-1'000), window(-1'000, 2'000), at(500)}}, 1);
    const auto input = f.input();
    expect_closure(input, {row("T", key(-1'000), -1'000, 2'000, at(500))}, {s_row},
                   {window(-1'000, 500), window(2'000, 6'000)});
    const auto p = preview_of(input);
    ASSERT_TRUE(p.preview.count_elapsed);
    expect_timer(p.preview.count_elapsed->timer,
                 {TimerLifecycle::Active, CountdownPhase::Grace, 0, 2'500, false});
    EXPECT_EQ(p.count_schedule_trace, (std::vector<RecoveryScheduleTraceEntry>{
                                          {at(500), RecoveryScheduleMembership::Left},
                                          {at(2'000), RecoveryScheduleMembership::Entered},
                                          {at(6'000), RecoveryScheduleMembership::Left}}));
}

// C1133-2, l.113-116, legacy R18's fold: +02:00 until 01:00Z, then +01:00, so local 02:30
// RunTwice is 00:30Z (First, delivered) and 01:30Z (Second). Restart 91 min selects Second.
TEST(DowntimeRecoveryKeyed, I27SelectedKeyKeepsSecondFoldRun) {
    static const std::vector<ScheduleZoneTransition> fold{{t0 + 60 * 60'000, 3'600}};
    constexpr std::int64_t local = 2 * 3'600'000 + 30 * 60'000;
    Fixture f;
    f.schedules.clear();
    f.delivered.clear();
    f.add("S", local, 2 * 60'000, {key(local)});
    f.schedules[0].recurrence.fold_policy = ScheduleFoldPolicy::RunTwice;
    f.zone.offset_at_start_seconds = 7'200;
    f.zone.transitions = fold;
    f.restart = 91 * 60'000;
    f.delivery.retained_delivery_keys = 1;
    expect_closure(f.input(), {},
                   {row("S", key(local, ScheduleFoldRun::Second), 90 * 60'000, 92 * 60'000)},
                   {window(90 * 60'000, 92 * 60'000)});
}

// C1133-3, l.126-127: S (configured first) starts at 2,000, U (second) at 1,000: U first.
// R1133I9-1: "U" sorts after "S" by bytes, so start alone decides.
TEST(DowntimeRecoveryKeyed, I28SelectedRowsSortedAcrossSchedules) {
    Fixture f;
    f.add("U", 1'000, 500);
    expect_closure(f.input(), {}, {row("U", key(1'000), 1'000, 1'500), s_row},
                   {window(1'000, 1'500), window(2'000, 6'000)});
}

// C1133-4, l.126-128: same start and ref (as K15); nominal -30,000 (Second) precedes
// nominal -1,000 (First), although First precedes Second. 3 keys with T's delivered key.
TEST(DowntimeRecoveryKeyed, I29NominalStartBeforeRunTieBreak) {
    auto f = with_t({{"R", key(-1'000), window(-1'000, 500), nullopt},
                     {"R", key(-30'000, ScheduleFoldRun::Second), window(-1'000, 1'000), nullopt}},
                    3);
    expect_closure(f.input(),
                   {row("R", key(-30'000, ScheduleFoldRun::Second), -1'000, 1'000),
                    row("R", key(-1'000), -1'000, 500)},
                   {s_row}, {window(-1'000, 1'000), window(2'000, 6'000)});
}

// R1133I9-2, l.126-127: A (configured second) also starts at 2,000, for 1,000 ms. Equal
// start, so ref bytes decide: A before S. Merged (2,000, 3,000) and (2,000, 6,000) overlap.
TEST(DowntimeRecoveryKeyed, I31SelectedRefTieBreakAtEqualStart) {
    Fixture f;
    f.add("A", 2'000, 1'000);
    expect_closure(f.input(), {}, {row("A", key(2'000), 2'000, 3'000), s_row},
                   {window(2'000, 6'000)});
}

// R1133I9-3, l.126-128: equal start, ref and nominal (-1,000); First before Second. Given
// Second first. 3 keys with T's delivered key. Merged (-1,000, 500) and (-1,000, 1,000).
TEST(DowntimeRecoveryKeyed, I32RetainedFirstBeforeSecondAtEqualNominal) {
    auto f = with_t({{"R", key(-1'000, ScheduleFoldRun::Second), window(-1'000, 1'000), nullopt},
                     {"R", key(-1'000), window(-1'000, 500), nullopt}},
                    3);
    expect_closure(f.input(),
                   {row("R", key(-1'000), -1'000, 500),
                    row("R", key(-1'000, ScheduleFoldRun::Second), -1'000, 1'000)},
                   {s_row}, {window(-1'000, 1'000), window(2'000, 6'000)});
}

// R1133I9-9 (PE), l.126-128: equal start -1,000; ref "A" < "B" decides before nominal, so A
// (nominal -1,000) precedes B (nominal -30,000). Given B first. 3 keys with T's delivered key.
TEST(DowntimeRecoveryKeyed, I34RetainedRefBeforeNominalAtEqualStart) {
    auto f = with_t({{"B", key(-30'000), window(-1'000, 1'000), nullopt},
                     {"A", key(-1'000), window(-1'000, 500), nullopt}},
                    3);
    expect_closure(f.input(),
                   {row("A", key(-1'000), -1'000, 500), row("B", key(-30'000), -1'000, 1'000)},
                   {s_row}, {window(-1'000, 1'000), window(2'000, 6'000)});
}

// R1133I9-15 (PJ), l.126-127: the zone jumps from -12 h to +12 h at t0 + 12 h, skipping local
// 2026-01-01. T daily 10:00, ShiftForward: nominal Jan 1 10:00 takes the pre-transition offset
// (22:00Z) and nominal Jan 2 10:00 (+12 h) is also 22:00Z. Same start and ref: nominal decides.
TEST(DowntimeRecoveryKeyed, I38SelectedNominalTieThroughShiftForwardGap) {
    static const std::vector<ScheduleZoneTransition> jump{{t0 - 5 * day, -43'200},
                                                          {t0 + 43'200'000, 43'200}};
    Fixture f;
    f.schedules.clear();
    f.delivered.clear();
    f.add("T", 36'000'000, 1'000);
    f.zone.transitions = jump;
    f.restart = 80'000'000;
    expect_closure(f.input(), {},
                   {row("T", key(36'000'000), 79'200'000, 79'201'000),
                    row("T", key(day + 36'000'000), 79'200'000, 79'201'000)},
                   {window(79'200'000, 79'201'000)});
}
} // namespace
