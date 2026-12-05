// SPDX-License-Identifier: GPL-3.0-or-later
// CORE-009 T2b: keyed replay, Review wait and resolution v1 (#1133). One test per frozen
// oracle row R01-R08, W01-W02 and V01-V06 (examples-b9d7e177.md), and the S refusal sweep.
// Stored records are built from the oracle's literal values, with the reviewed legacy
// preview where the oracle or header l.159-160 says an available closure's preview equals
// it (advisor 1133.7). No record comes from the keyed preview under test. Each refusal
// case changes exactly one input of a baseline first shown valid.
#include "downtime_recovery_keyed_fixture.hpp"

#include <tuple>

namespace {
using namespace keyed_fixture;
constexpr auto entered = RecoveryScheduleMembership::Entered;
constexpr auto left = RecoveryScheduleMembership::Left;
const RecoveryKeyedRow s_row = row("S", key(2'000), 2'000, 6'000);

using Builder = std::function<RecoveryKeyedPreview(const RecoveryKeyedInput &)>;
// Oracle K01 (any policy, restart 8,500): closure, trace and choices are K01's literals;
// the available closure's preview is the legacy preview (K01; header l.159-160).
RecoveryKeyedPreview k01_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{{}, {s_row}, {window(2'000, 6'000)}},
            {{at(2'000), entered}, {at(6'000), left}},
            {Choice::Freeze, Choice::CountElapsed}};
}
// Oracle K03, all literal: unavailable at frontier 0, Freeze Main 3,500 with no pause, no
// Count, legacy tag ReconstructionLimit, admitted Freeze only. The Review hold exists for
// configured Count (the oracle row) or Review, not Freeze (header l.159-163).
Builder k03_record_for(Policy policy) {
    return [policy](const RecoveryKeyedInput &) {
        const RecoveryTimerProposal freeze{main_at(3'500), {}, {}, {}};
        std::optional<RecoveryTimerProposal> hold;
        if (policy != Policy::Freeze)
            hold = RecoveryTimerProposal{
                main_at(3'500), {.reasons = {PauseReason::RecoveryReview}}, {}, {}};
        return RecoveryKeyedPreview{recovery_keyed_version_v1,
                                    "D",
                                    "E",
                                    {{"L", "C", "R", "F"},
                                     policy,
                                     freeze,
                                     nullopt,
                                     hold,
                                     RecoveryDeadlineStatus::Disabled,
                                     nullopt,
                                     RecoveryScheduleUnavailable::ReconstructionLimit},
                                    RecoveryKeyedUnavailability{Keyed::ReconstructionLimit, at(0)},
                                    {},
                                    {Choice::Freeze}};
    };
}
// Oracle K09: empty closure, no trace, Freeze and Count; legacy preview (header l.159-160).
RecoveryKeyedPreview k09_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{},
            {},
            {Choice::Freeze, Choice::CountElapsed}};
}
// Oracle K05: the row for day d starts at d days + 1,000 and lasts 1,000 ms.
RecoveryKeyedClosure k05_closure(std::int64_t count) {
    RecoveryKeyedClosure closure;
    for (std::int64_t d = 0; d < count; ++d) {
        const auto start = d * day + 1'000;
        closure.selected.push_back(
            row(std::string(recovery_max_reference_bytes, 'k'), key(start), start, start + 1'000));
        closure.merged.push_back(window(start, start + 1'000));
    }
    return closure;
}
// R07 (K05R): K05's 4,054 rows, gap Unknown so Freeze only, legacy preview.
RecoveryKeyedPreview k05r_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1, "D", "E", legacy_of(in.original), k05_closure(4'054), {},
            {Choice::Freeze}};
}
// R03: K08's input without the deadline selects S and S2 [7,200, 7,700). Count runs
// 0-2,000, 6,000-7,200 and 7,700-8,000 (Main 3,500 spent), then Grace, still Active, so
// all four edges apply (r3 l.141, l.161-162). The test first replays it unchanged.
RecoveryKeyedPreview two_key_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{{},
                                 {s_row, row("S2", key(7'200), 7'200, 7'700)},
                                 {window(2'000, 6'000), window(7'200, 7'700)}},
            {{at(2'000), entered}, {at(6'000), left}, {at(7'200), entered}, {at(7'700), left}},
            {Choice::Freeze, Choice::CountElapsed}};
}

// A baseline whose every input is valid: record, snapshot, command and authorization all
// bound to record "record", Review pending, decision observed at 9,000.
struct Ctx {
    Fixture f;
    RecoveryKeyedInput input;
    RecoveryKeyedRecord record;
    RecoveryKeyedReviewSnapshot snapshot;
    RecoveryKeyedReviewCommand command;
    RecoveryKeyedReviewAccess access;

    RecoveryKeyedReviewAuthorization &auth() {
        return std::get<RecoveryKeyedReviewAuthorization>(access);
    }
    void echo() {
        auth().authorization.command = command.command;
        auth().record = command.expected_record;
    }
    void rebind(RecoveryKeyedRecordRef ref) {
        record.ref = snapshot.record = command.expected_record = ref;
        echo();
    }
};
Ctx context(Policy policy, Choice choice = Choice::Freeze, Fixture fixture = {},
            const Builder &build = k01_record) {
    Ctx c{std::move(fixture), {}, {}, {}, {}, RecoveryReviewAccessRefusal::Denied};
    c.f.policy = policy;
    c.input = c.f.input();
    c.record = {{"record", recovery_keyed_version_v1}, build(c.input)};
    c.snapshot = {{"episode",
                   "L",
                   "F",
                   {"rev", {c.record.preview.preview.freeze.timer, 0, nullopt, c.f.config}},
                   {.reasons = {PauseReason::RecoveryReview}},
                   {"o-decision", at(9'000)}},
                  c.record.ref};
    c.command = {{"op", "episode", "rev", "F", choice, nullopt, "reviewed"}, c.record.ref};
    c.access = RecoveryKeyedReviewAuthorization{
        {c.command.command, "rev", "o-decision", "actor", "perm", nullopt}, c.record.ref};
    return c;
}
// K03 episode: K02 with 16,384 retained keys, configured Count, record from oracle K03.
Ctx k03(Choice choice = Choice::Freeze) {
    return context(Policy::CountElapsed, choice, k02(16'384), k03_record_for(Policy::CountElapsed));
}

auto replay(Ctx &c) { return replay_keyed_downtime_recovery(c.input, c.record); }
auto wait_on(Ctx &c) { return observe_keyed_recovery_review_wait(c.input, c.record, c.snapshot); }
auto resolve(Ctx &c) {
    return resolve_keyed_recovery_review(c.input, c.record, c.snapshot, c.command, c.access);
}
void refuses_replay(Ctx &c, Want w) { expect_refused<RecoveryKeyedReplayRefusal>(replay(c), w); }
void refuses_wait(Ctx &c, Want w) { expect_refused<RecoveryKeyedWaitRefusal>(wait_on(c), w); }
// An original input already in Review is StaleReview in resolve (header l.292-293).
void refuses_resolve(Ctx &c, Want w) {
    expect_refused<RecoveryKeyedReviewRefusal>(
        resolve(c), w == Want::ReviewAlreadyPending ? Want::StaleReview : w);
}

struct Case {
    std::string name;
    std::function<void(Ctx &)> fault;
    Want want;
};
std::vector<Case> caller_input_faults() {
    std::vector<Case> cases;
    for (const auto &input : input_faults())
        cases.push_back(
            {input.name, [fault = input.fault](Ctx &c) { fault(c.f, c.input); }, input.want});
    return cases;
}
const RecoveryTransition finished{TimerTransition::Finished, at(8'500),
                                  RecoveryTransitionBasis::ObservedUtc};
const RecoveryProgressSlice slice{at(8'000), 1};
DowntimeRecoveryPreview &pv(Ctx &c) { return c.record.preview.preview; }
RecoveryKeyedClosure &rows(Ctx &c) {
    return std::get<RecoveryKeyedClosure>(c.record.preview.keyed);
}
// The stored record (header l.43-52, l.177-180, l.221-223).
std::vector<Case> record_faults() {
    return {
        {"16,385 selected rows",
         [](Ctx &c) { rows(c).selected.resize(16'385, rows(c).selected.at(0)); }, Want::InputLimit},
        {"16,385 merged windows",
         [](Ctx &c) { rows(c).merged.resize(16'385, rows(c).merged.at(0)); }, Want::InputLimit},
        {"three admitted choices",
         [](Ctx &c) { c.record.preview.admitted_choices.push_back(Choice::Freeze); },
         Want::InputLimit},
        {"five Freeze transitions",
         [](Ctx &c) {
             c.record.preview.preview.freeze.transitions.assign(
                 5, {TimerTransition::Finished, at(8'500), RecoveryTransitionBasis::ObservedUtc});
         },
         Want::InputLimit},
        {"record_ref over the reference limit", [](Ctx &c) { c.record.ref.record_ref = long_ref; },
         Want::InputLimit},
        {"row schedule_ref over the reference limit",
         [](Ctx &c) { rows(c).selected.at(0).schedule_ref = long_ref; }, Want::InputLimit},
        {"preview over 16 MiB: 4,100 rows of 4,096-byte refs",
         [](Ctx &c) {
             auto wide = rows(c).selected.at(0);
             wide.schedule_ref.assign(recovery_max_reference_bytes, 'r');
             rows(c).selected.assign(4'100, wide);
         },
         Want::InputLimit},
        // R1133I9-4 (1133.41 (2)): an empty stored record_ref is InvalidInput.
        {"empty record_ref", [](Ctx &c) { c.record.ref.record_ref.clear(); }, Want::InvalidInput},
        {"record ref version 0", [](Ctx &c) { c.record.ref.version = 0; }, Want::UnknownVersion},
        {"record ref version 2", [](Ctx &c) { c.record.ref.version = 2; }, Want::UnknownVersion},
        {"preview version 2", [](Ctx &c) { c.record.preview.version = 2; }, Want::UnknownVersion},
        {"preview version 0", [](Ctx &c) { c.record.preview.version = 0; }, Want::UnknownVersion},
        // V1133T2b-1, l.44-45: retained plus selected rows share one ceiling; each fits alone.
        {"16,384 retained rows beside one selected row",
         [](Ctx &c) { rows(c).retained.assign(16'384, s_row); }, Want::InputLimit},
        {"selected row run Second",
         [](Ctx &c) { rows(c).selected.at(0).occurrence.run = ScheduleFoldRun::Second; },
         Want::RecordMismatch},
        // R1133T2b-2, l.44-46 and l.48-49: the bounds cover retained rows and every proposal.
        {"16,385 retained rows", [](Ctx &c) { rows(c).retained.assign(16'385, s_row); },
         Want::InputLimit},
        {"retained row ref over the reference limit",
         [](Ctx &c) { rows(c).retained.push_back(row(long_ref, key(-day), -day, 1'000 - day)); },
         Want::InputLimit},
        {"five Count transitions",
         [](Ctx &c) { c.record.preview.preview.count_elapsed->transitions.assign(5, finished); },
         Want::InputLimit},
        {"hold with five transitions",
         [](Ctx &c) {
             auto &p = c.record.preview.preview;
             if (!p.review_hold)
                 p.review_hold = p.freeze;
             p.review_hold->transitions.assign(5, finished);
         },
         Want::InputLimit},
        // R1133T2b-1, l.221-223: every ordered field and explicit tag is compared.
        {"record basis checkpoint_ref",
         [](Ctx &c) { c.record.preview.preview.basis.checkpoint_ref = "C2"; },
         Want::RecordMismatch},
        {"record policy tag",
         [](Ctx &c) {
             c.record.preview.preview.policy =
                 c.f.policy == Policy::Freeze ? Policy::Review : Policy::Freeze;
         },
         Want::RecordMismatch},
        {"record deadline tag",
         [](Ctx &c) {
             c.record.preview.preview.deadline_at_restart = RecoveryDeadlineStatus::Unknown;
         },
         Want::RecordMismatch},
        {"record gap tag",
         [](Ctx &c) { c.record.preview.preview.gap_unavailable = RecoveryGapUnavailable::Unknown; },
         Want::RecordMismatch},
        {"record schedule tag",
         [](Ctx &c) {
             c.record.preview.preview.schedule_unavailable = RecoveryScheduleUnavailable::Coverage;
         },
         Want::RecordMismatch},
        {"record Freeze Main",
         [](Ctx &c) { ++c.record.preview.preview.freeze.timer.main_remaining_ms; },
         Want::RecordMismatch},
        {"record Freeze pause",
         [](Ctx &c) { c.record.preview.preview.freeze.pause.reasons.insert(PauseReason::Manual); },
         Want::RecordMismatch},
        {"record hold presence",
         [](Ctx &c) {
             auto &p = c.record.preview.preview;
             if (p.review_hold)
                 p.review_hold.reset();
             else
                 p.review_hold = p.freeze;
         },
         Want::RecordMismatch},
        {"record Count tag", [](Ctx &c) { c.record.preview.preview.count_elapsed.reset(); },
         Want::RecordMismatch},
        {"record Count Grace",
         [](Ctx &c) { ++c.record.preview.preview.count_elapsed->timer.grace_remaining_ms; },
         Want::RecordMismatch},
        {"record trace entry added",
         [](Ctx &c) { c.record.preview.count_schedule_trace.push_back({at(7'000), entered}); },
         Want::RecordMismatch},
        {"record merged window", [](Ctx &c) { rows(c).merged.at(0).end_utc_ms += 1; },
         Want::RecordMismatch},
        {"record rows reordered (two-key record)",
         [](Ctx &c) {
             Fixture two;
             two.add("S2", 7'200, 500);
             c = context(c.f.policy, *c.command.command.choice, two, two_key_record);
             std::swap(rows(c).selected[0], rows(c).selected[1]);
         },
         Want::RecordMismatch},
        // V1133T2b-2 and the class sweep (l.221-223): every remaining field, one at a time.
        {"record epoch_ref", [](Ctx &c) { c.record.preview.epoch_ref = "E2"; },
         Want::RecordMismatch},
        {"record delivery_basis_ref", [](Ctx &c) { c.record.preview.delivery_basis_ref = "D2"; },
         Want::RecordMismatch},
        {"record basis timer_lineage", [](Ctx &c) { pv(c).basis.timer_lineage = "L2"; },
         Want::RecordMismatch},
        {"record basis configuration_revision",
         [](Ctx &c) { pv(c).basis.configuration_revision = "R2"; }, Want::RecordMismatch},
        {"record basis facts_bundle_ref", [](Ctx &c) { pv(c).basis.facts_bundle_ref = "F2"; },
         Want::RecordMismatch},
        {"record Freeze transition", [](Ctx &c) { pv(c).freeze.transitions.push_back(finished); },
         Want::RecordMismatch},
        {"record Freeze progression", [](Ctx &c) { pv(c).freeze.progression.push_back(slice); },
         Want::RecordMismatch},
        {"record Count pause",
         [](Ctx &c) { pv(c).count_elapsed->pause.reasons.insert(PauseReason::Manual); },
         Want::RecordMismatch},
        {"record Count transition",
         [](Ctx &c) { pv(c).count_elapsed->transitions.at(0).utc = at(1); }, Want::RecordMismatch},
        {"record Count progression",
         [](Ctx &c) { pv(c).count_elapsed->progression.push_back(slice); }, Want::RecordMismatch},
        {"record hold timer",
         [](Ctx &c) {
             if (!pv(c).review_hold)
                 pv(c).review_hold = pv(c).freeze; // absent hold: presence differs too
             ++pv(c).review_hold->timer.main_remaining_ms;
         },
         Want::RecordMismatch},
        {"record outcome tag",
         [](Ctx &c) {
             c.record.preview.keyed =
                 RecoveryKeyedUnavailability{Keyed::ReconstructionLimit, at(0)};
         },
         Want::RecordMismatch},
        {"record selected row ref", [](Ctx &c) { rows(c).selected.at(0).schedule_ref = "S9"; },
         Want::RecordMismatch},
        {"record selected row window",
         [](Ctx &c) { rows(c).selected.at(0).original.start_utc_ms += 1; }, Want::RecordMismatch},
        {"record selected row stop", [](Ctx &c) { rows(c).selected.at(0).stopped_at = at(3'000); },
         Want::RecordMismatch},
        {"record retained row added",
         [](Ctx &c) { rows(c).retained.push_back(row("U", key(-day), -day, 1'000 - day)); },
         Want::RecordMismatch},
        {"record admitted choices reordered (both stay admitted)",
         [](Ctx &c) {
             auto &choices = c.record.preview.admitted_choices;
             std::swap(choices.at(0), choices.at(1));
         },
         Want::RecordMismatch},
        {"record trace entry instant",
         [](Ctx &c) { c.record.preview.count_schedule_trace.at(0).utc = at(2'001); },
         Want::RecordMismatch}};
}
// The Review snapshot (header l.35-41, l.244-247).
std::vector<Case> snapshot_faults() {
    return {{"snapshot record other than record.ref",
             [](Ctx &c) { c.snapshot.record.record_ref = "other"; }, Want::RecordMismatch},
            {"snapshot record ref over the reference limit",
             [](Ctx &c) { c.snapshot.record.record_ref = long_ref; }, Want::InputLimit},
            {"snapshot episode over the reference limit",
             [](Ctx &c) { c.snapshot.review.episode_ref = long_ref; }, Want::InputLimit},
            {"empty snapshot episode", [](Ctx &c) { c.snapshot.review.episode_ref.clear(); },
             Want::InvalidInput},
            // R1133T2b-14 (1133.14): caller RecordRef versions, before access (l.177-179, l.203).
            {"snapshot record version 2", [](Ctx &c) { c.snapshot.record.version = 2; },
             Want::UnknownVersion},
            {"empty snapshot record ref", [](Ctx &c) { c.snapshot.record.record_ref.clear(); },
             Want::InvalidInput}, // R1133I9-4 (1133.40)
            {"snapshot without RecoveryReview", [](Ctx &c) { c.snapshot.review.pause = {}; },
             Want::NoReviewPending}};
}
// Wait-only binding to the admitted record (header l.244-247).
std::vector<Case> wait_binding_faults() {
    return {{"snapshot lineage L2", [](Ctx &c) { c.snapshot.review.timer_lineage = "L2"; },
             Want::RecordMismatch},
            {"snapshot facts F2", [](Ctx &c) { c.snapshot.review.facts_bundle_ref = "F2"; },
             Want::RecordMismatch}};
}
// R1133T2b-13: a Freeze-policy record has no Review hold: StaleReview (downtime_recovery.cpp
// l.688).
void without_hold(Ctx &c) { c = context(Policy::Freeze, *c.command.command.choice); }
// Resolve faults (header l.288-295 and the legacy rules it keeps).
std::vector<Case> resolve_faults() {
    return {{"access Denied", [](Ctx &c) { c.access = RecoveryReviewAccessRefusal::Denied; },
             Want::AccessDenied},
            {"access Unknown", [](Ctx &c) { c.access = RecoveryReviewAccessRefusal::Unknown; },
             Want::AccessUnknown},
            {"empty actor", [](Ctx &c) { c.auth().authorization.actor_ref.clear(); },
             Want::InvalidInput},
            {"empty operation",
             [](Ctx &c) {
                 c.command.command.operation_ref.clear();
                 c.echo();
             },
             Want::InvalidInput},
            {"operation over the reference limit",
             [](Ctx &c) {
                 c.command.command.operation_ref = long_ref;
                 c.echo();
             },
             Want::InputLimit},
            {"command record ref over the reference limit",
             [](Ctx &c) {
                 c.command.expected_record.record_ref = long_ref;
                 c.echo();
             },
             Want::InputLimit},
            // R1133T2b-9: each fault only in the command or only in the authorization, never
            // echoed, so each call's own bounds and validation must refuse it (header l.35-41;
            // legacy charge(command) l.150, charge(access) l.161, validate(command) l.353).
            {"operation over the reference limit, command only",
             [](Ctx &c) { c.command.command.operation_ref = long_ref; }, Want::InputLimit},
            {"operation over the reference limit, authorization only",
             [](Ctx &c) { c.auth().authorization.command.operation_ref = long_ref; },
             Want::InputLimit},
            {"command record ref over the reference limit, command only",
             [](Ctx &c) { c.command.expected_record.record_ref = long_ref; }, Want::InputLimit},
            {"empty operation, command only",
             [](Ctx &c) { c.command.command.operation_ref.clear(); }, Want::InvalidInput},
            // R1133T2b-10: the current timer moved since the hold (legacy consistent_hold,
            // downtime_recovery.cpp l.632-641, applied at l.711; header l.294).
            {"command record version 2", [](Ctx &c) { c.command.expected_record.version = 2; },
             Want::UnknownVersion},
            {"authorization record version 2", [](Ctx &c) { c.auth().record.version = 2; },
             Want::UnknownVersion},
            {"record without a Review hold", without_hold, Want::StaleReview},
            {"snapshot timer moved since the hold",
             [](Ctx &c) { --c.snapshot.review.current.values.timer.main_remaining_ms; },
             Want::StaleReview},
            {"authorization record ref over the reference limit",
             [](Ctx &c) { c.auth().record.record_ref = long_ref; }, Want::InputLimit},
            {"command record other",
             [](Ctx &c) {
                 c.command.expected_record.record_ref = "other";
                 c.echo();
             },
             Want::StaleReview},
            // R1133T2b-3, l.291-293: the command alone names another record.
            {"command record other, authorization correct",
             [](Ctx &c) { c.command.expected_record.record_ref = "other"; }, Want::StaleReview},
            {"authorization record other", [](Ctx &c) { c.auth().record.record_ref = "other"; },
             Want::StaleReview},
            // R1133I9-4 (1133.40): each empty record ref only where it is, never echoed.
            {"empty command record ref, command only",
             [](Ctx &c) { c.command.expected_record.record_ref.clear(); }, Want::InvalidInput},
            {"empty authorization record ref", [](Ctx &c) { c.auth().record.record_ref.clear(); },
             Want::InvalidInput},
            {"stale revision",
             [](Ctx &c) {
                 c.command.command.expected_revision = "rev-old";
                 c.echo();
             },
             Want::StaleReview},
            {"snapshot lineage L2", [](Ctx &c) { c.snapshot.review.timer_lineage = "L2"; },
             Want::StaleReview},
            {"no choice",
             [](Ctx &c) {
                 c.command.command.choice.reset();
                 c.echo();
             },
             Want::ChoiceUnavailable},
            {"deadline unknown at decision",
             [](Ctx &c) {
                 c.snapshot.review.current.values.config.hard_end_utc_ms = t0 + 20'000;
                 c.snapshot.review.observed_at.utc.reset();
             },
             Want::DeadlineUnknown},
            {"deadline reached at decision",
             [](Ctx &c) { c.snapshot.review.current.values.config.hard_end_utc_ms = t0 + 9'000; },
             Want::WaitObservationRequired},
            {"correction without correction access",
             [](Ctx &c) {
                 c.command.command.correction = TimerSignedDelta{1'000, nullopt};
                 c.echo();
             },
             Want::CorrectionUnavailable}};
}
std::vector<Case> joined(std::vector<std::vector<Case>> groups) {
    std::vector<Case> all;
    for (auto &group : groups)
        all.insert(all.end(), group.begin(), group.end());
    return all;
}

// ---- R: durable replay ----

TEST(DowntimeRecoveryKeyedRecords, R01ReplayReturnsEqualPreview) {
    auto c = context(Policy::CountElapsed);
    const auto result = replay(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(result));
    expect_same(std::get<RecoveryKeyedPreview>(result), c.record.preview);
}

TEST(DowntimeRecoveryKeyedRecords, R02UnavailableRecordReplaysAcrossReboot) {
    auto c = k03();
    const auto result = replay(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(result));
    expect_same(std::get<RecoveryKeyedPreview>(result), c.record.preview);
    EXPECT_FALSE(std::get<RecoveryKeyedPreview>(result).preview.count_elapsed);
}

TEST(DowntimeRecoveryKeyedRecords, R03AnyRecordDifferenceIsMismatch) {
    const std::vector<std::function<void(RecoveryKeyedPreview &)>> edits{
        [](auto &p) {
            std::get<RecoveryKeyedClosure>(p.keyed).selected.at(0).occurrence.run =
                ScheduleFoldRun::Second;
        },
        [](auto &p) { p.count_schedule_trace.push_back({at(7'000), entered}); },
        [](auto &p) { p.preview.count_elapsed.reset(); }};
    for (std::size_t i = 0; i < edits.size(); ++i) {
        SCOPED_TRACE(i);
        auto c = context(Policy::CountElapsed);
        edits[i](c.record.preview);
        refuses_replay(c, Want::RecordMismatch);
    }
    Fixture two;
    two.add("S2", 7'200, 500);
    auto c = context(Policy::CountElapsed, Choice::Freeze, two, two_key_record);
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replay(c))); // unchanged control
    auto &selected = rows(c).selected;
    std::swap(selected[0], selected[1]);
    refuses_replay(c, Want::RecordMismatch);
}

TEST(DowntimeRecoveryKeyedRecords, R04UnknownRecordVersion) {
    auto ref = context(Policy::CountElapsed);
    ref.record.ref.version = 2;
    refuses_replay(ref, Want::UnknownVersion);
    auto preview = context(Policy::CountElapsed);
    preview.record.preview.version = 2;
    refuses_replay(preview, Want::UnknownVersion);
}

TEST(DowntimeRecoveryKeyedRecords, R05OriginalInputAlreadyInReview) {
    auto c = context(Policy::CountElapsed);
    c.input.original.pause.reasons = {PauseReason::RecoveryReview};
    refuses_replay(c, Want::ReviewAlreadyPending);
    refuses_wait(c, Want::ReviewAlreadyPending);
    expect_refused<RecoveryKeyedReviewRefusal>(resolve(c), Want::StaleReview);
}

TEST(DowntimeRecoveryKeyedRecords, R06OversizedStoredRecordWithBoundedInput) {
    const std::vector<std::function<void(Ctx &)>> oversized{
        [](Ctx &c) { rows(c).selected.at(0).schedule_ref = long_ref; },
        [](Ctx &c) { c.record.ref.record_ref = long_ref; },
        [](Ctx &c) { rows(c).selected.resize(16'385, rows(c).selected.at(0)); }};
    for (std::size_t i = 0; i < oversized.size(); ++i) {
        SCOPED_TRACE(i);
        auto c = context(Policy::CountElapsed);
        oversized[i](c);
        refuses_replay(c, Want::InputLimit);
        refuses_wait(c, Want::InputLimit);
        refuses_resolve(c, Want::InputLimit);
    }
}

// K05R: K05 under Review (its hold adds 25 bytes; preview part 16,775,520).
Ctx k05r() {
    auto c = context(Policy::Review, Choice::Freeze, k05(4'053), k05r_record);
    c.rebind({std::string(recovery_max_reference_bytes, 'r'), recovery_keyed_version_v1});
    return c;
}

TEST(DowntimeRecoveryKeyedRecords, R07FittingPreviewWithMaximumRecordRefReplays) {
    auto c = k05r();
    ASSERT_TRUE(c.record.preview.preview.review_hold);
    EXPECT_EQ(c.record.preview.preview.review_hold->pause.reasons,
              (PauseReasons{PauseReason::Schedule, PauseReason::RecoveryReview}));
    const auto replayed = replay(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replayed));
    expect_same(std::get<RecoveryKeyedPreview>(replayed), c.record.preview);
    const auto waited = wait_on(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(waited));
    const auto legacy = observe_recovery_review_wait(c.snapshot.review);
    ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(legacy));
    expect_proposal(std::get<RecoveryReviewWait>(waited).held,
                    std::get<RecoveryReviewWait>(legacy).held);
    const auto resolved = resolve(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolved));
    const auto &resolution = std::get<RecoveryKeyedReviewResolution>(resolved);
    EXPECT_EQ(resolution.record, c.record.ref);
    expect_proposal(resolution.resolution.selected_at_restart, c.record.preview.preview.freeze);
}

TEST(DowntimeRecoveryKeyedRecords, R08Stored4055RowClosureStaysRefused) {
    auto c = k05r();
    rows(c) = k05_closure(4'055);
    c.rebind({"x", recovery_keyed_version_v1});
    refuses_replay(c, Want::InputLimit);
    refuses_wait(c, Want::InputLimit);
    refuses_resolve(c, Want::InputLimit);
}

// ---- W: Review wait ----

TEST(DowntimeRecoveryKeyedRecords, W01WaitAfterReplayEqualsLegacyWait) {
    auto c = k03();
    c.snapshot.review.observed_at = {"o-wait", at(6'000)};
    const auto waited = wait_on(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(waited));
    const auto legacy = observe_recovery_review_wait(c.snapshot.review);
    ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(legacy));
    EXPECT_EQ(std::get<RecoveryReviewWait>(waited).deadline,
              std::get<RecoveryReviewWait>(legacy).deadline);
    expect_proposal(std::get<RecoveryReviewWait>(waited).held,
                    std::get<RecoveryReviewWait>(legacy).held);
    expect_timer(std::get<RecoveryReviewWait>(waited).held.timer, main_at(3'500));
}

TEST(DowntimeRecoveryKeyedRecords, W02WaitRefusalsAndSnapshotBinding) {
    for (const auto &fault :
         joined({{snapshot_faults().at(0), snapshot_faults().back()}, wait_binding_faults()})) {
        SCOPED_TRACE(fault.name);
        auto c = k03();
        fault.fault(c);
        refuses_wait(c, fault.want);
    }
}

// ---- V: keyed resolution ----

TEST(DowntimeRecoveryKeyedRecords, V01CountNotAdmittedForKeyedOnlyEpisode) {
    auto c = k03(Choice::CountElapsed);
    refuses_resolve(c, Want::ChoiceUnavailable);
}

TEST(DowntimeRecoveryKeyedRecords, V02AuthorizedFreezeOnKeyedOnlyEpisode) {
    auto c = k03();
    const auto result = resolve(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(result));
    const auto &resolution = std::get<RecoveryKeyedReviewResolution>(result);
    EXPECT_EQ(resolution.record, (RecoveryKeyedRecordRef{"record", recovery_keyed_version_v1}));
    // R1133T2b-5: the record's whole Freeze (pause {}, not the legacy {Schedule}; r3 l.156).
    expect_proposal(resolution.resolution.selected_at_restart, c.record.preview.preview.freeze);
    expect_timer(resolution.resolution.selected_at_restart.timer, main_at(3'500));
    EXPECT_TRUE(resolution.resolution.selected_at_restart.progression.empty());
    expect_timer(resolution.resolution.resolved.timer, main_at(3'500));
    expect_pause(resolution.resolution.pause, {});
}

TEST(DowntimeRecoveryKeyedRecords, V03AuthorityBinding) {
    auto record = k03();
    record.auth().record.record_ref = "other";
    refuses_resolve(record, Want::StaleReview);
    auto revision = k03();
    revision.command.command.expected_revision = "rev-old";
    revision.echo();
    refuses_resolve(revision, Want::StaleReview);
}

// Header l.288-290: a denied or unknown caller gets no stored-record refusal.
TEST(DowntimeRecoveryKeyedRecords, V04NoStoredRecordRefusalWithoutAuthority) {
    const std::vector<std::function<void(Ctx &)>> stored{
        [](Ctx &c) {
            std::get<RecoveryKeyedUnavailability>(c.record.preview.keyed).reason = Keyed::Source;
        },
        [](Ctx &c) { c.record.ref.version = 2; },     // l.201-206, l.179-180
        [](Ctx &c) { c.record.preview.version = 2; }, // l.165-166, l.179-180 (V1133T2b-3)
        [](Ctx &c) {
            c.record.preview.keyed =
                RecoveryKeyedClosure{{}, {row(long_ref, key(2'000), 2'000, 6'000)}, {}};
        },
        [](Ctx &c) { c.record.ref.record_ref = long_ref; },
        [](Ctx &c) {
            c.record.preview.keyed =
                RecoveryKeyedClosure{{}, std::vector<RecoveryKeyedRow>(16'385, s_row), {}};
        },
        [](Ctx &c) { c.record.ref.record_ref.clear(); }}; // R1133I9-4, 1133.41 (2)
    for (const auto choice : {Choice::Freeze, Choice::CountElapsed})
        for (const auto refusal :
             {RecoveryReviewAccessRefusal::Denied, RecoveryReviewAccessRefusal::Unknown})
            for (std::size_t i = 0; i < stored.size(); ++i) {
                SCOPED_TRACE(testing::Message() << static_cast<int>(choice) << " / "
                                                << static_cast<int>(refusal) << " / " << i);
                auto c = k03(choice);
                stored[i](c);
                c.access = refusal;
                refuses_resolve(c, refusal == RecoveryReviewAccessRefusal::Denied
                                       ? Want::AccessDenied
                                       : Want::AccessUnknown);
            }
}

TEST(DowntimeRecoveryKeyedRecords, V05CountResolutionWithoutSchedule) {
    Fixture f;
    f.schedules.clear();
    f.delivered.clear();
    f.timer = main_at(9'000);
    f.restart = 4'000;
    auto c = context(Policy::Review, Choice::CountElapsed, std::move(f), k09_record);
    expect_timer(c.record.preview.preview.freeze.timer, main_at(9'000));
    const auto waited = wait_on(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(waited));
    expect_timer(std::get<RecoveryReviewWait>(waited).held.timer, main_at(9'000));
    const auto result = resolve(c);
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(result));
    expect_timer(std::get<RecoveryKeyedReviewResolution>(result).resolution.resolved.timer,
                 main_at(5'000));
}

TEST(DowntimeRecoveryKeyedRecords, V06RecordBindingInResolve) {
    auto command = k03();
    command.command.expected_record.record_ref = "other";
    command.echo();
    refuses_resolve(command, Want::StaleReview);
    auto snapshot = k03();
    snapshot.snapshot.record.record_ref = "other";
    refuses_resolve(snapshot, Want::RecordMismatch);
}

// ---- S: refusal sweep (clause coverage: the T2b refusal sweep in the pull request) ----

TEST(DowntimeRecoveryKeyedRecords, S1ReplayRefusalsForEveryPolicy) {
    for (const auto policy : policies) {
        auto base = context(policy);
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replay(base)));
        for (const auto &fault : joined({caller_input_faults(), record_faults()})) {
            SCOPED_TRACE(testing::Message()
                         << fault.name << ", policy " << static_cast<int>(policy));
            auto c = context(policy);
            fault.fault(c);
            refuses_replay(c, fault.want);
        }
    }
}

TEST(DowntimeRecoveryKeyedRecords, S2WaitRefusalsForEveryPolicy) {
    for (const auto policy : policies) {
        auto base = context(policy);
        ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(wait_on(base)));
        for (const auto &fault : joined({caller_input_faults(), record_faults(), snapshot_faults(),
                                         wait_binding_faults()})) {
            SCOPED_TRACE(testing::Message()
                         << fault.name << ", policy " << static_cast<int>(policy));
            auto c = context(policy);
            fault.fault(c);
            refuses_wait(c, fault.want);
        }
    }
}

// Resolution needs a Review hold, so the policy is Review; every choice value runs.
TEST(DowntimeRecoveryKeyedRecords, S3ResolveRefusalsForEveryChoice) {
    for (const auto choice : {Choice::Freeze, Choice::CountElapsed}) {
        auto base = context(Policy::Review, choice);
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(base)));
        for (const auto &fault : joined(
                 {caller_input_faults(), record_faults(), snapshot_faults(), resolve_faults()})) {
            SCOPED_TRACE(testing::Message()
                         << fault.name << ", choice " << static_cast<int>(choice));
            auto c = context(Policy::Review, choice);
            fault.fault(c);
            refuses_resolve(c, fault.want);
        }
        auto denied = context(Policy::Review, choice);
        denied.command.command.correction = TimerSignedDelta{1'000, nullopt};
        denied.echo();
        denied.auth().authorization.correction_access =
            TimerEditorialAccess{TimerEditorialAccessState::denied, nullopt};
        const auto result = resolve(denied);
        ASSERT_TRUE(std::holds_alternative<RecoveryCorrectionRefusal>(result));
        EXPECT_EQ(std::get<RecoveryCorrectionRefusal>(result).editorial_disposition,
                  TimerEditorialDisposition::access_denied);
    }
}

// Pairwise order where header l.177-182 and l.244-247 state it.
TEST(DowntimeRecoveryKeyedRecords, S4RefusalOrder) {
    auto version = context(Policy::Review);
    version.input.version = 2;
    version.access = RecoveryReviewAccessRefusal::Denied;
    refuses_resolve(version, Want::UnknownVersion);
    auto stored = context(Policy::Review);
    stored.record.ref.record_ref = long_ref;
    stored.record.ref.version = 2;
    refuses_replay(stored, Want::InputLimit);
    auto mismatch = context(Policy::Review);
    mismatch.record.preview.version = 2;
    rows(mismatch).selected.at(0).occurrence.run = ScheduleFoldRun::Second;
    refuses_replay(mismatch, Want::UnknownVersion);
    for (const auto policy : policies) {
        SCOPED_TRACE(testing::Message() << "policy " << static_cast<int>(policy));
        auto binding = context(policy);
        binding.snapshot.review.timer_lineage = "L2";
        binding.snapshot.review.pause = {};
        refuses_wait(binding, Want::RecordMismatch);
    }
}

// R1133T2b-1: the unavailability reason and frontier are compared (l.221-223), in replay,
// wait and authorized resolve; the resolve control (access granted) also backs V04 case 0.
// K03 admits only Freeze, so a CountElapsed command would add a second fault.
TEST(DowntimeRecoveryKeyedRecords, S5UnavailabilityFieldsAreCompared) {
    const std::vector<std::function<void(RecoveryKeyedUnavailability &)>> edits{
        [](auto &u) { u.reason = Keyed::Source; }, [](auto &u) { u.last_proved_frontier = at(1); }};
    for (const auto policy : policies) {
        auto base = context(policy, Choice::Freeze, k02(16'384), k03_record_for(policy));
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replay(base)));
        for (std::size_t i = 0; i < edits.size(); ++i) {
            SCOPED_TRACE(testing::Message() << "policy " << static_cast<int>(policy) << " / " << i);
            auto c = context(policy, Choice::Freeze, k02(16'384), k03_record_for(policy));
            edits[i](std::get<RecoveryKeyedUnavailability>(c.record.preview.keyed));
            refuses_replay(c, Want::RecordMismatch);
            refuses_wait(c, Want::RecordMismatch);
            if (policy != Policy::Freeze) // resolution needs the Review hold
                refuses_resolve(c, Want::RecordMismatch);
        }
    }
}

// R1133T2b-6: oracle R07 states the K05R preview's fixed part (68, including the hold) and
// rows (16,775,452). One extra selected row of ref length L adds L + 26: L = 1,670 reaches
// exactly 16,777,216 and passes the bounds (then mismatches), L = 1,671 is InputLimit.
TEST(DowntimeRecoveryKeyedRecords, S6StoredPreviewChargesFixedFieldsAndHold) {
    for (const auto &[length, want] : {std::pair{std::size_t{1'670}, Want::RecordMismatch},
                                       std::pair{std::size_t{1'671}, Want::InputLimit}}) {
        SCOPED_TRACE(length);
        auto c = context(Policy::Review, Choice::Freeze, k05(4'053), k05r_record);
        rows(c).selected.push_back(row(std::string(length, 'k'), key(-day), -day, 1'000 - day));
        refuses_replay(c, want);
        refuses_wait(c, want);
        refuses_resolve(c, want);
    }
}

// ---- T2d: leaf-level mismatch table (advisor 1133.10) ----
// One isolated single-leaf edit per equality-reachable leaf of RecoveryKeyedRecord,
// enumerated by hand from the header structs (downtime_recovery_keyed.hpp,
// downtime_recovery.hpp, pause_policy.hpp, timer_lifecycle.hpp, recurring_schedule.hpp),
// never from implementation code. Leaf list: the T2d leaf table in the pull request.
// Every edit must give RecordMismatch (l.221-223) in replay and wait for each applicable
// policy, and in authorized resolve for each admitted choice under Review.

// K08 (oracle row): S plus S2 at 7,200, deadline 7,000, so Freeze, Count and the Review
// hold all carry HardEndReached/Finished transitions and Count carries progression. Closure
// is K08's literal; trace [Entered 2,000, Left 6,000] (both edges before D, r3 l.161-162).
Fixture k08() {
    Fixture f;
    f.add("S2", 7'200, 500);
    f.config.hard_end_utc_ms = t0 + 7'000;
    return f;
}
RecoveryKeyedPreview k08_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{{}, {s_row}, {window(2'000, 6'000)}},
            {{at(2'000), entered}, {at(6'000), left}},
            {Choice::Freeze, Choice::CountElapsed}};
}
// K13 (oracle row): retained [B stopped, A], selected S, merged [[-1,000, 6,000)], trace
// [Left 6,000], Freeze and Count admitted.
Fixture k13() {
    Fixture f;
    f.add("T", 86'399'000, 3'000, {key(-1'000)});
    f.retained = {{"T", key(-1'000), window(-1'000, 2'000), nullopt},
                  {"U", key(-60'000), window(-60'000, 60'000), at(-60'000)}};
    f.pause = {.reasons = {PauseReason::Schedule}};
    f.delivery.retained_delivery_keys = 2;
    return f;
}
RecoveryKeyedPreview k13_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{{row("U", key(-60'000), -60'000, 60'000, at(-60'000)),
                                  row("T", key(-1'000), -1'000, 2'000)},
                                 {s_row},
                                 {window(-1'000, 6'000)}},
            {{at(6'000), left}},
            {Choice::Freeze, Choice::CountElapsed}};
}
// F with gap Unknown: the gap tag is present, no Count, so no trace and Freeze only (header
// l.171-174); the closure is K01's literal.
Fixture gap_unknown() {
    Fixture f;
    f.gap = false;
    return f;
}
RecoveryKeyedPreview gap_unknown_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{{}, {s_row}, {window(2'000, 6'000)}},
            {},
            {Choice::Freeze}};
}
Fixture two_key() {
    Fixture f;
    f.add("S2", 7'200, 500);
    return f;
}

// R1133T2d-1: F with all three pending durations in the input pause (legacy R02 shape);
// the K01 record keeps them through the legacy preview.
Fixture pending() {
    Fixture f;
    f.pause = {.stream_offline_pending_ms = 100,
               .client_disconnect_pending_ms = 200,
               .stream_unknown_pending_ms = 300,
               .stream_unknown_notice = true};
    return f;
}
// R1133T2d-3, oracle K02 literals: restart 4,000 inside S's window, so Freeze and Count
// carry {Schedule} and the Review hold {Schedule, RecoveryReview}; trace [Entered 2,000].
RecoveryKeyedPreview k02_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{{}, {s_row}, {window(2'000, 6'000)}},
            {{at(2'000), entered}},
            {Choice::Freeze, Choice::CountElapsed}};
}

// R1133T2d-5: F whose checkpoint pause carries Manual, StreamOffline,
// DesignatedClientDisconnected and StreamStatusUnknown (a valid legacy pause). Freeze and
// Count keep them, the hold adds RecoveryReview; K01's closure, trace and choices, as the
// pause neither selects keys nor leaves Active (r3 l.161-162).
Fixture reasons() {
    Fixture f;
    f.pause = {.reasons = {PauseReason::Manual, PauseReason::StreamOffline,
                           PauseReason::DesignatedClientDisconnected,
                           PauseReason::StreamStatusUnknown}};
    return f;
}

enum class Base {
    K08,
    K08Hold,
    K13,
    GapUnknown,
    K03,
    TwoKey,
    Pending,
    PendingHold,
    K02,
    K02Hold,
    Reasons,
    ReasonsHold
};
const std::vector<Base> all_bases{Base::K08, Base::K08Hold, Base::K13,     Base::GapUnknown,
                                  Base::K03, Base::TwoKey,  Base::Pending, Base::PendingHold,
                                  Base::K02, Base::K02Hold, Base::Reasons, Base::ReasonsHold};
// R1133T2d-6: a fallback episode is a base under configured CountElapsed with the gap
// Unknown, so Count is unavailable and the Review hold is the fallback; its record has no
// trace (l.171-172) and admits Freeze only (l.173-174). K03 and GapUnknown are fallback
// episodes already under CountElapsed.
bool has_fallback(Base base) { return base != Base::K03 && base != Base::GapUnknown; }
std::pair<Fixture, Builder> base_parts(Base base, Policy policy) {
    switch (base) {
    case Base::K08:
    case Base::K08Hold:
        return {k08(), k08_record};
    case Base::K13:
        return {k13(), k13_record};
    case Base::GapUnknown:
        return {gap_unknown(), gap_unknown_record};
    case Base::K03:
        return {k02(16'384), k03_record_for(policy)};
    case Base::TwoKey:
        return {two_key(), two_key_record};
    case Base::Pending:
    case Base::PendingHold:
        return {pending(), k01_record};
    case Base::K02:
    case Base::K02Hold:
        return {k02(0), k02_record};
    case Base::Reasons:
    case Base::ReasonsHold:
        return {reasons(), k01_record};
    }
    return {Fixture{}, k01_record};
}
Ctx base_context(Base base, Policy policy, Choice choice, bool fallback = false) {
    auto [fixture, build] = base_parts(base, policy);
    if (fallback) {
        fixture.gap = false;
        build = [inner = build](const RecoveryKeyedInput &in) {
            auto preview = inner(in);
            preview.count_schedule_trace.clear();
            preview.admitted_choices = {Choice::Freeze};
            return preview;
        };
    }
    return context(policy, choice, std::move(fixture), build);
}
// Leaves a fallback episode cannot carry: Count, its trace, a second admitted choice, and
// the gap tag's presence (already present).
bool fallback_reachable(const std::string &path) {
    for (const char *absent : {"count_elapsed", "count_schedule_trace", "admitted_choices",
                               "gap_unavailable (presence)"})
        if (path.find(absent) != std::string::npos)
            return false;
    return true;
}
// The hold exists only under Review for K08; the other bases run every policy.
std::vector<Policy> policies_for(Base base) {
    // The Review hold exists only under Review for these bases.
    const bool hold = base == Base::K08Hold || base == Base::PendingHold || base == Base::K02Hold ||
                      base == Base::ReasonsHold;
    return hold ? std::vector{Policy::Review} : policies;
}
// V1133T2d-3: K03 and GapUnknown also hold a Review hold under configured CountElapsed
// (the Count fallback), with Freeze admitted; their resolves run under both policies.
std::vector<Policy> resolve_policies_for(Base base) {
    if (base == Base::K03 || base == Base::GapUnknown)
        return {Policy::Review, Policy::CountElapsed};
    return {Policy::Review};
}
std::vector<Choice> choices_for(Base base) {
    if (base == Base::GapUnknown || base == Base::K03)
        return {Choice::Freeze};
    return {Choice::Freeze, Choice::CountElapsed};
}

struct Leaf {
    std::string path;
    Base base;
    std::function<void(RecoveryKeyedPreview &)> edit;
    bool resolve; // false only where the edit would also make the command's choice inadmissible
};
DowntimeRecoveryPreview &legacy(RecoveryKeyedPreview &p) { return p.preview; }
RecoveryKeyedClosure &closure(RecoveryKeyedPreview &p) {
    return std::get<RecoveryKeyedClosure>(p.keyed);
}
// Per RecoveryTimerProposal on base K08 (R1133T2d-4): TimerState 5; PauseState presence of
// each pending duration 3, a Manual reason added 1, the notice 1; transition[0] members 3;
// progression[0] members 2 (`with_progression` false for Freeze and hold, which never carry
// a slice, downtime_recovery.hpp l.113-115). Pending values, same-size reason content and
// vector order are in extra_proposal_leaves().
void proposal_leaves(std::vector<Leaf> &leaves, const std::string &name, Base base,
                     RecoveryTimerProposal &(*at_proposal)(RecoveryKeyedPreview &),
                     bool with_progression) {
    using Edit = std::function<void(RecoveryTimerProposal &)>;
    std::vector<std::pair<std::string, Edit>> edits{
        {"timer.lifecycle",
         [](auto &x) {
             x.timer.lifecycle = x.timer.lifecycle == TimerLifecycle::Active
                                     ? TimerLifecycle::Finished
                                     : TimerLifecycle::Active;
         }},
        {"timer.phase",
         [](auto &x) {
             x.timer.phase = x.timer.phase == CountdownPhase::Main ? CountdownPhase::Grace
                                                                   : CountdownPhase::Main;
         }},
        {"timer.main_remaining_ms", [](auto &x) { ++x.timer.main_remaining_ms; }},
        {"timer.grace_remaining_ms", [](auto &x) { ++x.timer.grace_remaining_ms; }},
        {"timer.awaiting_confirmation",
         [](auto &x) { x.timer.awaiting_confirmation = !x.timer.awaiting_confirmation; }},
        {"pause.reasons", [](auto &x) { x.pause.reasons.insert(PauseReason::Manual); }},
        {"pause.stream_offline_pending_ms", [](auto &x) { x.pause.stream_offline_pending_ms = 5; }},
        {"pause.client_disconnect_pending_ms",
         [](auto &x) { x.pause.client_disconnect_pending_ms = 5; }},
        {"pause.stream_unknown_pending_ms", [](auto &x) { x.pause.stream_unknown_pending_ms = 5; }},
        {"pause.stream_unknown_notice",
         [](auto &x) { x.pause.stream_unknown_notice = !x.pause.stream_unknown_notice; }},
        {"transitions[0].transition",
         [](auto &x) { x.transitions.at(0).transition = TimerTransition::GraceExpired; }},
        {"transitions[0].utc.ms", [](auto &x) { ++x.transitions.at(0).utc.ms; }},
        {"transitions[0].basis", [](auto &x) {
             auto &basis = x.transitions.at(0).basis;
             basis = basis == RecoveryTransitionBasis::ObservedUtc
                         ? RecoveryTransitionBasis::ReconstructedUtc
                         : RecoveryTransitionBasis::ObservedUtc;
         }}};
    if (with_progression) {
        edits.push_back({"progression[0].from.ms", [](auto &x) { ++x.progression.at(0).from.ms; }});
        edits.push_back(
            {"progression[0].elapsed_ms", [](auto &x) { ++x.progression.at(0).elapsed_ms; }});
    }
    for (auto &[member, edit] : edits)
        leaves.push_back({name + "." + member, base,
                          [at_proposal, edit](auto &p) { edit(at_proposal(p)); }, true});
}

using At = RecoveryTimerProposal &(*)(RecoveryKeyedPreview &);
RecoveryTimerProposal &freeze_of(RecoveryKeyedPreview &p) { return p.preview.freeze; }
RecoveryTimerProposal &count_of(RecoveryKeyedPreview &p) { return *p.preview.count_elapsed; }
RecoveryTimerProposal &hold_of(RecoveryKeyedPreview &p) { return *p.preview.review_hold; }

void extra_proposal_leaves(std::vector<Leaf> &leaves) {
    const std::vector<std::tuple<std::string, At, Base, Base, PauseReason>> proposals{
        {"preview.preview.freeze", freeze_of, Base::Pending, Base::K02, PauseReason::Schedule},
        {"preview.preview.count_elapsed", count_of, Base::Pending, Base::K02,
         PauseReason::Schedule},
        {"preview.preview.review_hold", hold_of, Base::PendingHold, Base::K02Hold,
         PauseReason::RecoveryReview}};
    for (const auto &[name, at, pending_base, reason_base, carried] : proposals) {
        // R1133T2d-1: each pending value changes with its presence unchanged.
        leaves.push_back({name + ".pause.stream_offline_pending_ms (value)", pending_base,
                          [at](auto &p) { ++*at(p).pause.stream_offline_pending_ms; }, true});
        leaves.push_back({name + ".pause.client_disconnect_pending_ms (value)", pending_base,
                          [at](auto &p) { ++*at(p).pause.client_disconnect_pending_ms; }, true});
        leaves.push_back({name + ".pause.stream_unknown_pending_ms (value)", pending_base,
                          [at](auto &p) { ++*at(p).pause.stream_unknown_pending_ms; }, true});
        // R1133T2d-3: the carried reason replaced by another value, keeping the set's size.
        for (const auto &[other, label] :
             {std::pair{PauseReason::Manual, "Manual"},
              std::pair{PauseReason::StreamOffline, "StreamOffline"},
              std::pair{PauseReason::DesignatedClientDisconnected, "DesignatedClientDisconnected"},
              std::pair{PauseReason::StreamStatusUnknown, "StreamStatusUnknown"}})
            leaves.push_back({name + ".pause.reasons (carried -> " + label + ")", reason_base,
                              [at, carried, other](auto &p) {
                                  at(p).pause.reasons.erase(carried);
                                  at(p).pause.reasons.insert(other);
                              },
                              true});
    }
    // Freeze and Count carry Schedule only: Schedule -> RecoveryReview keeps the size. The hold
    // also carries Schedule: Schedule -> Manual keeps RecoveryReview and the size.
    for (const auto &[name, at, base, to] :
         std::vector<std::tuple<std::string, At, Base, PauseReason>>{
             {"preview.preview.freeze", freeze_of, Base::K02, PauseReason::RecoveryReview},
             {"preview.preview.count_elapsed", count_of, Base::K02, PauseReason::RecoveryReview},
             {"preview.preview.review_hold", hold_of, Base::K02Hold, PauseReason::Manual}})
        leaves.push_back({name + ".pause.reasons (Schedule -> other)", base,
                          [at, to](auto &p) {
                              at(p).pause.reasons.erase(PauseReason::Schedule);
                              at(p).pause.reasons.insert(to);
                          },
                          true});
    // V1133T2d-1: each reason's membership flipped alone (removed if carried, else added),
    // in each proposal, so a comparator that skips any one membership fails.
    for (const auto &[name, at, base] : std::vector<std::tuple<std::string, At, Base>>{
             {"preview.preview.freeze", freeze_of, Base::K02},
             {"preview.preview.count_elapsed", count_of, Base::K02},
             {"preview.preview.review_hold", hold_of, Base::K02Hold}})
        for (const auto &[reason, label] :
             {std::pair{PauseReason::Manual, "Manual"},
              std::pair{PauseReason::Schedule, "Schedule"},
              std::pair{PauseReason::StreamOffline, "StreamOffline"},
              std::pair{PauseReason::DesignatedClientDisconnected, "DesignatedClientDisconnected"},
              std::pair{PauseReason::RecoveryReview, "RecoveryReview"},
              std::pair{PauseReason::StreamStatusUnknown, "StreamStatusUnknown"}})
            leaves.push_back({name + ".pause.reasons membership flip: " + label, base,
                              [at, reason](auto &p) {
                                  auto &reasons = at(p).pause.reasons;
                                  if (!reasons.erase(reason))
                                      reasons.insert(reason);
                              },
                              true});
    // R1133T2d-5: an undeclared reason value (6) added, or replacing each carried reason;
    // RecordMismatch (l.221-223).
    const auto undeclared = static_cast<PauseReason>(6);
    for (const auto &[name, at, base] : std::vector<std::tuple<std::string, At, Base>>{
             {"preview.preview.freeze", freeze_of, Base::K02},
             {"preview.preview.count_elapsed", count_of, Base::K02},
             {"preview.preview.review_hold", hold_of, Base::K02Hold}})
        leaves.push_back({name + ".pause.reasons (undeclared added)", base,
                          [at, undeclared](auto &p) { at(p).pause.reasons.insert(undeclared); },
                          true});
    using Replace = std::tuple<std::string, At, Base, PauseReason>;
    std::vector<Replace> replaced;
    for (const auto &[name, at, k02_base, reasons_base] :
         std::vector<std::tuple<std::string, At, Base, Base>>{
             {"preview.preview.freeze", freeze_of, Base::K02, Base::Reasons},
             {"preview.preview.count_elapsed", count_of, Base::K02, Base::Reasons},
             {"preview.preview.review_hold", hold_of, Base::K02Hold, Base::ReasonsHold}}) {
        replaced.push_back({name, at, k02_base, PauseReason::Schedule});
        for (const auto carried :
             {PauseReason::Manual, PauseReason::StreamOffline,
              PauseReason::DesignatedClientDisconnected, PauseReason::StreamStatusUnknown})
            replaced.push_back({name, at, reasons_base, carried});
    }
    replaced.push_back(
        {"preview.preview.review_hold", hold_of, Base::K02Hold, PauseReason::RecoveryReview});
    for (const auto &[name, at, base, carried] : replaced)
        leaves.push_back({name + ".pause.reasons (" + std::to_string(static_cast<int>(carried)) +
                              " -> undeclared)",
                          base,
                          [at, carried, undeclared](auto &p) {
                              at(p).pause.reasons.erase(carried);
                              at(p).pause.reasons.insert(undeclared);
                          },
                          true});
    // R1133T2d-2: order of transitions and of Count's progression slices.
    for (const auto &[name, at, base] : std::vector<std::tuple<std::string, At, Base>>{
             {"preview.preview.freeze.transitions (order)", freeze_of, Base::K08},
             {"preview.preview.count_elapsed.transitions (order)", count_of, Base::K08},
             {"preview.preview.review_hold.transitions (order)", hold_of, Base::K08Hold}})
        leaves.push_back(
            {name, base,
             [at](auto &p) { std::swap(at(p).transitions.at(0), at(p).transitions.at(1)); }, true});
    leaves.push_back(
        {"preview.preview.count_elapsed.progression (order)", Base::K08,
         [](auto &p) { std::swap(count_of(p).progression.at(0), count_of(p).progression.at(1)); },
         true});
}

std::vector<Leaf> leaf_table() {
    using P = RecoveryKeyedPreview;
    std::vector<Leaf> leaves{
        {"preview.delivery_basis_ref", Base::K08, [](P &p) { p.delivery_basis_ref = "D2"; }, true},
        {"preview.epoch_ref", Base::K08, [](P &p) { p.epoch_ref = "E2"; }, true},
        {"preview.preview.basis.timer_lineage", Base::K08,
         [](P &p) { legacy(p).basis.timer_lineage = "L2"; }, true},
        {"preview.preview.basis.checkpoint_ref", Base::K08,
         [](P &p) { legacy(p).basis.checkpoint_ref = "C2"; }, true},
        {"preview.preview.basis.configuration_revision", Base::K08,
         [](P &p) { legacy(p).basis.configuration_revision = "R2"; }, true},
        {"preview.preview.basis.facts_bundle_ref", Base::K08,
         [](P &p) { legacy(p).basis.facts_bundle_ref = "F2"; }, true},
        {"preview.preview.policy", Base::K08,
         [](P &p) {
             legacy(p).policy =
                 legacy(p).policy == Policy::Freeze ? Policy::Review : Policy::Freeze;
         },
         true},
        {"preview.preview.count_elapsed (presence)", Base::K08,
         [](P &p) { legacy(p).count_elapsed.reset(); }, true},
        {"preview.preview.review_hold (presence)", Base::K08Hold,
         [](P &p) { legacy(p).review_hold.reset(); }, true},
        {"preview.preview.deadline_at_restart", Base::K08,
         [](P &p) { legacy(p).deadline_at_restart = RecoveryDeadlineStatus::NotReached; }, true},
        {"preview.preview.gap_unavailable (presence)", Base::K08,
         [](P &p) { legacy(p).gap_unavailable = RecoveryGapUnavailable::Unknown; }, true},
        {"preview.preview.gap_unavailable (value)", Base::GapUnknown,
         [](P &p) { legacy(p).gap_unavailable = RecoveryGapUnavailable::Discontinuous; }, true},
        {"preview.preview.schedule_unavailable (presence)", Base::K08,
         [](P &p) { legacy(p).schedule_unavailable = RecoveryScheduleUnavailable::Coverage; },
         true},
        {"preview.preview.schedule_unavailable (value)", Base::K03,
         [](P &p) { legacy(p).schedule_unavailable = RecoveryScheduleUnavailable::Coverage; },
         true},
        {"preview.keyed (alternative)", Base::K08,
         [](P &p) { p.keyed = RecoveryKeyedUnavailability{Keyed::ReconstructionLimit, at(0)}; },
         true},
        {"keyed.unavailability.reason", Base::K03,
         [](P &p) { std::get<RecoveryKeyedUnavailability>(p.keyed).reason = Keyed::Source; }, true},
        {"keyed.unavailability.last_proved_frontier (presence)", Base::K03,
         [](P &p) { std::get<RecoveryKeyedUnavailability>(p.keyed).last_proved_frontier.reset(); },
         true},
        {"keyed.unavailability.last_proved_frontier.ms", Base::K03,
         [](P &p) { ++std::get<RecoveryKeyedUnavailability>(p.keyed).last_proved_frontier->ms; },
         true},
        // Rows, windows and trace keep their length (1133.10).
        {"closure.retained[0].schedule_ref", Base::K13,
         [](P &p) { closure(p).retained.at(0).schedule_ref = "V"; }, true},
        {"closure.retained[0].occurrence.nominal_local_start", Base::K13,
         [](P &p) {
             closure(p).retained.at(0).occurrence.nominal_local_start +=
                 std::chrono::milliseconds{1};
         },
         true},
        {"closure.retained[0].occurrence.run", Base::K13,
         [](P &p) { closure(p).retained.at(0).occurrence.run = ScheduleFoldRun::Second; }, true},
        {"closure.retained[0].original.start_utc_ms", Base::K13,
         [](P &p) { ++closure(p).retained.at(0).original.start_utc_ms; }, true},
        {"closure.retained[0].original.end_utc_ms", Base::K13,
         [](P &p) { ++closure(p).retained.at(0).original.end_utc_ms; }, true},
        {"closure.retained[0].stopped_at.ms", Base::K13,
         [](P &p) { ++closure(p).retained.at(0).stopped_at->ms; }, true},
        {"closure.retained[1].stopped_at (presence)", Base::K13,
         [](P &p) { closure(p).retained.at(1).stopped_at = at(1'000); }, true},
        {"closure.retained (order, replay of retained order)", Base::K13,
         [](P &p) { std::swap(closure(p).retained.at(0), closure(p).retained.at(1)); }, true},
        {"closure.selected[0].schedule_ref", Base::K08,
         [](P &p) { closure(p).selected.at(0).schedule_ref = "S9"; }, true},
        {"closure.selected[0].occurrence.nominal_local_start", Base::K08,
         [](P &p) {
             closure(p).selected.at(0).occurrence.nominal_local_start +=
                 std::chrono::milliseconds{1};
         },
         true},
        {"closure.selected[0].occurrence.run", Base::K08,
         [](P &p) { closure(p).selected.at(0).occurrence.run = ScheduleFoldRun::Second; }, true},
        {"closure.selected[0].original.start_utc_ms", Base::K08,
         [](P &p) { ++closure(p).selected.at(0).original.start_utc_ms; }, true},
        {"closure.selected[0].original.end_utc_ms", Base::K08,
         [](P &p) { ++closure(p).selected.at(0).original.end_utc_ms; }, true},
        {"closure.selected[0].stopped_at (presence)", Base::K08,
         [](P &p) { closure(p).selected.at(0).stopped_at = at(3'000); }, true},
        {"closure.selected (order)", Base::TwoKey,
         [](P &p) { std::swap(closure(p).selected.at(0), closure(p).selected.at(1)); }, true},
        {"closure.merged[0].start_utc_ms", Base::K08,
         [](P &p) { ++closure(p).merged.at(0).start_utc_ms; }, true},
        {"closure.merged[0].end_utc_ms", Base::K08,
         [](P &p) { ++closure(p).merged.at(0).end_utc_ms; }, true},
        {"closure.merged (order)", Base::TwoKey,
         [](P &p) { std::swap(closure(p).merged.at(0), closure(p).merged.at(1)); }, true},
        {"count_schedule_trace[0].utc.ms", Base::K08,
         [](P &p) { ++p.count_schedule_trace.at(0).utc.ms; }, true},
        {"count_schedule_trace[0].change", Base::K08,
         [](P &p) { p.count_schedule_trace.at(0).change = left; }, true},
        {"count_schedule_trace (order)", Base::TwoKey,
         [](P &p) { std::swap(p.count_schedule_trace.at(1), p.count_schedule_trace.at(2)); }, true},
        {"admitted_choices (order)", Base::K08,
         [](P &p) { std::swap(p.admitted_choices.at(0), p.admitted_choices.at(1)); }, true},
        // [Freeze] -> [CountElapsed] keeps the length; a resolve command could then hold an
        // inadmissible choice as a second fault, so this leaf runs in replay and wait only.
        {"admitted_choices[0]", Base::GapUnknown,
         [](P &p) { p.admitted_choices.at(0) = Choice::CountElapsed; }, false}};
    proposal_leaves(
        leaves, "preview.preview.freeze", Base::K08,
        [](P &p) -> RecoveryTimerProposal & { return legacy(p).freeze; }, false);
    proposal_leaves(
        leaves, "preview.preview.count_elapsed", Base::K08,
        [](P &p) -> RecoveryTimerProposal & { return *legacy(p).count_elapsed; }, true);
    proposal_leaves(
        leaves, "preview.preview.review_hold", Base::K08Hold,
        [](P &p) -> RecoveryTimerProposal & { return *legacy(p).review_hold; }, false);
    extra_proposal_leaves(leaves);
    return leaves;
}

// Controls: every base, unchanged, replays and waits under each applicable policy and
// resolves under Review for each admitted choice.
TEST(DowntimeRecoveryKeyedRecords, T2dBasesReplayUnchanged) {
    // Preconditions of the leaf edits, read from each base record (oracle literals and the
    // legacy preview) before any keyed call: present pending values, carried reasons, and
    // two transitions and slices where order is swapped.
    for (const auto base : all_bases)
        for (const auto policy : policies_for(base)) {
            SCOPED_TRACE(testing::Message() << "shape, base " << static_cast<int>(base)
                                            << ", policy " << static_cast<int>(policy));
            auto c = base_context(base, policy, Choice::Freeze);
            auto &p = c.record.preview;
            const bool hold = p.preview.review_hold.has_value();
            if (base == Base::Pending || base == Base::PendingHold)
                for (auto *x : {&freeze_of(p), &count_of(p), hold ? &hold_of(p) : &freeze_of(p)}) {
                    EXPECT_TRUE(x->pause.stream_offline_pending_ms.has_value());
                    EXPECT_TRUE(x->pause.client_disconnect_pending_ms.has_value());
                    EXPECT_TRUE(x->pause.stream_unknown_pending_ms.has_value());
                }
            if (base == Base::K02 || base == Base::K02Hold) {
                EXPECT_EQ(freeze_of(p).pause.reasons, PauseReasons{PauseReason::Schedule});
                EXPECT_EQ(count_of(p).pause.reasons, PauseReasons{PauseReason::Schedule});
            }
            if (base == Base::K02Hold) {
                EXPECT_EQ(hold_of(p).pause.reasons,
                          (PauseReasons{PauseReason::Schedule, PauseReason::RecoveryReview}));
            }
            if (base == Base::K08 || base == Base::K08Hold) {
                EXPECT_EQ(freeze_of(p).transitions.size(), 2U);
                EXPECT_EQ(count_of(p).transitions.size(), 2U);
                EXPECT_GE(count_of(p).progression.size(), 2U);
            }
            if (base == Base::PendingHold || base == Base::K02Hold || base == Base::K08Hold) {
                EXPECT_TRUE(hold);
            }
            if (base == Base::K08Hold) {
                EXPECT_EQ(hold_of(p).transitions.size(), 2U);
            }
            if (base == Base::Reasons || base == Base::ReasonsHold) { // R1133T2d-5
                for (const auto r :
                     {PauseReason::Manual, PauseReason::StreamOffline,
                      PauseReason::DesignatedClientDisconnected, PauseReason::StreamStatusUnknown})
                    for (auto *x :
                         {&freeze_of(p), &count_of(p), hold ? &hold_of(p) : &freeze_of(p)})
                        EXPECT_TRUE(x->pause.reasons.contains(r));
                if (base == Base::ReasonsHold) {
                    EXPECT_TRUE(hold);
                }
            }
        }
    // R1133T2d-6: each fallback episode carries the hold and no Count.
    for (const auto base : all_bases)
        if (has_fallback(base)) {
            SCOPED_TRACE(testing::Message() << "fallback shape, base " << static_cast<int>(base));
            auto c = base_context(base, Policy::CountElapsed, Choice::Freeze, true);
            EXPECT_TRUE(c.record.preview.preview.review_hold.has_value());
            EXPECT_FALSE(c.record.preview.preview.count_elapsed.has_value());
        }
    for (const auto base : all_bases) {
        for (const auto policy : policies_for(base)) {
            SCOPED_TRACE(testing::Message() << "base " << static_cast<int>(base) << ", policy "
                                            << static_cast<int>(policy));
            auto c = base_context(base, policy, Choice::Freeze);
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replay(c)));
            EXPECT_TRUE(std::holds_alternative<RecoveryReviewWait>(wait_on(c)));
        }
        for (const auto policy : resolve_policies_for(base))
            for (const auto choice : choices_for(base)) {
                SCOPED_TRACE(testing::Message() << "base " << static_cast<int>(base) << ", policy "
                                                << static_cast<int>(policy) << ", choice "
                                                << static_cast<int>(choice));
                auto c = base_context(base, policy, choice);
                EXPECT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(c)));
            }
        if (has_fallback(base)) {
            SCOPED_TRACE(testing::Message() << "fallback, base " << static_cast<int>(base));
            auto c = base_context(base, Policy::CountElapsed, Choice::Freeze, true);
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replay(c)));
            EXPECT_TRUE(std::holds_alternative<RecoveryReviewWait>(wait_on(c)));
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(c)));
        }
    }
}

TEST(DowntimeRecoveryKeyedRecords, T2dEveryRecordLeafIsCompared) {
    for (const auto &leaf : leaf_table()) {
        for (const auto policy : policies_for(leaf.base)) {
            SCOPED_TRACE(testing::Message()
                         << leaf.path << ", policy " << static_cast<int>(policy));
            auto c = base_context(leaf.base, policy, Choice::Freeze);
            leaf.edit(c.record.preview);
            refuses_replay(c, Want::RecordMismatch);
            refuses_wait(c, Want::RecordMismatch);
        }
        // R1133T2d-6: every leaf a fallback episode carries, in replay, wait and resolve.
        if (has_fallback(leaf.base) && fallback_reachable(leaf.path)) {
            SCOPED_TRACE(testing::Message() << leaf.path << ", fallback (configured CountElapsed)");
            auto c = base_context(leaf.base, Policy::CountElapsed, Choice::Freeze, true);
            leaf.edit(c.record.preview);
            refuses_replay(c, Want::RecordMismatch);
            refuses_wait(c, Want::RecordMismatch);
            refuses_resolve(c, Want::RecordMismatch);
        }
        if (!leaf.resolve)
            continue;
        for (const auto policy : resolve_policies_for(leaf.base))
            for (const auto choice : choices_for(leaf.base)) {
                SCOPED_TRACE(testing::Message()
                             << leaf.path << ", policy " << static_cast<int>(policy) << ", choice "
                             << static_cast<int>(choice));
                auto c = base_context(leaf.base, policy, choice);
                leaf.edit(c.record.preview);
                refuses_resolve(c, Want::RecordMismatch);
            }
    }
}

// R1133T2b-11 (advisor 1133.11): the unavailability fields are compared under the
// CountElapsed choice too. An unavailable outcome never admits CountElapsed (header
// l.159-163, l.173), so the command's choice is a second fault that cannot be avoided; the
// record comparison comes first (l.177-182, l.288-295). Control: unedited, the same command
// is ChoiceUnavailable.
TEST(DowntimeRecoveryKeyedRecords, T2dUnavailabilityComparedUnderCountChoice) {
    auto control = base_context(Base::K03, Policy::Review, Choice::CountElapsed);
    refuses_resolve(control, Want::ChoiceUnavailable);
    const std::vector<std::pair<const char *, std::function<void(RecoveryKeyedUnavailability &)>>>
        edits{{"reason", [](auto &u) { u.reason = Keyed::Source; }},
              {"frontier presence", [](auto &u) { u.last_proved_frontier.reset(); }},
              {"frontier value", [](auto &u) { ++u.last_proved_frontier->ms; }}};
    for (const auto &[name, edit] : edits) {
        SCOPED_TRACE(name);
        auto c = base_context(Base::K03, Policy::Review, Choice::CountElapsed);
        edit(std::get<RecoveryKeyedUnavailability>(c.record.preview.keyed));
        refuses_resolve(c, Want::RecordMismatch);
    }
}

// V1133T2d-2: the admitted-choice value through resolve, keeping the command admissible.
// K08 under Review: [Freeze, CountElapsed] -> [CountElapsed, CountElapsed] with a
// CountElapsed command, and -> [Freeze, Freeze] with a Freeze command.
TEST(DowntimeRecoveryKeyedRecords, T2dAdmittedChoiceValueThroughResolve) {
    for (const auto choice : {Choice::Freeze, Choice::CountElapsed}) {
        SCOPED_TRACE(static_cast<int>(choice));
        auto c = base_context(Base::K08, Policy::Review, choice);
        auto &admitted = c.record.preview.admitted_choices;
        admitted.at(choice == Choice::Freeze ? 1 : 0) = choice;
        refuses_resolve(c, Want::RecordMismatch);
    }
}

// R1133T2d-7: the gap tag, the schedule tag and the single admitted value are compared under
// the CountElapsed choice as well. These episodes admit Freeze only, so a CountElapsed
// command (or, for the admitted edit, a Freeze command) is an unavoidable second fault; the
// record comparison comes first (l.177-182, l.288-295). Control: unedited GapUnknown with a
// CountElapsed command is ChoiceUnavailable (K03's control is in the test above).
TEST(DowntimeRecoveryKeyedRecords, T2dChoiceGatedLeavesUnderCountChoice) {
    auto control = base_context(Base::GapUnknown, Policy::Review, Choice::CountElapsed);
    refuses_resolve(control, Want::ChoiceUnavailable);
    const std::vector<std::tuple<const char *, Base, Choice, std::function<void(Ctx &)>>> rows{
        {"gap_unavailable value", Base::GapUnknown, Choice::CountElapsed,
         [](Ctx &c) {
             c.record.preview.preview.gap_unavailable = RecoveryGapUnavailable::Discontinuous;
         }},
        {"schedule_unavailable value", Base::K03, Choice::CountElapsed,
         [](Ctx &c) {
             c.record.preview.preview.schedule_unavailable = RecoveryScheduleUnavailable::Coverage;
         }},
        {"admitted [Freeze] -> [CountElapsed], Freeze command", Base::GapUnknown, Choice::Freeze,
         [](Ctx &c) { c.record.preview.admitted_choices.at(0) = Choice::CountElapsed; }},
        {"admitted [Freeze] -> [CountElapsed], CountElapsed command", Base::GapUnknown,
         Choice::CountElapsed,
         [](Ctx &c) { c.record.preview.admitted_choices.at(0) = Choice::CountElapsed; }}};
    for (const auto &[name, base, choice, edit] : rows) {
        SCOPED_TRACE(name);
        auto c = base_context(base, Policy::Review, choice);
        edit(c);
        refuses_resolve(c, Want::RecordMismatch);
    }
}

// V1133T2d-8 and -9 (advisor 1133.20): in every fallback episode (configured CountElapsed,
// Count unavailable, Review hold, Freeze admitted), clearing the stored gap tag, inserting a
// bounded Count proposal (the Freeze proposal's shape), and the singleton admitted value
// [Freeze] -> [CountElapsed] with a Freeze command each give RecordMismatch in replay, wait and
// resolve (l.221-223). K03's fallback stores no gap tag, so it has no gap row.
TEST(DowntimeRecoveryKeyedRecords, T2dFallbackPresenceAndAdmittedValue) {
    using Edit = std::function<void(RecoveryKeyedPreview &)>;
    const std::vector<std::pair<const char *, Edit>> edits{
        {"gap_unavailable cleared", [](auto &p) { p.preview.gap_unavailable.reset(); }},
        {"count_elapsed inserted", [](auto &p) { p.preview.count_elapsed = p.preview.freeze; }},
        {"admitted [Freeze] -> [CountElapsed]",
         [](auto &p) { p.admitted_choices.at(0) = Choice::CountElapsed; }}};
    for (const auto base : all_bases)
        for (std::size_t i = 0; i < edits.size(); ++i) {
            if (base == Base::K03 && i == 0)
                continue;
            SCOPED_TRACE(testing::Message()
                         << edits[i].first << ", base " << static_cast<int>(base));
            auto c = base_context(base, Policy::CountElapsed, Choice::Freeze, has_fallback(base));
            edits[i].second(c.record.preview);
            refuses_replay(c, Want::RecordMismatch);
            refuses_wait(c, Want::RecordMismatch);
            refuses_resolve(c, Want::RecordMismatch);
        }
}

// V1133T2d-10 (advisor 1133.21): the admitted values with Count available. K08 under
// configured CountElapsed keeps Count (qualified gap) and admits [Freeze, CountElapsed];
// [Freeze, Freeze] and [CountElapsed, CountElapsed] each give RecordMismatch in replay and wait.
TEST(DowntimeRecoveryKeyedRecords, T2dAdmittedValueWithCountAvailable) {
    for (const auto choice : {Choice::Freeze, Choice::CountElapsed}) {
        SCOPED_TRACE(static_cast<int>(choice));
        auto c = base_context(Base::K08, Policy::CountElapsed, Choice::Freeze);
        ASSERT_TRUE(c.record.preview.preview.count_elapsed.has_value());
        c.record.preview.admitted_choices = {choice, choice};
        refuses_replay(c, Want::RecordMismatch);
        refuses_wait(c, Want::RecordMismatch);
    }
}

// ---- Implementation-review survivors (advisor 1133.26) ----

// V1133I-2 / R1133I-1 (M2c): wait replays first (header l.244), and replay refuses an
// original already in Review (l.224-225), before the snapshot binding (l.244-246).
TEST(DowntimeRecoveryKeyedRecords, I1WaitReplaysBeforeSnapshotBinding) {
    auto c = context(Policy::CountElapsed);
    c.input.original.pause.reasons = {PauseReason::RecoveryReview};
    c.snapshot.record.record_ref = "other";
    refuses_wait(c, Want::ReviewAlreadyPending);
}

// R1133I-2 (M3b), header l.35-41: a caller RecordRef is charged as its reference plus 4.
// Wait carries one, snapshot.record "record" (6 + 4). With 2,035 budget rows the original
// input is 8,388,431 (fixture, input_faults); the keyed fields 4 + 1 + |epoch_ref| + 8 +
// 9 + 1; the snapshot at the legacy widths (charge(snapshot), downtime_recovery.cpp) 75:
// refs "episode", "L", "F", "rev" 12, fixed 27 + maximum 1, config 11, pause
// {RecoveryReview} 5, observation "o-decision" 10 + 9. An epoch_ref of 69 bytes reaches
// exactly 8,388,608; 70 is one byte over.
Ctx budget_context(std::size_t epoch) {
    Fixture f;
    add_budget_rows(f, 2'035);
    f.delivery.epoch_ref.assign(epoch, 'e');
    return context(
        Policy::CountElapsed, Choice::Freeze, std::move(f), [epoch](const RecoveryKeyedInput &in) {
            // Retained rows echoed 1:1 in start order (header l.122-131).
            RecoveryKeyedClosure closure{{}, {s_row}, {}};
            for (std::int64_t i = 2'035; i >= 1; --i) {
                closure.retained.push_back(row(std::string(recovery_max_reference_bytes, 'q'),
                                               key(-i * day), -i * day, -i * day + 1'000));
                closure.merged.push_back(window(-i * day, -i * day + 1'000));
            }
            closure.merged.push_back(window(2'000, 6'000));
            auto record = k01_record(in);
            record.epoch_ref.assign(epoch, 'e');
            record.keyed = std::move(closure);
            return record;
        });
}

TEST(DowntimeRecoveryKeyedRecords, I2RecordRefChargedAsReferencePlusFour) {
    auto fits = budget_context(69);
    EXPECT_TRUE(std::holds_alternative<RecoveryReviewWait>(wait_on(fits)));
    auto over = budget_context(70);
    refuses_wait(over, Want::InputLimit);
}

// V1133I-3: the stored unavailable outcome charges the frontier as 1 + 8 (header l.64).
// The K03 record is 76 bytes (l.54-65): version 4, refs 2, basis 4, policy 1, deadline 1,
// gap tag 1, schedule tag 2, Freeze 19 + 4, Count tag 1, hold 1 + 19 + 5, keyed tag 1,
// unavailability 1 + 9, one choice 1. Six Freeze slices (96) and 1,864,116 trace entries
// (16,777,044) reach exactly 16,777,216; one more Freeze reason (1 byte) is one over.
TEST(DowntimeRecoveryKeyedRecords, I3StoredUnavailableChargesFrontierPayload) {
    for (const bool over : {false, true}) {
        SCOPED_TRACE(over ? "one byte over" : "exact fit");
        auto c = k03();
        auto &p = c.record.preview;
        p.preview.freeze.progression.assign(6, slice);
        p.count_schedule_trace.assign(1'864'116, {at(2'000), entered});
        if (over)
            p.preview.freeze.pause.reasons.insert(PauseReason::Manual);
        const auto want = over ? Want::InputLimit : Want::RecordMismatch;
        refuses_replay(c, want);
        refuses_wait(c, want);
        refuses_resolve(c, want); // R1133I6-2: admitted at keyed l.680 too
    }
}

// V1133I-5 / V1133I-6 / V1133I-7: the resolve combined caller-input budget (header
// l.35-41) at the base 87e7f00b legacy charge(...) widths. With 2,034 budget rows the
// original is 161 + 2,034 x 4,122 = 8,384,309 (fixture, input_faults); keyed fields 23 +
// |epoch_ref| (as in I2); snapshot 75 (I2); command 25: refs "op", "episode", "rev", "F"
// 13, reason 1 + "reviewed" 8, choice 2, correction tag 1; each caller RecordRef |ref| + 4.
// Every record reference stays bound to record.ref, and the stored preview echoes the
// epoch_ref (it is outside the input budget), so the only fault is the extra byte.
Ctx resolve_budget_context(std::size_t epoch, const std::string &ref) {
    Fixture f;
    add_budget_rows(f, 2'034);
    f.delivery.epoch_ref.assign(epoch, 'e');
    auto c = context(
        Policy::Review, Choice::Freeze, std::move(f), [epoch](const RecoveryKeyedInput &in) {
            // Retained rows echoed 1:1 in start order (header l.122-132).
            RecoveryKeyedClosure closure{{}, {s_row}, {}};
            for (std::int64_t i = 2'034; i >= 1; --i) {
                closure.retained.push_back(row(std::string(recovery_max_reference_bytes, 'q'),
                                               key(-i * day), -i * day, -i * day + 1'000));
                closure.merged.push_back(window(-i * day, -i * day + 1'000));
            }
            closure.merged.push_back(window(2'000, 6'000));
            auto record = k01_record(in);
            record.epoch_ref.assign(epoch, 'e');
            record.keyed = std::move(closure);
            return record;
        });
    c.rebind({ref, recovery_keyed_version_v1});
    return c;
}

// Granted access 49 (base charge(access): tag 1, echoed command 25, refs "rev",
// "o-decision", "actor", "perm" 22, correction_access tag 1) and three 7-byte RecordRefs
// (33): epoch_ref 4,094 totals exactly 8,388,608 and resolves; 4,095 is 8,388,609.
TEST(DowntimeRecoveryKeyedRecords, I6ResolveCombinedBudgetWithGrantedAccess) {
    auto fits = resolve_budget_context(4'094, "record7");
    EXPECT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(fits)));
    auto over = resolve_budget_context(4'095, "record7");
    refuses_resolve(over, Want::InputLimit);
}

// A refused access is charged tag 1 plus the refusal value 1 (base charge(access), the
// else branch), and carries no authorization RecordRef. Two 40-byte RecordRefs (88) and
// epoch_ref 4,086 total exactly 8,388,608: the access refusal, since InputLimit comes
// first only on excess (header l.177-182); 4,087 is 8,388,609, InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I7ResolveCombinedBudgetWithRefusedAccess) {
    const std::string ref(40, 'r');
    auto fits = resolve_budget_context(4'086, ref);
    fits.access = RecoveryReviewAccessRefusal::Denied;
    refuses_resolve(fits, Want::AccessDenied);
    auto over = resolve_budget_context(4'087, ref);
    over.access = RecoveryReviewAccessRefusal::Denied;
    refuses_resolve(over, Want::InputLimit);
}

// V1133I-8: a granted correction_access is charged tag 1 plus its optional permission,
// tag 1 + "perm" 4 (base charge(access) l.168-171): 6 more than I6, so epoch_ref 4,088
// fits exactly. The command carries no correction, so the legacy correction block is
// skipped (base l.743) and the exact fit resolves; 4,089 is InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I8ResolveCombinedBudgetWithCorrectionAccess) {
    for (const bool over : {false, true}) {
        SCOPED_TRACE(over ? "one byte over" : "exact fit");
        auto c = resolve_budget_context(over ? 4'089 : 4'088, "record7");
        c.auth().authorization.correction_access =
            TimerEditorialAccess{TimerEditorialAccessState::allowed, "perm"};
        if (over)
            refuses_resolve(c, Want::InputLimit);
        else
            EXPECT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(c)));
    }
}

// Charge table: the other branches of the snapshot and command charges (base l.141-159).
// Against I6: maximum_remaining 1 -> 9 (+8); snapshot hard end 1 -> 9 (+8, l.84); three
// snapshot pendings 1 -> 9 (+24, l.89-91); decision UTC absent 9 -> 1 (-8, l.96); in the
// command and its echo each, choice absent 2 -> 1 and reason absent 1 + 8 -> 1 (-9), and a
// correction of 10 with a refund policy or 9 without (l.156-158). So +34 (epoch_ref 4,060)
// or +32 (4,062). With a hard end and no decision UTC the exact fit is DeadlineUnknown
// (base l.715-721, before the choice); one more epoch_ref byte is InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I9ResolveCombinedBudgetWithOtherBranches) {
    for (const auto &[correction, epoch] :
         {std::pair{TimerSignedDelta{-1'000, RefundDeficitPolicy::StopAtZero}, 4'060},
          std::pair{TimerSignedDelta{1'000, nullopt}, 4'062}})
        for (const bool over : {false, true}) {
            SCOPED_TRACE(testing::Message() << epoch << (over ? ", one byte over" : ""));
            auto c =
                resolve_budget_context(static_cast<std::size_t>(epoch + (over ? 1 : 0)), "record7");
            auto &values = c.snapshot.review.current.values;
            values.maximum_remaining_ms = 1'000'000;
            values.config.hard_end_utc_ms = t0 + 1'000'000;
            c.snapshot.review.pause = {.reasons = {PauseReason::RecoveryReview},
                                       .stream_offline_pending_ms = 1,
                                       .client_disconnect_pending_ms = 1,
                                       .stream_unknown_pending_ms = 1,
                                       .stream_unknown_notice = true};
            c.snapshot.review.observed_at.utc.reset();
            c.command.command.choice.reset();
            c.command.command.reason.reset();
            c.command.command.correction = correction;
            c.echo();
            refuses_resolve(c, over ? Want::InputLimit : Want::DeadlineUnknown);
        }
}

// Tariff table, stored site, unavailable outcome (header l.54-65): the K03 record (76, I3)
// plus one Freeze transition (+10), three Freeze pendings 1 -> 9 (+24) and no frontier
// 9 -> 1 (-8) is 102; one Freeze slice (16) and 1,864,122 trace entries (16,777,098) reach
// exactly 16,777,216. One more Freeze reason (1 byte) is one over: InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I14StoredTariffTransitionPendingsNoFrontier) {
    for (const bool over : {false, true}) {
        SCOPED_TRACE(over ? "one byte over" : "exact fit");
        auto c = k03();
        auto &p = c.record.preview;
        p.preview.freeze.transitions.push_back(finished);
        p.preview.freeze.pause.stream_offline_pending_ms = 1;
        p.preview.freeze.pause.client_disconnect_pending_ms = 1;
        p.preview.freeze.pause.stream_unknown_pending_ms = 1;
        std::get<RecoveryKeyedUnavailability>(p.keyed).last_proved_frontier.reset();
        p.preview.freeze.progression.assign(1, slice);
        p.count_schedule_trace.assign(1'864'122, {at(2'000), entered});
        if (over)
            p.preview.freeze.pause.reasons.insert(PauseReason::Manual);
        const auto want = over ? Want::InputLimit : Want::RecordMismatch;
        refuses_replay(c, want);
        refuses_wait(c, want);
        refuses_resolve(c, want); // R1133I6-2: admitted at keyed l.680 too
    }
}

// Tariff table, stored site, stopped row: the K05R preview is 16,775,520 (R07); one
// retained row with a stop charges its ref + 26 + 8, so a 1,662-byte ref reaches exactly
// 16,777,216 and 1,663 is one over: InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I15StoredTariffStoppedRow) {
    for (const std::size_t length : {1'662U, 1'663U}) {
        SCOPED_TRACE(length);
        auto c = context(Policy::Review, Choice::Freeze, k05(4'053), k05r_record);
        rows(c).retained.push_back(
            row(std::string(length, 'u'), key(-day), -day, 1'000 - day, at(-day)));
        const auto want = length == 1'663U ? Want::InputLimit : Want::RecordMismatch;
        refuses_replay(c, want);
        refuses_wait(c, want);
        refuses_resolve(c, want); // R1133I6-2: admitted at keyed l.680 too
    }
}

// The given reasons with all three pending values present (the notice is always charged).
PauseState with_pendings(PauseReasons reasons) { return {std::move(reasons), 1, 1, 1, true}; }

// R1133I4-1 (1133.30), stored site: Freeze, Count and hold each present, each with reason
// {Schedule}, one transition and one slice, and its pendings all present (A) or absent (B).
// Proposal: 19 + 1 + notice 1 + 27 (3) + 10 + 16 = 74 (50). The K03 record without its
// Freeze and hold content is 29 (76 - 23 - 24, I3). Eight more Freeze slices (128) and the
// trace fill the rest: A 29 + 222 + 128 + 1,864,093 x 9 and B 29 + 150 + 128 + 1,864,101 x 9
// are 16,777,216. One more Freeze reason is one byte over: InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I18StoredTariffEveryProposalPresent) {
    for (const bool pending : {true, false})
        for (const bool over : {false, true}) {
            SCOPED_TRACE(testing::Message() << pending << over);
            auto c = k03();
            auto &p = c.record.preview;
            RecoveryTimerProposal proposal{
                main_at(3'500), {.reasons = {PauseReason::Schedule}}, {finished}, {slice}};
            if (pending)
                proposal.pause = with_pendings({PauseReason::Schedule});
            p.preview.freeze = p.preview.review_hold.emplace(proposal);
            p.preview.count_elapsed = proposal;
            p.preview.freeze.progression.assign(9, slice);
            p.count_schedule_trace.assign(pending ? 1'864'093 : 1'864'101, {at(2'000), entered});
            if (over)
                p.preview.freeze.pause.reasons.insert(PauseReason::Manual);
            const auto want = over ? Want::InputLimit : Want::RecordMismatch;
            refuses_replay(c, want);
            refuses_wait(c, want);
            refuses_resolve(c, want); // R1133I6-2: admitted at keyed l.680 too
        }
}

// R1133I4-2, stored rows by kind: the K05R preview (16,775,520, R07) plus an unstopped
// retained row (ref + 26) and a selected row with a stop (ref + 26 + 8). Two 818-byte refs
// reach 16,777,216; a 819-byte selected ref is one over: InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I19StoredTariffUnstoppedRetainedStoppedSelected) {
    for (const std::size_t length : {818U, 819U}) {
        SCOPED_TRACE(length);
        auto c = context(Policy::Review, Choice::Freeze, k05(4'053), k05r_record);
        rows(c).retained.push_back(row(std::string(818, 'v'), key(-day), -day, 1'000 - day));
        rows(c).selected.push_back(
            row(std::string(length, 'w'), key(-2 * day), -2 * day, 1'000 - 2 * day, at(-2 * day)));
        const auto want = length == 819U ? Want::InputLimit : Want::RecordMismatch;
        refuses_replay(c, want);
        refuses_wait(c, want);
        refuses_resolve(c, want); // R1133I6-2: admitted at keyed l.680 too
    }
}

// 1133.30: replay, wait and resolve each charge the keyed input (and wait and resolve the
// snapshot) on their own path, so the branches pinned only in preview (I10, I11, I12) and
// the snapshot branches pinned only in resolve (I9) get an exact fit per call. Exact fits
// reach the stored-record comparison (RecordMismatch against the literal K03 record, which
// needs no legacy preview); one more epoch_ref byte (or one more
// delivered ID) is InputLimit. Arithmetic: X = I10's branches plus input reason {Manual}
// (+1), no frontier (-8) and a declared MultiEpoch (+1): input exact at epoch_ref 99 with
// 2,035 rows; wait adds the snapshot and its RecordRef (85, I2, plus 8 because the snapshot
// carries X's hard end), resolve adds 179 (I6) plus the same 8: 6 and 4,034 (2,034 rows). Y =
// I11's input: 218. Z = I12's entry ceiling (16,383 delivered IDs). W = I9's snapshot
// branches (+32) on F at wait: 154 - 85 - 32 = 37.
TEST(DowntimeRecoveryKeyedRecords, I20InputAndSnapshotBranchesOnEveryPath) {
    enum class Call { Replay, Wait, Resolve };
    static const std::vector<ScheduleZoneTransition> one{{t0 - 5 * day, 0}};
    const auto x = [](Fixture &f) {
        f.config.hard_end_utc_ms = t0 + 1'000'000'000;
        f.pause = with_pendings({PauseReason::Manual});
        f.zone.transitions = one;
        f.delivered[0] = {key(2'000 - day)};
        f.retained[0].stopped_at = at(-day + 500);
        f.delivery.retained_delivery_keys = f.retained.size() + 1;
        f.delivery.last_proved_frontier.reset();
        f.delivery.declared_unavailable = Keyed::MultiEpoch;
    };
    const auto y = [](Fixture &f) {
        f.schedules.clear();
        f.delivered.clear();
        f.gap = false;
    };
    struct Row {
        const char *name;
        std::function<void(Fixture &)> edit;
        std::int64_t rows;
        std::size_t epoch;
        Call call;
        bool no_zone = false, snapshot = false, delivered = false;
    };
    const std::vector<Row> cases{{"X replay", x, 2'035, 99, Call::Replay},
                                 {"X wait", x, 2'035, 6, Call::Wait},
                                 {"X resolve", x, 2'034, 4'034, Call::Resolve},
                                 {"Y replay", y, 2'035, 218, Call::Replay, true},
                                 {"Y wait", y, 2'035, 133, Call::Wait, true},
                                 {"Y resolve", y, 2'035, 39, Call::Resolve, true},
                                 {"Z replay", {}, 0, 1, Call::Replay, false, false, true},
                                 {"Z wait", {}, 0, 1, Call::Wait, false, false, true},
                                 {"Z resolve", {}, 0, 1, Call::Resolve, false, false, true},
                                 {"W wait", {}, 2'035, 37, Call::Wait, false, true}};
    for (const auto &row : cases)
        for (const bool over : {false, true}) {
            SCOPED_TRACE(testing::Message() << row.name << (over ? ", one over" : ""));
            Fixture f;
            add_budget_rows(f, row.rows);
            if (row.edit)
                row.edit(f);
            if (row.delivered) {
                for (std::int64_t i = 1; i <= 16'383 + (over ? 1 : 0); ++i)
                    f.delivered[0].push_back(key(2'000 - i * day));
                f.delivery.retained_delivery_keys = 16'384;
            }
            f.delivery.epoch_ref.assign(row.epoch + (over && !row.delivered ? 1 : 0), 'e');
            auto c = context(Policy::Review, Choice::Freeze, std::move(f),
                             k03_record_for(Policy::Review));
            if (row.no_zone)
                coverage(c.input).zone.reset();
            if (row.snapshot) {
                auto &review = c.snapshot.review;
                review.current.values.maximum_remaining_ms = 1'000'000;
                review.current.values.config.hard_end_utc_ms = t0 + 1'000'000;
                review.pause = with_pendings({PauseReason::RecoveryReview});
                review.observed_at.utc.reset();
            }
            const auto want = over ? Want::InputLimit : Want::RecordMismatch;
            if (row.call == Call::Replay)
                refuses_replay(c, want);
            else if (row.call == Call::Wait)
                refuses_wait(c, want);
            else
                refuses_resolve(c, want);
        }
}

// ---- Fix round 6 (advisor 1133.33): charged before validation ----

// The four keyed calls, each refusing in its own enum.
enum class Entry { Preview, Replay, Wait, Resolve };
struct EntryEpoch {
    const char *name;
    Entry entry;
    std::size_t epoch;
};
void refuses_on(Entry entry, Ctx &c, Want w) {
    if (entry == Entry::Preview)
        expect_refused<RecoveryKeyedPreviewRefusal>(preview_keyed_downtime_recovery(c.input), w);
    else if (entry == Entry::Replay)
        refuses_replay(c, w);
    else if (entry == Entry::Wait)
        refuses_wait(c, w);
    else
        refuses_resolve(c, w);
}

// R1133I5-1: every keyed call charges its caller inputs before it validates them (keyed
// l.549-550, 570-571, 600-603, 645-657), and InputLimit comes before InvalidInput (header
// l.177-182), so an observation without UTC is still charged: its ref plus tag 1 instead of
// 9 (legacy charge(observation), downtime_recovery.cpp l.44-46), 8 less. F with 2,035
// budget rows is 8,388,431 (I2), so 8,388,423; keyed fields 23 + |epoch_ref|. Preview and
// replay: epoch_ref 162 reaches exactly 8,388,608. Wait adds the snapshot and its RecordRef
// (85, I2): 77. Resolve, 2,034 rows (8,384,309 - 8, I6), adds snapshot 75, command 25,
// granted access 49 and three 40-byte RecordRefs (3 x 44): 4,003. The exact fit is charged
// in full, then legacy validation refuses coverage without both UTCs (l.252): InvalidInput.
// One more epoch_ref byte is InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I21ObservationUtcAbsentChargedOnEveryPath) {
    static const EntryEpoch cases[]{{"preview", Entry::Preview, 162},
                                    {"replay", Entry::Replay, 162},
                                    {"wait", Entry::Wait, 77},
                                    {"resolve", Entry::Resolve, 4'003}};
    const std::string ref(40, 'r');
    for (const bool restart : {false, true})
        for (const auto &row : cases)
            for (const bool over : {false, true}) {
                SCOPED_TRACE(testing::Message() << (restart ? "restart" : "checkpoint") << ", "
                                                << row.name << (over ? ", one over" : ""));
                const auto epoch = row.epoch + (over ? 1 : 0);
                auto c = row.entry == Entry::Resolve ? resolve_budget_context(epoch, ref)
                                                     : budget_context(epoch);
                (restart ? c.input.original.restart : c.input.original.checkpoint).utc.reset();
                refuses_on(row.entry, c, over ? Want::InputLimit : Want::InvalidInput);
            }
}

// 1133.33 re-test of survivor proof 3 (schedule facts unavailable): the bound in that proof
// assumed valid pause reasons, but charging runs before validation, and PauseReasons is a set
// of a plain enum, so out-of-range reasons are charged 1 each (l.38) before validate_pause
// refuses them (l.161-166). F with schedule facts unavailable (Coverage): basis 4, fixed 22,
// config 11, pause N + 4, "o-checkpoint" 12 + 9, "o-restart" 9 + 9, gap "gap" 3 + 16, schedule
// tag 1 (l.68-71): 100 + N; keyed fields 23 + |epoch_ref|. With N = 8,388,285, preview and
// replay reach exactly 8,388,608 at epoch_ref 200; wait adds 85 (I2): 115; resolve adds the
// snapshot 75, command 25, access 49 and three "record" RecordRefs 30 (179, I20): 21. The exact
// fit is InvalidInput; one more epoch_ref byte is InputLimit.
TEST(DowntimeRecoveryKeyedRecords, I22ScheduleUnavailableChargedOnEveryPath) {
    static const EntryEpoch cases[]{{"preview", Entry::Preview, 200},
                                    {"replay", Entry::Replay, 200},
                                    {"wait", Entry::Wait, 115},
                                    {"resolve", Entry::Resolve, 21}};
    PauseReasons filler;
    for (int i = 0; i < 8'388'285; ++i)
        filler.emplace_hint(filler.end(), static_cast<PauseReason>(1'000 + i));
    ASSERT_EQ(filler.size(), 8'388'285U);
    for (const auto &row : cases)
        for (const bool over : {false, true}) {
            SCOPED_TRACE(testing::Message() << row.name << (over ? ", one over" : ""));
            Fixture f;
            f.legacy_unavailable = RecoveryScheduleUnavailable::Coverage;
            f.delivery.epoch_ref.assign(row.epoch + (over ? 1 : 0), 'e');
            auto c = context(Policy::Review, Choice::Freeze, std::move(f),
                             k03_record_for(Policy::Review));
            std::swap(c.input.original.pause.reasons, filler); // O(1); restored below
            refuses_on(row.entry, c, over ? Want::InputLimit : Want::InvalidInput);
            std::swap(c.input.original.pause.reasons, filler);
        }
}

// R1133I5-2: a correction_access whose permission_revision is absent (valid only when its
// state is denied or unknown, downtime_recovery.cpp l.333-338) is charged tag 1, state 1 and
// the absent revision's tag 1 (l.118-121): 2 more than I6, so epoch_ref 4,092 fits exactly
// and resolves (the command carries no correction, so correction access is never read,
// l.720-722); 4,093 is InputLimit. I8 pins the present revision.
TEST(DowntimeRecoveryKeyedRecords, I23ResolveCorrectionAccessWithoutPermissionRevision) {
    for (const auto state : {TimerEditorialAccessState::denied, TimerEditorialAccessState::unknown})
        for (const bool over : {false, true}) {
            SCOPED_TRACE(testing::Message()
                         << static_cast<int>(state) << (over ? ", one over" : ""));
            auto c = resolve_budget_context(over ? 4'093 : 4'092, "record7");
            c.auth().authorization.correction_access = TimerEditorialAccess{state, nullopt};
            if (over)
                refuses_resolve(c, Want::InputLimit);
            else
                EXPECT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(c)));
        }
}

// ---- Fix round 7 (owner X2: A, advisor 1133.35): production tariff on every entry ----

// One production tariff row of downtime_recovery_keyed_tests.cpp (arithmetic there): its
// input, exact-fit epoch_ref, and the oracle's available record parts at that fit.
struct TariffRow {
    const char *name;
    Fixture f;
    std::size_t epoch;
    RecoveryKeyedClosure closure;
    std::vector<RecoveryScheduleTraceEntry> trace;
    std::vector<Choice> choices;
    bool hold_at_fit; // the legacy preview holds Review (Review policy only, I17)
};
std::vector<TariffRow> production_tariff_rows() {
    std::vector<TariffRow> rows;
    // I16: K05 itself (Freeze, gap Unknown): 4,054 rows, no Count, no trace.
    rows.push_back({"I16", k05(4'053), 1'722, k05_closure(4'054), {}, {Choice::Freeze}, false});
    // I13: Count with three pendings and a gap, "U" stopped at its start (no merged window).
    // Count enters S at 1,000 and leaves at 2,000 (the I13 comment).
    auto i13 = k05(4'053);
    i13.policy = Policy::CountElapsed;
    i13.gap = true;
    i13.pause = {.stream_offline_pending_ms = 1,
                 .client_disconnect_pending_ms = 1,
                 .stream_unknown_pending_ms = 1,
                 .stream_unknown_notice = true};
    i13.retained = {{"U", key(-day), window(-day, 1'000 - day), at(-day)}};
    i13.delivery.retained_delivery_keys = 1;
    auto c13 = k05_closure(4'054);
    c13.retained = {row("U", key(-day), -day, 1'000 - day, at(-day))};
    rows.push_back({"I13",
                    i13,
                    1'510,
                    c13,
                    {{at(1'000), entered}, {at(2'000), left}},
                    {Choice::Freeze, Choice::CountElapsed},
                    false});
    // I17: Review, hard end at restart (the key at D fenced: days 0-4,035 selected), {Manual},
    // unstopped "U" first in the merged windows; Count's Schedule edges on days 0-4,035.
    for (const bool pending : {false, true}) {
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
        auto closure = k05_closure(4'036);
        closure.retained = {row("U", key(-day), -day, 1'000 - day)};
        closure.merged.insert(closure.merged.begin(), window(-day, 1'000 - day));
        std::vector<RecoveryScheduleTraceEntry> trace;
        for (std::int64_t d = 0; d < 4'036; ++d) {
            trace.push_back({at(d * day + 1'000), entered});
            trace.push_back({at(d * day + 2'000), left});
        }
        rows.push_back({pending ? "I17 pendings" : "I17",
                        f,
                        pending ? 3'334U : 3'406U,
                        closure,
                        trace,
                        {Choice::Freeze, Choice::CountElapsed},
                        true});
    }
    return rows;
}

// R1133I6-1: replay, wait and resolve run the production tariff too (keyed l.508, reached at
// l.581, l.614 and l.698), so I13, I16 and I17 run through each of them. At the exact fit
// the record is the oracle's available one: the legacy preview (header l.159-160) with the
// row's closure, trace and choices. One byte over, production is ReconstructionLimit, so the
// record is the oracle's unavailable one (header l.159-163): the legacy preview under that
// schedule fact, frontier 0, no rows or trace, Freeze only; configured Count or Review takes
// the hold. Either record is the production preview, so admission passes (l.49-52).
// Expected: replay returns the record's preview; wait equals the legacy wait on the same
// snapshot (R07); resolve selects the record's Freeze where it holds Review (V02, R07) and is
// StaleReview where it has no hold (legacy resolution, downtime_recovery.cpp l.688).
TEST(DowntimeRecoveryKeyedRecords, I24ProductionTariffRowsOnReplayWaitResolve) {
    for (const auto &t : production_tariff_rows())
        for (const bool over : {false, true}) {
            SCOPED_TRACE(testing::Message() << t.name << (over ? ", one over" : ", exact fit"));
            const std::string epoch(t.epoch + (over ? 1 : 0), 'e');
            auto f = t.f;
            f.delivery.epoch_ref = epoch;
            auto c =
                context(t.f.policy, Choice::Freeze, std::move(f),
                        [&](const RecoveryKeyedInput &in) -> RecoveryKeyedPreview {
                            if (!over)
                                return {recovery_keyed_version_v1,
                                        "D",
                                        epoch,
                                        legacy_of(in.original),
                                        t.closure,
                                        t.trace,
                                        t.choices};
                            auto original = in.original;
                            original.schedule = RecoveryScheduleUnavailable::ReconstructionLimit;
                            return {recovery_keyed_version_v1,
                                    "D",
                                    epoch,
                                    legacy_of(original),
                                    RecoveryKeyedUnavailability{Keyed::ReconstructionLimit, at(0)},
                                    {},
                                    {Choice::Freeze}};
                        });
            const bool hold = over ? t.f.policy != Policy::Freeze : t.hold_at_fit;
            ASSERT_EQ(c.record.preview.preview.review_hold.has_value(), hold);
            if (over) { // R1133I7-2: the unavailable shape (header l.161-162)
                EXPECT_FALSE(c.record.preview.preview.count_elapsed);
                EXPECT_EQ(c.record.preview.preview.schedule_unavailable,
                          RecoveryScheduleUnavailable::ReconstructionLimit);
            }

            const auto replayed = replay(c);
            ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replayed));
            expect_same(std::get<RecoveryKeyedPreview>(replayed), c.record.preview);

            const auto waited = wait_on(c);
            const auto legacy = observe_recovery_review_wait(c.snapshot.review);
            ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(legacy));
            ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(waited));
            EXPECT_EQ(std::get<RecoveryReviewWait>(waited).deadline,
                      std::get<RecoveryReviewWait>(legacy).deadline);
            expect_proposal(std::get<RecoveryReviewWait>(waited).held,
                            std::get<RecoveryReviewWait>(legacy).held);

            if (!hold) {
                refuses_resolve(c, Want::StaleReview);
                continue;
            }
            const auto resolved = resolve(c);
            ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolved));
            const auto &resolution = std::get<RecoveryKeyedReviewResolution>(resolved);
            EXPECT_EQ(resolution.record, c.record.ref);
            expect_proposal(resolution.resolution.selected_at_restart,
                            c.record.preview.preview.freeze);
        }
}

// R1133I7-1: the #720 delivery ceiling's retained arm (header l.21, l.194-195; keyed l.243).
// K09's input (no schedule, Review) selects no key, so retained keys alone meet the ceiling:
// 16,384 is the K09 available record, 16,385 the oracle's unavailable one (legacy preview
// under ReconstructionLimit, frontier 0, Freeze only, Review hold; l.159-163). No other limit
// or reason applies. Every entry must agree: preview, replay, legacy wait, resolve to Freeze.
TEST(DowntimeRecoveryKeyedRecords, I25RetainedKeysAloneMeetDeliveryCeiling) {
    for (const std::size_t keys : {16'384U, 16'385U}) {
        SCOPED_TRACE(keys);
        const bool over = keys == 16'385U;
        Fixture f;
        f.schedules.clear();
        f.delivered.clear();
        f.timer = main_at(9'000);
        f.restart = 4'000;
        f.delivery.retained_delivery_keys = keys;
        auto c = context(Policy::Review, Choice::Freeze, std::move(f),
                         [&](const RecoveryKeyedInput &in) -> RecoveryKeyedPreview {
                             if (!over)
                                 return k09_record(in);
                             auto original = in.original;
                             original.schedule = RecoveryScheduleUnavailable::ReconstructionLimit;
                             return {recovery_keyed_version_v1,
                                     "D",
                                     "E",
                                     legacy_of(original),
                                     RecoveryKeyedUnavailability{Keyed::ReconstructionLimit, at(0)},
                                     {},
                                     {Choice::Freeze}};
                         });
        EXPECT_EQ(c.record.preview.preview.count_elapsed.has_value(), !over);
        ASSERT_TRUE(c.record.preview.preview.review_hold);

        const auto previewed = preview_keyed_downtime_recovery(c.input);
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(previewed));
        expect_same(std::get<RecoveryKeyedPreview>(previewed), c.record.preview);
        const auto replayed = replay(c);
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replayed));
        expect_same(std::get<RecoveryKeyedPreview>(replayed), c.record.preview);

        const auto waited = wait_on(c);
        const auto legacy = observe_recovery_review_wait(c.snapshot.review);
        ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(legacy));
        ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(waited));
        EXPECT_EQ(std::get<RecoveryReviewWait>(waited).deadline,
                  std::get<RecoveryReviewWait>(legacy).deadline);
        expect_proposal(std::get<RecoveryReviewWait>(waited).held,
                        std::get<RecoveryReviewWait>(legacy).held);

        const auto resolved = resolve(c);
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolved));
        const auto &resolution = std::get<RecoveryKeyedReviewResolution>(resolved);
        EXPECT_EQ(resolution.record, c.record.ref);
        expect_proposal(resolution.resolution.selected_at_restart, c.record.preview.preview.freeze);
    }
}

// C1133-8 (advisor 1133.40): an empty delivery_basis_ref, epoch_ref or keyed record_ref is
// InvalidInput, as the legacy empty references are (fixture l.362-468). One row per
// reference per entry that takes it (header l.88-92, l.197-301); each row empties that one
// input of a baseline shown valid on every entry, then makes one call.
TEST(DowntimeRecoveryKeyedRecords, I30EmptyKeyedReferencesAreInvalidInput) {
    enum Call { Preview, Replay, Wait, Resolve }; // not the file-scope Entry (R1133I9-7)
    const char *const entry_names[] = {"preview", "replay", "wait", "resolve"};
    const std::vector<std::tuple<const char *, std::vector<Call>, std::function<void(Ctx &)>>>
        rows{{"delivery_basis_ref", {Preview, Replay, Wait, Resolve},
              [](Ctx &c) { c.input.delivery.delivery_basis_ref.clear(); }},
             {"epoch_ref", {Preview, Replay, Wait, Resolve},
              [](Ctx &c) { c.input.delivery.epoch_ref.clear(); }},
             {"record.ref", {Replay, Wait, Resolve}, [](Ctx &c) { c.record.ref.record_ref.clear(); }},
             {"snapshot.record", {Wait, Resolve},
              [](Ctx &c) { c.snapshot.record.record_ref.clear(); }},
             {"command.expected_record", {Resolve},
              [](Ctx &c) { c.command.expected_record.record_ref.clear(); }},
             {"authorization record", {Resolve}, [](Ctx &c) { c.auth().record.record_ref.clear(); }}};
    auto base = context(Policy::Review);
    ASSERT_TRUE(
        std::holds_alternative<RecoveryKeyedPreview>(preview_keyed_downtime_recovery(base.input)));
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedPreview>(replay(base)));
    ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(wait_on(base)));
    ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(base)));
    for (const auto &[name, entries, fault] : rows)
        for (const auto entry : entries) {
            SCOPED_TRACE(testing::Message() << name << " empty, " << entry_names[entry]);
            auto c = context(Policy::Review);
            fault(c);
            if (entry == Preview)
                expect_refused<RecoveryKeyedPreviewRefusal>(
                    preview_keyed_downtime_recovery(c.input), Want::InvalidInput);
            else if (entry == Replay)
                refuses_replay(c, Want::InvalidInput);
            else if (entry == Wait)
                refuses_wait(c, Want::InvalidInput);
            else
                refuses_resolve(c, Want::InvalidInput);
        }
}

// 1133.41 (2): in the stored record, an empty record_ref is InvalidInput after stored
// InputLimit and before stored UnknownVersion and the binding checks. Each row pairs it with
// one other condition, in every entry that has it; alone, each condition refuses with its
// own value (record_faults, snapshot_faults, resolve_faults). Denied access: V04.
TEST(DowntimeRecoveryKeyedRecords, I33EmptyStoredRecordRefOrderPairs) {
    const std::vector<Entry> stored{Entry::Replay, Entry::Wait, Entry::Resolve};
    const std::vector<
        std::tuple<const char *, std::vector<Entry>, std::function<void(Ctx &)>, Want>>
        pairs{{"16,385 selected rows", stored,
               [](Ctx &c) { rows(c).selected.resize(16'385, rows(c).selected.at(0)); },
               Want::InputLimit},
              {"stored row ref over the reference limit (output tariff, R1133P-1)", stored,
               [](Ctx &c) { rows(c).selected.at(0).schedule_ref = long_ref; }, Want::InputLimit},
              // R1133P-3: one byte over the output tariff (l.54-65) in each keyed variant. K03's
              // Review preview is 75 bytes besides epoch_ref; with a closure of one retained and
              // one selected row "S", one merged window, one trace entry and one Freeze
              // transition and slice, 65 + 27 + 27 + 16 + 9 + 10 + 16 = 170. R1133P-4: each
              // proposal part charges for each caller (l.124-139): Freeze reason 1, Count 50,
              // hold transition and slice 26, so 247. R1133P-5 (each argument kind, l.128-185):
              // gap present +1, schedule absent -1, nine pendings +72, a stopped row beside each
              // running row +70, so 389; frontier absent, no hold, an empty Count: 66.
              {"unavailability preview one byte over", stored,
               [](Ctx &c) {
                   c.record.preview = k03_record_for(Policy::Review)(c.input);
                   c.record.preview.epoch_ref.assign(recovery_keyed_max_output_bytes - 74, 'e');
               },
               Want::InputLimit},
              {"unavailability preview, frontier absent, one byte over", stored,
               [](Ctx &c) {
                   c.record.preview = k03_record_for(Policy::Review)(c.input);
                   c.record.preview.keyed =
                       RecoveryKeyedUnavailability{Keyed::ReconstructionLimit, nullopt};
                   pv(c).count_elapsed = RecoveryTimerProposal{main_at(3'500), {}, {}, {}};
                   pv(c).review_hold = nullopt;
                   c.record.preview.epoch_ref.assign(recovery_keyed_max_output_bytes - 65, 'e');
               },
               Want::InputLimit},
              {"closure preview one byte over", stored,
               [](Ctx &c) {
                   c.record.preview = k03_record_for(Policy::Review)(c.input);
                   const auto stopped = row("S", key(2'000), 2'000, 6'000, at(5'000));
                   c.record.preview.keyed = RecoveryKeyedClosure{
                       {stopped, s_row}, {stopped, s_row}, {window(2'000, 6'000)}};
                   c.record.preview.count_schedule_trace = {{at(2'000), entered}};
                   pv(c).freeze.transitions = {finished};
                   pv(c).freeze.progression = {slice};
                   pv(c).freeze.pause.reasons = {PauseReason::RecoveryReview};
                   pv(c).count_elapsed =
                       RecoveryTimerProposal{main_at(3'500),
                                             {.reasons = {PauseReason::RecoveryReview}},
                                             {finished},
                                             {slice}};
                   pv(c).review_hold->transitions = {finished};
                   pv(c).review_hold->progression = {slice};
                   pv(c).gap_unavailable = RecoveryGapUnavailable::Unknown;
                   pv(c).schedule_unavailable = nullopt;
                   for (auto *p : {&pv(c).freeze, &*pv(c).count_elapsed, &*pv(c).review_hold})
                       p->pause.stream_offline_pending_ms = p->pause.client_disconnect_pending_ms =
                           p->pause.stream_unknown_pending_ms = 5;
                   c.record.preview.epoch_ref.assign(recovery_keyed_max_output_bytes - 388, 'e');
               },
               Want::InputLimit},
              {"record ref version 2", stored, [](Ctx &c) { c.record.ref.version = 2; },
               Want::InvalidInput},
              {"preview version 2", stored, [](Ctx &c) { c.record.preview.version = 2; },
               Want::InvalidInput},
              {"snapshot record other",
               {Entry::Wait, Entry::Resolve},
               [](Ctx &c) { c.snapshot.record.record_ref = "other"; },
               Want::InvalidInput},
              {"command record other",
               {Entry::Resolve},
               [](Ctx &c) { c.command.expected_record.record_ref = "other"; },
               Want::InvalidInput}};
    for (const auto &[name, entries, other, want] : pairs)
        for (const auto entry : entries) {
            SCOPED_TRACE(testing::Message() << name << ", entry " << static_cast<int>(entry));
            auto c = context(Policy::Review);
            c.record.ref.record_ref.clear();
            other(c);
            refuses_on(entry, c, want);
        }
    // R1133P-2: every stored count and reference limit of record_faults (l.43-51), except the
    // record_ref limit, which an empty record_ref cannot exceed.
    for (const auto &[name, fault, want] : record_faults())
        if (want == Want::InputLimit && name != "record_ref over the reference limit")
            for (const auto entry : stored) {
                SCOPED_TRACE(testing::Message() << name << ", entry " << static_cast<int>(entry));
                auto c = context(Policy::Review);
                c.record.ref.record_ref.clear();
                fault(c);
                refuses_on(entry, c, want);
            }
}

// R1133I9-10 (advisor reading 1133.42): in replay and wait, ReviewAlreadyPending follows the
// whole stored-record admission block (header l.177-180), so stored InputLimit wins here.
TEST(DowntimeRecoveryKeyedRecords, I35StoredInputLimitBeforeReviewAlreadyPending) {
    auto c = context(Policy::CountElapsed);
    rows(c).selected.resize(16'385, rows(c).selected.at(0));
    c.input.original.pause.reasons = {PauseReason::RecoveryReview};
    refuses_replay(c, Want::InputLimit);
    refuses_wait(c, Want::InputLimit);
}

// R1133I9-13 (PL): each empty caller reference against the combined caller budget over by one
// byte (header l.35-41), which only the last caller charge exceeds: InputLimit (l.177-178).
// Contexts of I2 (wait), I6 (granted) and I7 (refused); a padding reference takes the freed bytes.
TEST(DowntimeRecoveryKeyedRecords, I36EmptyCallerRefsAgainstCombinedBudget) {
    for (const int call : {0, 1, 2}) // wait, resolve granted, resolve refused
        for (std::size_t r = 0; r < (call == 0 ? 3U : call == 1 ? 5U : 4U); ++r) {
            SCOPED_TRACE(testing::Message() << "call " << call << ", reference " << r);
            auto c = call == 0   ? budget_context(70)
                     : call == 1 ? resolve_budget_context(4'095, "record7")
                                 : resolve_budget_context(4'087, std::string(40, 'r'));
            if (call == 2)
                c.access = RecoveryReviewAccessRefusal::Denied;
            std::string *refs[] = {&c.input.delivery.delivery_basis_ref, &c.input.delivery.epoch_ref,
                                   &c.snapshot.record.record_ref, &c.command.expected_record.record_ref,
                                   call == 1 ? &c.auth().record.record_ref : nullptr};
            (r == 0 ? *refs[1] : *refs[0]).append(refs[r]->size(), 'p');
            refs[r]->clear();
            if (call == 0)
                refuses_wait(c, Want::InputLimit);
            else
                refuses_resolve(c, Want::InputLimit);
        }
}

// R1133I9-14 (PH1, PH2a, PH2b; 1133.42): every stored-block member, not only InputLimit (I35),
// comes before ReviewAlreadyPending in replay and wait.
TEST(DowntimeRecoveryKeyedRecords, I37StoredBlockBeforeReviewAlreadyPending) {
    const std::vector<std::pair<std::function<void(Ctx &)>, Want>> members{
        {[](Ctx &c) { c.record.ref.record_ref.clear(); }, Want::InvalidInput},
        {[](Ctx &c) { c.record.ref.version = 2; }, Want::UnknownVersion},
        {[](Ctx &c) { c.record.preview.version = 2; }, Want::UnknownVersion}};
    for (std::size_t i = 0; i < members.size(); ++i) {
        SCOPED_TRACE(i);
        auto c = context(Policy::CountElapsed);
        members[i].first(c);
        c.input.original.pause.reasons = {PauseReason::RecoveryReview};
        refuses_replay(c, members[i].second);
        refuses_wait(c, members[i].second);
    }
}
} // namespace
