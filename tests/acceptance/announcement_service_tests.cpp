// SPDX-License-Identifier: GPL-3.0-or-later
// #832 T1a (advisor 832.53, 832.61, 832.65): the refusal sweep and the C1x rows. Test names carry
// their case-table row; the table is build/evidence/832/t1a-tests/README.md.
#include "announcement_service_fixture.hpp"

namespace {
using namespace announcement_service_t1;
// ---- Refusal sweep (sweep.md): one invalid input per single call on Held{K1, next H1 stuck}.
// Each flag changes one input of the default valid Cancel H1 (or, with `resume`, Resume K1/H1).
enum Input : unsigned {
    as_is = 0,
    resume = 1U << 0U,
    not_admitted = 1U << 1U,
    command_denied = 1U << 2U,
    command_unknown = 1U << 3U,
    read_denied = 1U << 4U,
    read_unknown = 1U << 5U,
    malformed = 1U << 6U,
    hidden = 1U << 7U,
    former = 1U << 8U,
    other_head = 1U << 9U,
    no_facts = 1U << 10U,
    eligible = 1U << 11U,
    other_next = 1U << 12U,
    other_hold = 1U << 13U,
    continue_queue = 1U << 14U,
    empty_echo = 1U << 15U,
    empty_hold = 1U << 16U
};
void apply(unsigned input, Knobs &k) {
    const auto on = [input](Input flag) { return (input & flag) != 0U; };
    k.resume = on(resume);
    k.admitted = !on(not_admitted);
    k.command = on(command_denied)    ? Grant::withdrawn
                : on(command_unknown) ? Grant::unavailable
                                      : k.command;
    k.disclosure = on(read_denied)    ? Grant::withdrawn
                   : on(read_unknown) ? Grant::unavailable
                                      : k.disclosure;
    k.choice = on(malformed) ? bad_choice : on(continue_queue) ? Choice::continue_queue : k.choice;
    k.discloses = !on(hidden);
    k.echo = on(former) ? "fixture former owner" : on(empty_echo) ? "" : k.echo;
    k.head = on(other_head) ? H2 : k.head;
    k.next = on(other_next) ? H2 : k.next;
    k.hold = on(other_hold) ? "fixture hold K2" : on(empty_hold) ? "" : k.hold;
    if (on(no_facts)) {
        k.facts.clear();
    }
    if (on(eligible)) {
        k.facts = {{H1, ActionAuthority::current}};
    }
}
struct SweepRow {
    const char *name;
    unsigned input;
    std::optional<JournalLookup> lookup;
    Out expected;
    std::size_t lookups;
    UnitOutcome end{UnitOutcome::committed};
    std::optional<std::string> payload{};
    WorkAdmission admission{WorkAdmission::admitted};
};
const JournalLookup unused = JournalUnused{};
constexpr auto ack = UnitOutcome::committed;
const SweepRow sweep_rows[] = {
    {"OwnerNotAdmitted", not_admitted, unused, Out::unavailable, 0},
    {"CommandDenied", command_denied, unused, Out::denied, 0},
    {"ResumeCommandDenied", resume | command_denied, unused, Out::denied, 0},
    {"CommandUnknown", command_unknown, unused, Out::unavailable, 0},
    {"ReadDenied", read_denied, unused, Out::denied, 0},
    {"ReadUnknown", read_unknown, unused, Out::unavailable, 0},
    {"ResumeReadUnknown", resume | read_unknown, unused, Out::unavailable, 0},
    {"UnknownBeforeDenial", command_denied | read_unknown, unused, Out::unavailable, 0},
    {"MalformedChoice", malformed, unused, Out::invalid_input, 0},
    {"MalformedUnknownCommand", malformed | command_unknown, unused, Out::unavailable, 0},
    {"MalformedDeniedRead", malformed | read_denied, unused, Out::denied, 0},
    {"EmptyEcho", empty_echo, unused, Out::invalid_input, 0},
    {"ResumeEmptyEcho", resume | empty_echo, unused, Out::invalid_input, 0},
    {"ResumeEmptyHold", resume | empty_hold, unused, Out::invalid_input, 0},
    {"JournalUnreadable", as_is, JournalUnreadable{}, Out::unavailable, 1},
    {"JournalReadThrows", as_is, std::nullopt, Out::unavailable, 1, UnitOutcome::known_rollback},
    {"UsedBoundsUnproved", as_is, used(JournalMatch::bounds_unproved), Out::unavailable, 1},
    {"UsedChanged", continue_queue, used(JournalMatch::changed), Out::conflict, 1},
    {"UsedExactUnproved", as_is, used(JournalMatch::exact_unproved), Out::unavailable, 1},
    {"UsedExact", as_is, used(JournalMatch::exact), Out::replay, 1, ack, "fixture result O1"},
    {"UndisclosedBoundsUnproved", hidden, used(JournalMatch::bounds_unproved), Out::denied, 1},
    {"UndisclosedChanged", hidden, used(JournalMatch::changed), Out::denied, 1},
    {"UndisclosedExactUnproved", hidden, used(JournalMatch::exact_unproved), Out::denied, 1},
    {"UndisclosedExact", hidden, used(JournalMatch::exact), Out::denied, 1},
    {"FormerOwner", former, unused, Out::stale, 1},
    {"ResumeFormerOwner", resume | former, unused, Out::stale, 1},
    {"ChangedHead", other_head, unused, Out::stale, 1},
    {"ChangedHeadWithoutFacts", other_head | no_facts, unused, Out::stale, 1},
    {"ResumeChangedNextHead", resume | other_next, unused, Out::stale, 1},
    {"ResumeChangedHold", resume | other_hold, unused, Out::stale, 1},
    {"MissingStartFact", no_facts, unused, Out::unavailable, 1},
    {"HeadEligible", eligible, unused, Out::stale, 1},
    {"AdmissionRejected", as_is, unused, Out::unavailable, 0, ack, {}, WorkAdmission::rejected},
    {"StaleCommittedWithError", other_head, unused, Out::unavailable, 1,
     UnitOutcome::committed_with_error},
    {"StaleKnownRollback", other_head, unused, Out::unavailable, 1, UnitOutcome::known_rollback},
    {"StaleOutcomeUnknown", other_head, unused, Out::unavailable, 1, UnitOutcome::outcome_unknown},
    {"ReplayCommittedWithError", as_is, used(JournalMatch::exact), Out::unavailable, 1,
     UnitOutcome::committed_with_error},
    {"ReplayKnownRollback", as_is, used(JournalMatch::exact), Out::unavailable, 1,
     UnitOutcome::known_rollback},
};

class RefusalSweep : public ServiceTest, public testing::WithParamInterface<SweepRow> {};

TEST_P(RefusalSweep, SingleCallRepliesItsOutcomeAndLeavesTheQueue) {
    const auto &row = GetParam();
    recover({kept(H1)}, K1);
    capture(k.facts);
    const auto before = state();
    EXPECT_EQ(before, "held fixture hold K1 next H1 stuck");
    apply(row.input, k);
    store.units.push_back({row.lookup, "fixture result O1", row.end, row.admission});
    if (k.resume) {
        svc.resume("O1", k.echo, {k.hold, k.next}, turn(), reply());
    } else {
        svc.cancel("O1", k.echo, {k.head, k.choice}, turn(), reply());
    }
    store.drain();
    expect_reply(row.expected, row.payload);
    EXPECT_EQ(store.submitted, 1);
    EXPECT_EQ(turns, row.admission == WorkAdmission::admitted ? 1 : 0);
    ASSERT_EQ(store.lookups.size(), row.lookups);
    if (row.lookups == 1) {
        EXPECT_EQ(store.lookups[0].first, "O1");
    }
    if (row.lookup && std::holds_alternative<JournalUsed>(*row.lookup)) {
        EXPECT_EQ(asked, std::vector<std::string>{"fixture retained decision"});
    }
    EXPECT_TRUE(store.staged.empty());
    EXPECT_EQ(state(), before);
}
INSTANTIATE_TEST_SUITE_P(Rows, RefusalSweep, testing::ValuesIn(sweep_rows),
                         [](const auto &row) { return std::string{row.param.name}; });

// ---- C1x rows.
TEST_F(ServiceTest, E03_FreshCancelStagesOneUnitAndPublishesThePreviewHold) {
    recover({kept(H1)});
    cancel("O2", {.stage = "fixture result O2"});
    expect_reply(Out::applied, "fixture result O2");
    EXPECT_EQ(turns, 1);
    EXPECT_EQ(store.submitted, 1);
    ASSERT_EQ(store.lookups.size(), 1u);
    EXPECT_EQ(store.lookups[0].first, "O2");
    EXPECT_EQ(describe(store.lookups[0].second), "fixture owner observation cancel H1 hold");
    ASSERT_EQ(store.staged.size(), 1u);
    expect_staged(0, "O2", "fixture owner observation cancel H1 hold", HoldResult::issued);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture(k.facts);
    EXPECT_EQ(seen(), held(*store.staged[0].hold_after));
}

TEST_F(ServiceTest, E05_KnownRollbackKeepsTheProjectionAndTheIdUnused) {
    recover({kept(H1)});
    capture(k.facts);
    const auto before = seen();
    EXPECT_EQ(before, std::string{owner_ref} + ": stuck H1");
    cancel("O2", {.stage = "fixture result O2", .end = UnitOutcome::known_rollback});
    expect_reply(Out::unavailable);
    EXPECT_EQ(seen(), before);
    cancel("O2", {.stage = "fixture result O2"});
    expect_reply(Out::applied, "fixture result O2");
    EXPECT_EQ(store.lookups.size(), 2u);
    EXPECT_EQ(store.staged.size(), 2u);
}

TEST_F(ServiceTest, E05b_CommittedWithErrorAppliesWithoutPayloadAndRetryReplays) {
    recover({kept(H1)});
    cancel("O2", {.stage = "fixture result O2", .end = UnitOutcome::committed_with_error});
    expect_reply(Out::unavailable);
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    const auto applied = held(*store.staged[0].hold_after);
    capture(k.facts);
    EXPECT_EQ(seen(), applied);
    cancel("O2", {.lookup = JournalUsed{"fixture retained decision", JournalMatch::exact,
                                        "fixture result O2"}});
    expect_reply(Out::replay, "fixture result O2");
    EXPECT_EQ(store.staged.size(), 1u);
    capture(k.facts);
    EXPECT_EQ(seen(), applied);
}

TEST_F(ServiceTest, E06_UnknownOutcomeFencesQueuedUnitsLaterCommandsReadsAndProgression) {
    recover({kept(H1)});
    capture(k.facts);
    EXPECT_EQ(seen(), std::string{owner_ref} + ": stuck H1");
    const auto untouched = state();
    cancel("O2", {.stage = "fixture result O2", .end = UnitOutcome::outcome_unknown}, {H1}, false);
    resume("O3", {.end = UnitOutcome::known_rollback, .body = false}, {K1, std::nullopt}, false);
    EXPECT_EQ(store.submitted, 2);
    store.drain();
    ASSERT_EQ(replies.size(), 2u);
    for (const auto &result : replies) {
        EXPECT_EQ(result.outcome, Out::unavailable);
        EXPECT_FALSE(result.retained_result);
    }
    replies.clear();
    EXPECT_EQ(state(), untouched);
    EXPECT_EQ(store.staged.size(), 1u);
    cancel("O2", {.admission = WorkAdmission::rejected});
    expect_reply(Out::unavailable);
    EXPECT_EQ(store.lookups.size(), 1u);
    EXPECT_EQ(turns, 1);
    expect_fenced();
    svc.resolve(H1, RecoveryDisposition::shown);
    EXPECT_EQ(state(), untouched);
}

TEST_F(ServiceTest, E07_RecoveredStateAdoptedAndExactRetryReplays) {
    recover({kept(H1), kept(H2)}, K1, {0});
    k.facts = {{H2, ActionAuthority::grant_withdrawn}};
    capture(k.facts);
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    cancel("O2", {.lookup = JournalUsed{"fixture retained decision", JournalMatch::exact,
                                        "fixture result O2"}});
    expect_reply(Out::replay, "fixture result O2");
    EXPECT_TRUE(store.staged.empty());
}

TEST_F(ServiceTest, E08_ExactResumeOfEmptyHoldClearsItAndStartsNothing) {
    recover({}, K1);
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, std::nullopt});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    expect_staged(0, "O1", "fixture owner observation resume fixture hold K1 empty",
                  HoldResult::cleared);
    EXPECT_EQ(store.staged[0].hold_after, std::nullopt);
    capture({});
    EXPECT_EQ(seen(), std::string{owner_ref} + ": no stuck");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, E09_StagingFailureWithKnownRollbackKeepsTheIdUnused) {
    recover({kept(H1)});
    capture(k.facts);
    const auto before = seen();
    EXPECT_EQ(before, std::string{owner_ref} + ": stuck H1");
    cancel("O2", {.end = UnitOutcome::known_rollback});
    expect_reply(Out::unavailable);
    EXPECT_EQ(store.staged.size(), 1u);
    EXPECT_EQ(seen(), before);
    cancel("O2", {.stage = "fixture result O2"});
    expect_reply(Out::applied, "fixture result O2");
}

TEST_F(ServiceTest, E09_StagingFailureWithUnknownOutcomeTakesTheFence) {
    recover({kept(H1)});
    capture(k.facts);
    EXPECT_EQ(seen(), std::string{owner_ref} + ": stuck H1");
    const auto untouched = state();
    cancel("O2", {.end = UnitOutcome::outcome_unknown});
    expect_reply(Out::unavailable);
    EXPECT_EQ(state(), untouched);
    EXPECT_EQ(store.staged.size(), 1u);
    cancel("O3", {.admission = WorkAdmission::rejected});
    expect_reply(Out::unavailable);
    EXPECT_EQ(store.lookups.size(), 1u);
    expect_fenced();
}

enum class RecoveryFailure { no_arrivals, unauthenticated, rejected };
class RecoveryFailureTest : public ServiceTest,
                            public testing::WithParamInterface<RecoveryFailure> {};

TEST_P(RecoveryFailureTest,
       E12_UnrecoveredServiceRefusesAfterAuthorityAndShapeAndBlocksProgression) {
    const auto failure = GetParam();
    if (failure == RecoveryFailure::no_arrivals) {
        store.recoveries.emplace_back(WorkAdmission::admitted, RecoveredState{});
    } else {
        arrivals.value = std::vector{kept(H1), kept(H2)};
        store.recoveries.emplace_back(failure == RecoveryFailure::rejected
                                          ? WorkAdmission::rejected
                                          : WorkAdmission::admitted,
                                      RecoveryUnauthenticated{});
    }
    svc.recover(life);
    store.drain();
    if (failure != RecoveryFailure::no_arrivals) {
        EXPECT_EQ(store.recovery_reads, (Reads{{H1, H2}}));
    }
    management.advance_and_capture({{first_life, std::nullopt}, {}});
    ASSERT_EQ(describe(management.read(Grant::current).view), "no stuck");
    EXPECT_EQ(seen(Grant::withdrawn), ": undisclosed");
    EXPECT_EQ(seen(Grant::unavailable), ": undisclosed");
    EXPECT_EQ(seen(), ": unavailable");
    cancel("O1", {});
    expect_reply(Out::unavailable);
    resume("O2", {}, {K1, std::nullopt});
    expect_reply(Out::unavailable);
    k.command = Grant::withdrawn;
    cancel("O1", {});
    expect_reply(Out::denied);
    k.command = Grant::current;
    cancel("O1", {}, {H1, bad_choice});
    expect_reply(Out::invalid_input);
    EXPECT_EQ(turns, 4);
    EXPECT_TRUE(store.lookups.empty());
    admit(H2);
    EXPECT_EQ(state(), "no stuck");
    svc.restart("fixture lifetime two", std::vector{kept(H2, RecoveryDisposition::uncertain)});
    EXPECT_EQ(state(), "no stuck");
    const auto one = arrival(H1);
    producer.admit(std::span{&one, 1});
    svc.resolve(H1, RecoveryDisposition::shown);
    EXPECT_EQ(state(), "stuck H1");
    for (const char *each : {first_life, next_life}) {
        life = each;
        capture({{H1, ActionAuthority::current}}, 10ms);
        EXPECT_EQ(playing(10ms), "none");
    }
}
INSTANTIATE_TEST_SUITE_P(Failures, RecoveryFailureTest,
                         testing::Values(RecoveryFailure::no_arrivals,
                                         RecoveryFailure::unauthenticated,
                                         RecoveryFailure::rejected));

TEST_F(ServiceTest, E13_ProvedFreshStartHasNoHoldAndAnEmptyQueue) {
    recover({});
    EXPECT_EQ(store.recovery_reads, (Reads{std::vector<EventAnnouncementAction>{}}));
    capture({});
    EXPECT_EQ(seen(), std::string{owner_ref} + ": no stuck");
}

TEST_F(ServiceTest, E13b_RecoveryAdoptsTheStoredHoldAndDropsRemovedArrivals) {
    recover({kept(H1), kept(H2)}, K1, {0});
    EXPECT_EQ(store.recovery_reads, (Reads{{H1, H2}}));
    capture({{H2, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
}

TEST_F(ServiceTest, E13c_RecoveryWithoutStoredHoldKeepsTheStuckHead) {
    recover({kept(H2, RecoveryDisposition::uncertain)});
    capture({{H2, ActionAuthority::current}});
    EXPECT_EQ(seen(), std::string{owner_ref} + ": stuck H2");
}

TEST_F(ServiceTest, E14_ComponentAppliedGivesNoDurableCredit) {
    recover({kept(H1)});
    const CheckedManagementTurn checked{
        true, Grant::current, Grant::current, {{life, std::nullopt}, k.facts}};
    EXPECT_EQ(management.cancel(owner_ref, {H1}, checked), CheckedManagementOutcome::applied);
    cancel("O4", {.stage = "fixture result O4"});
    expect_reply(Out::stale);
    EXPECT_EQ(store.lookups.size(), 1u);
    EXPECT_TRUE(store.staged.empty());
}

TEST_F(ServiceTest, E18_CompletionMismatchEntersTheUnrecoveredState) {
    recover({kept(H1), kept(H2)});
    const std::array facts{StartFact{H1, ActionAuthority::grant_withdrawn}};
    Unit unit{.stage = "fixture result O2"};
    unit.before_completion = [&] {
        producer.cancel({H1, Choice::continue_queue},
                        {Grant::current, ApplicationCompletion::committed, {{life, {}}, facts}});
    };
    cancel("O2", unit);
    expect_reply(Out::unavailable);
    management.advance_and_capture({{life, std::nullopt}, {}});
    ASSERT_NE(describe(management.read(Grant::current).view), "unavailable");
    EXPECT_EQ(seen(Grant::withdrawn), ": undisclosed");
    EXPECT_EQ(seen(Grant::unavailable), ": undisclosed");
    EXPECT_EQ(seen(), ": unavailable");
    k.facts = {{H2, ActionAuthority::current}};
    capture(k.facts, 10ms);
    EXPECT_EQ(playing(10ms), "none");
    cancel("O2", {});
    expect_reply(Out::unavailable);
    EXPECT_EQ(turns, 2);
    EXPECT_EQ(store.lookups.size(), 1u);
    svc.resolve(H2, RecoveryDisposition::shown);
    EXPECT_EQ(state(), "stuck H2");
}

TEST_F(ServiceTest, E18_CompletionHoldMismatchEntersTheUnrecoveredState) {
    recover({kept(H1)}, K1);
    cancel("O2", {.stage = "fixture result O2", .before_completion = [&] {
                      producer.resume({K1, H1}, {Grant::current,
                                                 ApplicationCompletion::committed,
                                                 {{life, {}}, k.facts}});
                  }});
    ASSERT_EQ(store.staged.size(), 1u);
    EXPECT_EQ(store.staged[0].hold_after, std::optional<std::string>{K1});
    expect_reply(Out::unavailable);
    management.advance_and_capture({{life, std::nullopt}, {}});
    ASSERT_NE(describe(management.read(Grant::current).view), "unavailable");
    EXPECT_EQ(seen(Grant::withdrawn), ": undisclosed");
    EXPECT_EQ(seen(Grant::unavailable), ": undisclosed");
    EXPECT_EQ(seen(), ": unavailable");
    capture({{H1, ActionAuthority::current}}, 10ms);
    EXPECT_EQ(playing(10ms), "none");
    cancel("O2", {});
    expect_reply(Out::unavailable);
    EXPECT_EQ(turns, 2);
    EXPECT_EQ(store.lookups.size(), 1u);
}

TEST_F(ServiceTest, E20d_PartialUnitIsUnavailableForItsIdOnly) {
    recover({kept(H1), kept(H2)});
    capture(k.facts);
    const auto before = seen();
    EXPECT_EQ(before, std::string{owner_ref} + ": stuck H1");
    cancel("O3", {.lookup = JournalUnreadable{}});
    expect_reply(Out::unavailable);
    EXPECT_EQ(seen(), before);
    cancel("O4", {.stage = "fixture result O4"}, {H1, Choice::continue_queue});
    expect_reply(Out::applied, "fixture result O4");
    capture({{H2, ActionAuthority::current}}, 10ms);
    EXPECT_EQ(playing(10ms), "H2");
}

TEST_F(ServiceTest, E20g_UnauthenticatedRecoveryRestoresNoHead) {
    arrivals.value = std::vector{kept(H1, RecoveryDisposition::uncertain),
                                 kept(H2, RecoveryDisposition::uncertain)};
    store.recoveries.emplace_back(WorkAdmission::admitted, RecoveryUnauthenticated{});
    svc.recover(life);
    store.drain();
    EXPECT_EQ(store.recovery_reads, (Reads{{H1, H2}}));
    management.advance_and_capture({{first_life, std::nullopt}, {}});
    ASSERT_EQ(describe(management.read(Grant::current).view), "no stuck");
    EXPECT_EQ(seen(Grant::withdrawn), ": undisclosed");
    EXPECT_EQ(seen(Grant::unavailable), ": undisclosed");
    EXPECT_EQ(seen(), ": unavailable");
    EXPECT_EQ(state(), "no stuck");
}

} // namespace
