// SPDX-License-Identifier: GPL-3.0-or-later
// CORE-009 T2c: refusal-order positions of keyed replay, wait and resolve (#1133; advisor
// 1133.14-.18; R1133T2b-15, -16, V1133T2b-8). The stored record is oracle K01's literal
// closure, trace and choices with the legacy preview (header l.159-160), never the keyed
// preview under test (1133.7). Each row names its one or two faults.
#include "downtime_recovery_keyed_fixture.hpp"

namespace {
using namespace keyed_fixture;

RecoveryKeyedPreview k01_record(const RecoveryKeyedInput &in) {
    return {recovery_keyed_version_v1,
            "D",
            "E",
            legacy_of(in.original),
            RecoveryKeyedClosure{{}, {row("S", key(2'000), 2'000, 6'000)}, {window(2'000, 6'000)}},
            {{at(2'000), RecoveryScheduleMembership::Entered},
             {at(6'000), RecoveryScheduleMembership::Left}},
            {Choice::Freeze, Choice::CountElapsed}};
}

// A valid baseline bound to record "record": Review pending, decision observed at 9,000.
struct Ctx {
    Fixture f;
    RecoveryKeyedInput input;
    RecoveryKeyedRecord record;
    RecoveryKeyedReviewSnapshot snapshot;
    RecoveryKeyedReviewCommand command;
    RecoveryKeyedReviewAccess access;
};
Ctx context(Policy policy, Choice choice) {
    Ctx c{{}, {}, {}, {}, {}, RecoveryReviewAccessRefusal::Denied};
    c.f.policy = policy;
    c.input = c.f.input();
    c.record = {{"record", recovery_keyed_version_v1}, k01_record(c.input)};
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
using Fault = std::function<void(Ctx &)>;

// The preview (when asked), replay and wait for every policy; resolve under Review (it
// needs the hold) for every choice, with access as given.
void in_every_call(const Fault &fault, Want want, bool replay = true, bool wait = true,
                   bool preview = false) {
    for (const auto policy : policies) {
        SCOPED_TRACE(testing::Message() << "policy " << static_cast<int>(policy));
        if (auto c = context(policy, Choice::Freeze); preview) {
            fault(c);
            expect_refused<RecoveryKeyedPreviewRefusal>(preview_keyed_downtime_recovery(c.input),
                                                        want);
        }
        if (replay) {
            auto c = context(policy, Choice::Freeze);
            fault(c);
            expect_refused<RecoveryKeyedReplayRefusal>(
                replay_keyed_downtime_recovery(c.input, c.record), want);
        }
        if (wait) {
            auto c = context(policy, Choice::Freeze);
            fault(c);
            expect_refused<RecoveryKeyedWaitRefusal>(
                observe_keyed_recovery_review_wait(c.input, c.record, c.snapshot), want);
        }
    }
    for (const auto choice : {Choice::Freeze, Choice::CountElapsed}) {
        SCOPED_TRACE(testing::Message() << "resolve, choice " << static_cast<int>(choice));
        auto c = context(Policy::Review, choice);
        fault(c);
        expect_refused<RecoveryKeyedReviewRefusal>(
            resolve_keyed_recovery_review(c.input, c.record, c.snapshot, c.command, c.access),
            want);
    }
}

// Both faults, in this order.
Fault both(Fault a, Fault b) {
    return [a, b](Ctx &c) { a(c), b(c); };
}

// R1133T2b-15 and V1133T2b-8: every caller-input bound and validation check comes before
// the access refusal (header l.177-178), so Denied and Unknown callers get the caller-input
// refusal. Stored-record checks stay behind access (l.289-290) and are not asserted here.
// The authorization's own record ref exists only on the granted path, so it has no row.
TEST(DowntimeRecoveryKeyedOrder, CallerInputRefusalsPrecedeRefusedAccess) {
    std::vector<std::pair<std::string, std::pair<Fault, Want>>> cases;
    for (const auto &input : input_faults())
        if (input.want != Want::ReviewAlreadyPending) // StaleReview in resolve, after access
            cases.push_back(
                {input.name, {[fault = input.fault](Ctx &c) { fault(c.f, c.input); }, input.want}});
    const std::vector<std::pair<std::string, std::pair<Fault, Want>>> refs{
        {"snapshot episode over the reference limit",
         {[](Ctx &c) { c.snapshot.review.episode_ref = long_ref; }, Want::InputLimit}},
        {"snapshot record ref over the reference limit",
         {[](Ctx &c) { c.snapshot.record.record_ref = long_ref; }, Want::InputLimit}},
        {"empty snapshot episode",
         {[](Ctx &c) { c.snapshot.review.episode_ref.clear(); }, Want::InvalidInput}},
        {"snapshot record version 2 (V1133T2b-8)",
         {[](Ctx &c) { c.snapshot.record.version = 2; }, Want::UnknownVersion}},
        {"command operation over the reference limit",
         {[](Ctx &c) { c.command.command.operation_ref = long_ref; }, Want::InputLimit}},
        {"command record ref over the reference limit",
         {[](Ctx &c) { c.command.expected_record.record_ref = long_ref; }, Want::InputLimit}},
        {"empty command operation",
         {[](Ctx &c) { c.command.command.operation_ref.clear(); }, Want::InvalidInput}},
        {"command record version 2 (V1133T2b-8)",
         {[](Ctx &c) { c.command.expected_record.version = 2; }, Want::UnknownVersion}},
        // R1133I9-4 (1133.40): empty caller record refs are InvalidInput before access.
        {"empty snapshot record ref",
         {[](Ctx &c) { c.snapshot.record.record_ref.clear(); }, Want::InvalidInput}},
        {"empty command record ref",
         {[](Ctx &c) { c.command.expected_record.record_ref.clear(); }, Want::InvalidInput}}};
    cases.insert(cases.end(), refs.begin(), refs.end());
    for (const auto choice : {Choice::Freeze, Choice::CountElapsed})
        for (const auto refusal :
             {RecoveryReviewAccessRefusal::Denied, RecoveryReviewAccessRefusal::Unknown})
            for (const auto &[name, fault_want] : cases) {
                SCOPED_TRACE(testing::Message() << name << ", choice " << static_cast<int>(choice)
                                                << ", access " << static_cast<int>(refusal));
                auto c = context(Policy::Review, choice);
                fault_want.first(c);
                c.access = refusal;
                expect_refused<RecoveryKeyedReviewRefusal>(
                    resolve_keyed_recovery_review(c.input, c.record, c.snapshot, c.command,
                                                  c.access),
                    fault_want.second);
            }
}

// R1133T2b-16: order positions of header l.177-180, in every call that has them.
TEST(DowntimeRecoveryKeyedOrder, OrderPositionsInEveryCall) {
    // (a) Caller InputLimit and InvalidInput before the caller UnknownVersion.
    in_every_call(
        [](Ctx &c) {
            c.input.version = 2;
            c.input.original.basis.timer_lineage = long_ref;
        },
        Want::InputLimit);
    in_every_call(
        [](Ctx &c) {
            c.input.version = 2;
            c.input.original.restart.observation_ref.clear();
        },
        Want::InvalidInput);
    // (b) Caller inputs before the stored record (resolve under granted access).
    in_every_call(
        [](Ctx &c) {
            c.input.original.restart.observation_ref.clear();
            c.record.ref.record_ref = long_ref;
        },
        Want::InvalidInput);
    // (c) Stored-record size before the stored version, in wait and resolve.
    in_every_call(
        [](Ctx &c) {
            c.record.ref.record_ref = long_ref;
            c.record.ref.version = 2;
        },
        Want::InputLimit, false);
}

// R1133I9-8 (1133.43): an empty caller reference (1133.40) is caller InvalidInput: after every
// caller InputLimit, before the caller UnknownVersion (header l.177-178), in each call taking it.
TEST(DowntimeRecoveryKeyedOrder, EmptyCallerRefsBetweenInputLimitAndVersion) {
    struct Ref {
        Fault empty, over_limit;
        bool all, wait;
    };
    const Fault lineage = [](Ctx &c) { c.input.original.basis.timer_lineage = long_ref; };
    const Fault version = [](Ctx &c) { c.input.version = 2; };
    const std::vector<Ref> refs{
        {[](Ctx &c) { c.input.delivery.delivery_basis_ref.clear(); }, lineage, true, true},
        {[](Ctx &c) { c.input.delivery.epoch_ref.clear(); }, lineage, true, true},
        {[](Ctx &c) { c.snapshot.record.record_ref.clear(); },
         [](Ctx &c) { c.snapshot.review.episode_ref = long_ref; }, false, true},
        {[](Ctx &c) { c.command.expected_record.record_ref.clear(); },
         [](Ctx &c) { c.command.command.operation_ref = long_ref; }, false, false},
        // R1133I9-12 (PF): the authorization record ref is a caller RecordRef too (l.41).
        {[](Ctx &c) { std::get<1>(c.access).record.record_ref.clear(); }, lineage, false, false}};
    for (const auto &r : refs) { // PA, PB: before UnknownVersion; PC, PD: after InputLimit.
        SCOPED_TRACE(testing::Message() << "reference row " << &r - refs.data());
        in_every_call(both(r.empty, version), Want::InvalidInput, r.all, r.wait, r.all);
        in_every_call(both(r.empty, r.over_limit), Want::InputLimit, r.all, r.wait, r.all);
    }
}

// R1133I9-13 (PM1): the same pairs with a caller limit charged after the reference (header
// l.35-41, l.192), so the empty check cannot sit before or between the caller charges either.
TEST(DowntimeRecoveryKeyedOrder, EmptyCallerRefsBeforeLaterChargedLimit) {
    const Fault schedules129 = [](Ctx &c) {
        for (int i = 0; i < 128; ++i)
            c.f.add("S" + std::to_string(1'000 + i), 43'200'000, 1'000);
        c.input = c.f.input();
    };
    in_every_call(both(schedules129, [](Ctx &c) { c.input.delivery.delivery_basis_ref.clear(); }),
                  Want::InputLimit, true, true, true);
    in_every_call(both(schedules129, [](Ctx &c) { c.input.delivery.epoch_ref.clear(); }),
                  Want::InputLimit, true, true, true);
}
} // namespace
