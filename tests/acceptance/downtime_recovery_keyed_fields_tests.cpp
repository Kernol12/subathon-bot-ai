// SPDX-License-Identifier: GPL-3.0-or-later
// CORE-009 T2f (#1133, owner item K2, advisor 1133.25): granted-access single-field refusal
// sweep for the 27 fields of fact-check t2c11-0701345d. Each case changes one input of a
// baseline first shown to wait or resolve, so exactly one header or legacy conjunct fails.
// The command-only (C) and authorization-only (A) lanes are separate; nothing is echoed.
// Expected refusals come from header l.35-41 and l.177-182 and the legacy lines cited per
// row (core/src/downtime_recovery.cpp, pause_policy.cpp), never from a keyed call (1133.7).
// Every refusal here is InputLimit or InvalidInput, which l.177-182 order before access,
// the stored record, binding, StaleReview, deadline and correction rules.
#include "downtime_recovery_keyed_fixture.hpp"

namespace {
using namespace keyed_fixture;
using Editorial = TimerEditorialAccessState;
using Refund = RefundDeficitPolicy;

// ---- Baseline, copied from T2b (390f4ae2 l.16-27, l.28-52, l.98-134; coordinator Q6) ----

// Oracle K01 (any policy, restart 8,500): closure, trace and choices are K01's literals;
// the available closure's preview is the reviewed legacy preview (header l.159-160).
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
// Oracle K03 under configured CountElapsed, all literal: unavailable at frontier 0, Freeze
// Main 3,500 with no pause, no Count, the Review hold, legacy tag ReconstructionLimit,
// admitted Freeze only (header l.159-163).
RecoveryKeyedPreview k03_record(const RecoveryKeyedInput &) {
    const RecoveryTimerProposal freeze{main_at(3'500), {}, {}, {}};
    const RecoveryTimerProposal hold{
        main_at(3'500), {.reasons = {PauseReason::RecoveryReview}}, {}, {}};
    return {recovery_keyed_version_v1,
            "D",
            "E",
            {{"L", "C", "R", "F"},
             Policy::CountElapsed,
             freeze,
             nullopt,
             hold,
             RecoveryDeadlineStatus::Disabled,
             nullopt,
             RecoveryScheduleUnavailable::ReconstructionLimit},
            RecoveryKeyedUnavailability{Keyed::ReconstructionLimit, at(0)},
            {},
            {Choice::Freeze}};
}

// Every input valid: record, snapshot, command and authorization bound to record "record",
// Review pending, decision observed at 9,000.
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
};
using Builder = RecoveryKeyedPreview (*)(const RecoveryKeyedInput &);
Ctx context(Policy policy, Choice choice, Fixture fixture = {}, Builder build = k01_record) {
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

auto wait_on(Ctx &c) { return observe_keyed_recovery_review_wait(c.input, c.record, c.snapshot); }
auto resolve(Ctx &c) {
    return resolve_keyed_recovery_review(c.input, c.record, c.snapshot, c.command, c.access);
}

// ---- Cases: one invalid input each ----

struct Case {
    std::string name;
    std::function<void(Ctx &)> fault;
    Want want;
};
using RefField = std::function<std::string &(Ctx &)>;
// A required reference: over 4,096 bytes is InputLimit (reference() l.68-71), empty is
// InvalidInput (the field's own `!x.empty()` conjunct, cited at the call site).
void add_ref(std::vector<Case> &cases, const std::string &name, RefField field) {
    cases.push_back({name + " over the reference limit", [field](Ctx &c) { field(c) = long_ref; },
                     Want::InputLimit});
    cases.push_back({"empty " + name, [field](Ctx &c) { field(c).clear(); }, Want::InvalidInput});
}
TimerEditorialValues &values(Ctx &c) { return c.snapshot.review.current.values; }

// Snapshot (validate(snapshot) l.343-351, charge l.141-148). Rows S1-S9 of the sweep file.
std::vector<Case> snapshot_cases() {
    std::vector<Case> cases;
    // S1-S4: charge l.142-143, l.147->l.95; validate l.345-347.
    add_ref(cases, "snapshot timer_lineage",
            [](Ctx &c) -> std::string & { return c.snapshot.review.timer_lineage; });
    add_ref(cases, "snapshot facts_bundle_ref",
            [](Ctx &c) -> std::string & { return c.snapshot.review.facts_bundle_ref; });
    add_ref(cases, "snapshot current.revision",
            [](Ctx &c) -> std::string & { return c.snapshot.review.current.revision; });
    add_ref(cases, "snapshot observed_at.observation_ref",
            [](Ctx &c) -> std::string & { return c.snapshot.review.observed_at.observation_ref; });
    // S5: valid_timer l.187-201 via l.348, one conjunct per row (advisor 1133.25 Q2). The
    // (timer, end_mode) pair is the one validated input; rows with awaiting_confirmation set
    // end_mode Confirmation, valid alone, so only the named conjunct fails.
    const auto timer = [&](std::string name, TimerState state,
                           TimerEndMode end_mode = TimerEndMode::Grace) {
        cases.push_back({"snapshot timer: " + name,
                         [state, end_mode](Ctx &c) {
                             values(c).timer = state;
                             values(c).config.end_mode = end_mode;
                         },
                         Want::InvalidInput});
    };
    constexpr auto active = TimerLifecycle::Active, ready = TimerLifecycle::Ready;
    constexpr auto in_main = CountdownPhase::Main, in_grace = CountdownPhase::Grace;
    constexpr auto confirmation = TimerEndMode::Confirmation;
    timer("lifecycle 99 (l.188-189)",
          {static_cast<TimerLifecycle>(99), in_main, 3'500, 3'000, false});
    // Main 0 keeps l.196-197 true for an out-of-range phase.
    timer("phase 99 (l.190)", {active, static_cast<CountdownPhase>(99), 0, 3'000, false});
    timer("main_remaining_ms -1 (l.194)", {active, in_main, -1, 3'000, false});
    timer("grace_remaining_ms -1 (l.194)", {active, in_main, 3'500, -1, false});
    timer("Grace phase while Ready (l.196-197)", {ready, in_grace, 0, 3'000, false});
    timer("Grace phase with Main 1 (l.197)", {active, in_grace, 1, 3'000, false});
    timer("awaiting while Ready (l.199)", {ready, in_main, 0, 3'000, true}, confirmation);
    timer("awaiting while Finished (l.199)", {TimerLifecycle::Finished, in_main, 0, 3'000, true},
          confirmation);
    timer("awaiting in Grace (l.199)", {active, in_grace, 0, 3'000, true}, confirmation);
    timer("awaiting with Main 1 (l.200)", {active, in_main, 1, 3'000, true}, confirmation);
    timer("awaiting under end mode Immediate (l.200)", {active, in_main, 0, 3'000, true},
          TimerEndMode::Immediate);
    timer("awaiting under end mode Grace (l.200)", {active, in_main, 0, 3'000, true},
          TimerEndMode::Grace);
    // S6: config sub-fields, valid_timer l.191-195.
    cases.push_back({"snapshot config end_mode 99 (l.191-192)",
                     [](Ctx &c) { values(c).config.end_mode = static_cast<TimerEndMode>(99); },
                     Want::InvalidInput});
    cases.push_back({"snapshot config grace_reuse 99 (l.193)",
                     [](Ctx &c) { values(c).config.grace_reuse = static_cast<GraceReuse>(99); },
                     Want::InvalidInput});
    cases.push_back({"snapshot config grace_duration_ms -1 (l.195)",
                     [](Ctx &c) { values(c).config.grace_duration_ms = -1; }, Want::InvalidInput});
    // S7, S8: l.348-349.
    cases.push_back({"snapshot time_debt_ms -1 (l.348)",
                     [](Ctx &c) { values(c).time_debt_ms = -1; }, Want::InvalidInput});
    cases.push_back({"snapshot maximum_remaining_ms -1 (l.349)",
                     [](Ctx &c) { values(c).maximum_remaining_ms = -1; }, Want::InvalidInput});
    // S9: validate_pause l.203-211 -> set_pause_reason -> pause_policy.cpp validate_state
    // l.7-21 (pause_policy.hpp l.27). RecoveryReview stays, so NoReviewPending cannot apply.
    const auto pause = [&](std::string name, PauseState state) {
        cases.push_back({"snapshot pause: " + name,
                         [state](Ctx &c) { c.snapshot.review.pause = state; }, Want::InvalidInput});
    };
    constexpr auto review = PauseReason::RecoveryReview;
    pause("reason 99 (l.204-207)", {.reasons = {review, static_cast<PauseReason>(99)}});
    pause("stream offline pending -1 (pp l.9)",
          {.reasons = {review}, .stream_offline_pending_ms = -1});
    pause("stream offline pending while active (pp l.9)",
          {.reasons = {review, PauseReason::StreamOffline}, .stream_offline_pending_ms = 1});
    pause("client pending -1 (pp l.9)", {.reasons = {review}, .client_disconnect_pending_ms = -1});
    pause("client pending while active (pp l.9)",
          {.reasons = {review, PauseReason::DesignatedClientDisconnected},
           .client_disconnect_pending_ms = 1});
    pause("unknown pending -1 (pp l.9)",
          {.reasons = {review}, .stream_unknown_pending_ms = -1, .stream_unknown_notice = true});
    pause("unknown pending while active (pp l.9)",
          {.reasons = {review, PauseReason::StreamStatusUnknown},
           .stream_unknown_pending_ms = 1,
           .stream_unknown_notice = true});
    pause("unknown pending without notice (pp l.19)",
          {.reasons = {review}, .stream_unknown_pending_ms = 1});
    return cases;
}

using CommandField = std::function<RecoveryReviewCommand &(Ctx &)>;
// The command fields of one lane (validate(command) l.353-363, charge(command) l.150-159;
// the authorization's copy through validate(access) l.367 and charge(access) l.164).
// operation_ref is in T2b except its authorization-only II row, added by the caller.
std::vector<Case> command_cases(const std::string &lane, CommandField command) {
    std::vector<Case> cases;
    add_ref(cases, lane + " expected_episode_ref (l.151, l.354)",
            [command](Ctx &c) -> std::string & { return command(c).expected_episode_ref; });
    add_ref(cases, lane + " expected_revision (l.152, l.355)",
            [command](Ctx &c) -> std::string & { return command(c).expected_revision; });
    add_ref(cases, lane + " expected_facts_bundle_ref (l.152, l.355)",
            [command](Ctx &c) -> std::string & { return command(c).expected_facts_bundle_ref; });
    // optional_reference l.46-51 via l.153; there is no InvalidInput clause for reason.
    cases.push_back({lane + " reason over the reference limit (l.153)",
                     [command](Ctx &c) { command(c).reason = long_ref; }, Want::InputLimit});
    // l.356-357. The other lane keeps the loop's choice (advisor 1133.25 Q3).
    cases.push_back({lane + " choice 99 (l.356-357)",
                     [command](Ctx &c) { command(c).choice = static_cast<Choice>(99); },
                     Want::InvalidInput});
    // l.358-361: a negative policy needs requested < 0 (boundary 0, every policy value)...
    for (const auto &[policy, name] : {std::pair{Refund::StopAtZero, "StopAtZero"},
                                       std::pair{Refund::CarryTimeDebt, "CarryTimeDebt"},
                                       std::pair{Refund::RequireReview, "RequireReview"}})
        cases.push_back(
            {lane + " correction requested 0 with " + name + " (l.359)",
             [command, policy](Ctx &c) { command(c).correction = TimerSignedDelta{0, policy}; },
             Want::InvalidInput});
    // C1133T2f-1: a positive request with a named policy also fails requested < 0.
    for (const auto &[policy, name] : {std::pair{Refund::StopAtZero, "StopAtZero"},
                                       std::pair{Refund::CarryTimeDebt, "CarryTimeDebt"},
                                       std::pair{Refund::RequireReview, "RequireReview"}})
        cases.push_back(
            {lane + " correction requested 1,000 with " + name + " (l.359)",
             [command, policy](Ctx &c) { command(c).correction = TimerSignedDelta{1'000, policy}; },
             Want::InvalidInput});
    // ...and a named policy.
    cases.push_back({lane + " correction policy 99 (l.360-361)",
                     [command](Ctx &c) {
                         command(c).correction = TimerSignedDelta{-1'000, static_cast<Refund>(99)};
                     },
                     Want::InvalidInput});
    return cases;
}

// Lane C: command.command only.
std::vector<Case> command_only_cases() {
    return command_cases("command",
                         [](Ctx &c) -> RecoveryReviewCommand & { return c.command.command; });
}

RecoveryReviewAuthorization &authz(Ctx &c) { return c.auth().authorization; }
// Lane A: auth().authorization only (validate(access) l.365-381, charge(access) l.161-175).
std::vector<Case> authorization_only_cases() {
    auto cases = command_cases("authorization command",
                               [](Ctx &c) -> RecoveryReviewCommand & { return authz(c).command; });
    cases.push_back({"empty authorization command operation_ref (l.367->l.354)",
                     [](Ctx &c) { authz(c).command.operation_ref.clear(); }, Want::InvalidInput});
    add_ref(cases, "authorization revision (l.165, l.368)",
            [](Ctx &c) -> std::string & { return authz(c).revision; });
    add_ref(cases, "authorization observation_ref (l.165, l.368)",
            [](Ctx &c) -> std::string & { return authz(c).observation_ref; });
    add_ref(cases, "authorization permission_revision (l.166, l.369)",
            [](Ctx &c) -> std::string & { return authz(c).permission_revision; });
    // The empty actor_ref row is T2b S3 "empty actor".
    cases.push_back({"authorization actor_ref over the reference limit (l.166)",
                     [](Ctx &c) { authz(c).actor_ref = long_ref; }, Want::InputLimit});
    // correction_access: optional_reference l.170, then l.371-375 one conjunct per row.
    const auto editorial = [&](std::string name, TimerEditorialAccess value, Want want) {
        cases.push_back({"authorization correction_access " + name,
                         [value](Ctx &c) { authz(c).correction_access = value; }, want});
    };
    editorial("allowed, permission over the reference limit (l.170)",
              {Editorial::allowed, long_ref}, Want::InputLimit);
    editorial("state 3 without permission (l.371-372)", {static_cast<Editorial>(3), nullopt},
              Want::InvalidInput);
    editorial("allowed without permission (l.373-374)", {Editorial::allowed, nullopt},
              Want::InvalidInput);
    editorial("denied with permission (l.373-374)", {Editorial::denied, "perm"},
              Want::InvalidInput);
    editorial("unknown with permission (l.373-374)", {Editorial::unknown, "perm"},
              Want::InvalidInput);
    editorial("allowed with empty permission (l.375)", {Editorial::allowed, ""},
              Want::InvalidInput);
    // Advisor 1133.25 Q7: the access variant's own enum range (l.378-380).
    cases.push_back({"access refusal 99 (l.378-380)",
                     [](Ctx &c) { c.access = static_cast<RecoveryReviewAccessRefusal>(99); },
                     Want::InvalidInput});
    return cases;
}

// ---- Loop values (advisor 1133.25 Q4, Q5) ----

const char *policy_name(Policy policy) {
    return policy == Policy::Freeze ? "Freeze" : policy == Policy::Review ? "Review" : "Count";
}

// Wait: every policy over the K01 record (T2b S2 precedent).
class F1SnapshotFieldRefusalsInWait : public testing::TestWithParam<Policy> {};

TEST_P(F1SnapshotFieldRefusalsInWait, EveryCase) {
    const auto policy = GetParam();
    auto base = context(policy, Choice::Freeze);
    ASSERT_TRUE(std::holds_alternative<RecoveryReviewWait>(wait_on(base)));
    for (const auto &fault : snapshot_cases()) {
        SCOPED_TRACE(testing::Message() << fault.name << ", policy " << policy_name(policy));
        auto c = context(policy, Choice::Freeze);
        fault.fault(c);
        expect_refused<RecoveryKeyedWaitRefusal>(wait_on(c), fault.want);
    }
}

INSTANTIATE_TEST_SUITE_P(DowntimeRecoveryKeyedFields, F1SnapshotFieldRefusalsInWait,
                         testing::ValuesIn(policies),
                         [](const auto &value) { return std::string(policy_name(value.param)); });

// Resolve: every (policy, choice) whose base resolves. Review admits both choices on K01;
// configured CountElapsed resolves only on an unavailable closure (K03 episode, Freeze);
// configured Freeze never has a Review hold (legacy l.598-602, l.711), see the sweep file.
struct ResolveBase {
    const char *name;
    Policy policy;
    Choice choice;
};
const std::vector<ResolveBase> resolve_bases{
    {"ReviewFreeze", Policy::Review, Choice::Freeze},
    {"ReviewCount", Policy::Review, Choice::CountElapsed},
    {"CountK03Freeze", Policy::CountElapsed, Choice::Freeze}};
Ctx make(const ResolveBase &base) {
    if (base.policy == Policy::CountElapsed)
        return context(Policy::CountElapsed, base.choice, k02(16'384), k03_record);
    return context(base.policy, base.choice);
}

class FieldRefusalsInResolve : public testing::TestWithParam<ResolveBase> {
  protected:
    void sweep(const std::vector<Case> &cases) {
        const auto &loop = GetParam();
        auto base = make(loop);
        ASSERT_TRUE(std::holds_alternative<RecoveryKeyedReviewResolution>(resolve(base)));
        for (const auto &fault : cases) {
            SCOPED_TRACE(testing::Message() << fault.name << ", base " << loop.name);
            auto c = make(loop);
            fault.fault(c);
            expect_refused<RecoveryKeyedReviewRefusal>(resolve(c), fault.want);
        }
    }
};

TEST_P(FieldRefusalsInResolve, F1SnapshotFields) { sweep(snapshot_cases()); }
TEST_P(FieldRefusalsInResolve, F2CommandOnlyFields) { sweep(command_only_cases()); }
TEST_P(FieldRefusalsInResolve, F3AuthorizationOnlyFields) { sweep(authorization_only_cases()); }

INSTANTIATE_TEST_SUITE_P(DowntimeRecoveryKeyedFields, FieldRefusalsInResolve,
                         testing::ValuesIn(resolve_bases),
                         [](const auto &value) { return std::string(value.param.name); });
} // namespace
