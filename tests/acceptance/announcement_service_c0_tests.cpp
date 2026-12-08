// SPDX-License-Identifier: GPL-3.0-or-later
// #832 T1b (advisor 832.53, 832.61, 832.65): the C0 command, ownership and publication rows. Test
// names carry their case-table row; the table is build/evidence/832/t1b-tests/README.md.
#include "announcement_service_fixture.hpp"

namespace {
using namespace announcement_service_t1;
// ---- C0 rows.
TEST_F(ServiceTest, C0_115_118_DeniedOrUnknownDisclosureConcealsEveryState) {
    const auto concealed = [this] {
        EXPECT_EQ(seen(Grant::withdrawn), ": undisclosed");
        EXPECT_EQ(seen(Grant::unavailable), ": undisclosed");
    };
    recover({});
    capture({});
    EXPECT_EQ(seen(), std::string{owner_ref} + ": no stuck");
    concealed();
    admit(H1);
    capture(k.facts);
    EXPECT_EQ(seen(), std::string{owner_ref} + ": stuck H1");
    concealed();
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture({});
    EXPECT_EQ(seen(), held(*store.staged[0].hold_after));
    concealed();
}

TEST_F(ServiceTest, C0_116_ManagementViewNeedsNoPublicPresentation) {
    recover({kept(H1)});
    capture(k.facts, 10ms);
    EXPECT_EQ(playing(10ms), "none");
    EXPECT_EQ(seen(), std::string{owner_ref} + ": stuck H1");
}

TEST_F(ServiceTest, C0_117_GrantWithdrawnWhileQueuedIsDeniedInTheBody) {
    recover({kept(H1)}, K1);
    capture(k.facts);
    const auto before = state();
    EXPECT_EQ(before, "held fixture hold K1 next H1 stuck");
    cancel("O1", {.before_completion = [this] { EXPECT_TRUE(replies.empty()); }}, {H1}, false);
    resume("O2", {}, {K1, H1}, false);
    EXPECT_EQ(turns, 0);
    k.command = Grant::withdrawn;
    store.drain();
    ASSERT_EQ(replies.size(), 2u);
    EXPECT_EQ(replies[0].outcome, Out::denied);
    EXPECT_EQ(replies[1].outcome, Out::denied);
    EXPECT_FALSE(replies[0].retained_result || replies[1].retained_result);
    EXPECT_TRUE(store.lookups.empty());
    EXPECT_TRUE(store.staged.empty());
    EXPECT_EQ(state(), before);
}

TEST_F(ServiceTest, C0_119_ReadIsUnavailableUntilACoherentCapture) {
    recover({kept(H1)});
    const auto coherent = std::string{owner_ref} + ": stuck H1";
    EXPECT_EQ(seen(), ": unavailable");
    capture(k.facts);
    EXPECT_EQ(seen(), coherent);
    admit(H2);
    EXPECT_EQ(seen(), ": unavailable");
    capture(k.facts);
    EXPECT_EQ(seen(), coherent);
    management.invalidate_capture();
    EXPECT_EQ(seen(), ": unavailable");
    capture(k.facts);
    EXPECT_EQ(seen(), coherent);
}

TEST_F(ServiceTest, C0_120_NewlyAdmittedEligibleHeadIsNotStuck) {
    recover({kept(H1)});
    capture({{H1, ActionAuthority::current}}, 10ms);
    EXPECT_EQ(playing(10ms), "H1");
    admit(H2);
    capture({{H2, ActionAuthority::current}}, 20ms);
    EXPECT_EQ(seen(), std::string{owner_ref} + ": no stuck");
}

TEST_F(ServiceTest, C0_122_CancelWhileHeldKeepsTheHoldAndContinueClearsIt) {
    recover({kept(H1), kept(H2)}, K1);
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::grant_withdrawn}};
    capture(k.facts);
    EXPECT_EQ(seen(), held(K1, "next H1 stuck"));
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    expect_staged(0, "O1", "fixture owner observation cancel H1 hold", HoldResult::kept);
    EXPECT_EQ(store.staged[0].hold_after, K1);
    capture(k.facts);
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
    cancel("O2", {.stage = "fixture result O2"}, {H2, Choice::continue_queue});
    expect_reply(Out::applied, "fixture result O2");
    ASSERT_EQ(store.staged.size(), 2u);
    expect_staged(1, "O2", "fixture owner observation cancel H2 continue", HoldResult::cleared);
    EXPECT_EQ(store.staged[1].hold_after, std::nullopt);
    capture(k.facts);
    EXPECT_EQ(seen(), std::string{owner_ref} + ": no stuck");
}

TEST_F(ServiceTest, C0_123_StaleResumeAfterAnArrivalKeepsTheHold) {
    recover({}, K1);
    capture({});
    EXPECT_EQ(seen(), held(K1));
    admit(H2);
    resume("O1", {}, {K1, std::nullopt});
    expect_reply(Out::stale);
    EXPECT_TRUE(store.staged.empty());
    capture({{H2, ActionAuthority::grant_withdrawn}});
    EXPECT_EQ(seen(), held(K1, "next H2 stuck"));
}

TEST_F(ServiceTest, C0_124_ResumeWithArrivalsBehindProgressesOnCurrentFacts) {
    recover({kept(H1)}, K1);
    capture(k.facts, 5ms);
    EXPECT_EQ(seen(), held(K1, "next H1 stuck"));
    admit(H2);
    k.facts = {{H1, ActionAuthority::current}};
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    expect_staged(0, "O1", "fixture owner observation resume fixture hold K1 next H1",
                  HoldResult::cleared);
    capture({{H1, ActionAuthority::grant_withdrawn}}, 10ms);
    EXPECT_EQ(playing(10ms), "none");
    EXPECT_EQ(seen(), std::string{owner_ref} + ": stuck H1");
    capture({{H1, ActionAuthority::current}, {H2, ActionAuthority::current}}, 20ms);
    EXPECT_EQ(playing(20ms), "H1");
}

TEST_F(ServiceTest, C0_124_ResumeTurnWithoutElapsedStartsNothingAfterAZeroSample) {
    recover({kept(H1)}, K1);
    capture(k.facts, 0ms);
    admit(H2);
    k.facts = {{H1, ActionAuthority::current}};
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_ResumeTurnWithUnchangedFactsReusesNoStoredSample) {
    recover({kept(H1)}, K1);
    k.facts = {{H1, ActionAuthority::current}};
    capture(k.facts, 5ms);
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_ResumeTurnWithUnchangedFactsReusesNoStoredZeroSample) {
    recover({kept(H1)}, K1);
    k.facts = {{H1, ActionAuthority::current}};
    capture(k.facts, 0ms);
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_ResumeTurnAfterAnInPlaceRestartReusesNoFormerSample) {
    recover({kept(H1)}, K1);
    k.facts = {{H1, ActionAuthority::current}};
    capture(k.facts, 5ms);
    svc.restart("fixture lifetime two", std::vector{kept(H1)});
    life = "fixture lifetime two";
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_ResumeTurnAfterALiveHoldOverALiveHeadReusesNoStoredSample) {
    recover({kept(H1)});
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::current}};
    capture(k.facts, 5ms);
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture(k.facts, 5ms);
    resume("O2", {.stage = "fixture result O2"}, {*store.staged[0].hold_after, H2});
    expect_reply(Out::applied, "fixture result O2");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_213_InPlaceRestartKeepsTheHoldAndHeadForCommands) {
    recover({kept(H1)}, K1);
    svc.restart("fixture lifetime two", std::vector{kept(H1)});
    life = "fixture lifetime two";
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    resume("O2", {.stage = "fixture result O2"}, {K1, std::nullopt});
    expect_reply(Out::applied, "fixture result O2");
    ASSERT_EQ(store.staged.size(), 2u);
    expect_staged(0, "O1", "fixture owner observation cancel H1 hold", HoldResult::kept);
    EXPECT_EQ(store.staged[0].hold_after, K1);
    expect_staged(1, "O2", "fixture owner observation resume fixture hold K1 empty",
                  HoldResult::cleared);
}

TEST_F(ServiceTest, C0_214_InPlaceRestartRefusesWithdrawalAndChangedBasis) {
    recover({kept(H1)}, K1);
    svc.restart("fixture lifetime two", std::vector{kept(H1)});
    life = "fixture lifetime two";
    capture(k.facts);
    const auto before = seen();
    EXPECT_EQ(before, held(K1, "next H1 stuck"));
    k.command = Grant::withdrawn;
    cancel("O1", {});
    expect_reply(Out::denied);
    EXPECT_TRUE(store.lookups.empty());
    k.command = Grant::current;
    resume("O2", {}, {K1, H2});
    expect_reply(Out::stale);
    EXPECT_EQ(store.lookups.size(), 1u);
    EXPECT_EQ(store.lookups.empty() ? "" : store.lookups[0].first, "O2");
    capture(k.facts);
    EXPECT_EQ(seen(), before);
}

TEST_F(ServiceTest, C0_244_WithdrawnGrantOrUnresolvedDispositionAppliesDefaultHold) {
    recover({kept(H1), kept(H2, RecoveryDisposition::uncertain)});
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    k.facts = {{H2, ActionAuthority::current}};
    cancel("O2", {.stage = "fixture result O2"}, {H2});
    expect_reply(Out::applied, "fixture result O2");
    ASSERT_EQ(store.staged.size(), 2u);
    expect_staged(0, "O1", "fixture owner observation cancel H1 hold", HoldResult::issued);
    expect_staged(1, "O2", "fixture owner observation cancel H2 hold", HoldResult::kept);
    ASSERT_TRUE(store.staged[0].hold_after);
    EXPECT_EQ(store.staged[1].hold_after, store.staged[0].hold_after);
}

TEST_F(ServiceTest, C0_246_ResumeNonemptyHoldWithoutFactsStartsOnlyOnALaterQualifiedTurn) {
    recover({kept(H1)}, K1);
    capture({{H1, ActionAuthority::current}}, 0ms);
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
    capture({{H1, ActionAuthority::current}}, 10ms);
    EXPECT_EQ(playing(10ms), "H1");
}

TEST_F(ServiceTest, C0_246_ResumeWithoutFactsReusesNoStoredNonzeroSample) {
    recover({kept(H1)}, K1);
    capture({{H1, ActionAuthority::current}}, 5ms);
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, ProbeP1_SamplelessCaptureAfterRestartThenResumeWithFacts) {
    recover({kept(H1)}, K1);
    k.facts = {{H1, ActionAuthority::current}};
    capture(k.facts, 5ms);
    svc.restart("fixture lifetime two", std::vector{kept(H1)});
    life = "fixture lifetime two";
    capture(k.facts);
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, ProbeP2_FormerSampleDoesNotBlockALowerNewLifetimeSample) {
    recover({kept(H1)}, K1);
    capture({}, 5ms);
    svc.restart("fixture lifetime two", std::vector{kept(H1)});
    life = "fixture lifetime two";
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    capture({{H1, ActionAuthority::current}}, 3ms);
    EXPECT_EQ(playing(3ms), "H1");
}

TEST_F(ServiceTest, ProbeP3_AsP2WithASamplelessCaptureAfterRestart) {
    recover({kept(H1)}, K1);
    capture({}, 5ms);
    svc.restart("fixture lifetime two", std::vector{kept(H1)});
    life = "fixture lifetime two";
    capture({});
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    capture({{H1, ActionAuthority::current}}, 3ms);
    EXPECT_EQ(playing(3ms), "H1");
}

TEST_F(ServiceTest, C0_127_FirstCommandResumeOverALiveHeadReusesNoStoredSample) {
    recover({}, K1);
    admit(H2);
    k.facts = {{H2, ActionAuthority::current}};
    capture(k.facts, 0ms);
    resume("O1", {.stage = "fixture result O1"}, {K1, H2});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_246_FirstCommandResumeOverALiveHeadWithoutFactsStartsNothing) {
    recover({}, K1);
    admit(H2);
    k.facts = {{H2, ActionAuthority::current}};
    capture(k.facts, 0ms);
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, H2});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_ZeroSampleThenSamplelessCaptureReusesNoStoredSample) {
    recover({kept(H1)}, K1);
    k.facts = {{H1, ActionAuthority::current}};
    capture(k.facts, 0ms);
    capture(k.facts);
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_246_SamplelessCaptureFactsAreNotReusedWithAStoredZeroSample) {
    recover({kept(H1)}, K1);
    capture({}, 0ms);
    capture({{H1, ActionAuthority::current}});
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_LiveHoldZeroSampleResumeReusesNoStoredSample) {
    recover({kept(H1)});
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::current}};
    capture(k.facts, 0ms);
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture(k.facts, 0ms);
    resume("O2", {.stage = "fixture result O2"}, {*store.staged[0].hold_after, H2});
    expect_reply(Out::applied, "fixture result O2");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_LiveHoldSamplelessCaptureInOneLifetimeReusesNoStoredSample) {
    recover({kept(H1)});
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::current}};
    capture(k.facts, 5ms);
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture(k.facts);
    resume("O2", {.stage = "fixture result O2"}, {*store.staged[0].hold_after, H2});
    expect_reply(Out::applied, "fixture result O2");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_246_LiveHoldZeroSampleThenSamplelessCaptureStartsNothing) {
    recover({kept(H1)});
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::current}};
    capture(k.facts, 0ms);
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture(k.facts, 0ms);
    capture(k.facts);
    k.facts.clear();
    resume("O2", {.stage = "fixture result O2"}, {*store.staged[0].hold_after, H2});
    expect_reply(Out::applied, "fixture result O2");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_LiveHoldAfterAContinuedRecoveredHoldReusesNoStoredSample) {
    const auto H3 = action("h3");
    recover({kept(H1), kept(H2)}, K1);
    admit(H3);
    k.facts = {{H1, ActionAuthority::grant_withdrawn},
               {H2, ActionAuthority::grant_withdrawn},
               {H3, ActionAuthority::current}};
    capture(k.facts, 5ms);
    cancel("O1", {.stage = "fixture result O1"}, {H1, Choice::continue_queue});
    expect_reply(Out::applied, "fixture result O1");
    capture(k.facts, 5ms);
    cancel("O2", {.stage = "fixture result O2"}, {H2});
    expect_reply(Out::applied, "fixture result O2");
    ASSERT_EQ(store.staged.size(), 2u);
    ASSERT_TRUE(store.staged[1].hold_after);
    capture(k.facts, 5ms);
    resume("O3", {.stage = "fixture result O3"}, {*store.staged[1].hold_after, H3});
    expect_reply(Out::applied, "fixture result O3");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_LiveHoldAfterAContinuedRecoveredHoldAcrossARestartReusesNoSample) {
    const auto H3 = action("h3");
    recover({kept(H1), kept(H3)}, K1);
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn},
               {H3, ActionAuthority::grant_withdrawn},
               {H2, ActionAuthority::current}};
    capture(k.facts, 0ms);
    cancel("O1", {.stage = "fixture result O1"}, {H1, Choice::continue_queue});
    expect_reply(Out::applied, "fixture result O1");
    capture(k.facts, 0ms);
    cancel("O2", {.stage = "fixture result O2"}, {H3});
    expect_reply(Out::applied, "fixture result O2");
    ASSERT_EQ(store.staged.size(), 2u);
    ASSERT_TRUE(store.staged[1].hold_after);
    capture(k.facts, 0ms);
    svc.restart("fixture lifetime two", std::vector{kept(H2)});
    life = "fixture lifetime two";
    capture(k.facts);
    resume("O3", {.stage = "fixture result O3"}, {*store.staged[1].hold_after, H2});
    expect_reply(Out::applied, "fixture result O3");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_AsTheLastRowWithoutACaptureAfterTheRestart) {
    const auto H3 = action("h3");
    recover({kept(H1), kept(H3)}, K1);
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn},
               {H3, ActionAuthority::grant_withdrawn},
               {H2, ActionAuthority::current}};
    capture(k.facts, 0ms);
    cancel("O1", {.stage = "fixture result O1"}, {H1, Choice::continue_queue});
    expect_reply(Out::applied, "fixture result O1");
    capture(k.facts, 0ms);
    cancel("O2", {.stage = "fixture result O2"}, {H3});
    expect_reply(Out::applied, "fixture result O2");
    ASSERT_EQ(store.staged.size(), 2u);
    ASSERT_TRUE(store.staged[1].hold_after);
    capture(k.facts, 0ms);
    svc.restart("fixture lifetime two", std::vector{kept(H2)});
    life = "fixture lifetime two";
    resume("O3", {.stage = "fixture result O3"}, {*store.staged[1].hold_after, H2});
    expect_reply(Out::applied, "fixture result O3");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_246_LiveHoldAfterAContinuedRecoveredHoldAcrossARestartStartsNothing) {
    const auto H3 = action("h3");
    recover({kept(H1), kept(H3)}, K1);
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn},
               {H3, ActionAuthority::grant_withdrawn},
               {H2, ActionAuthority::current}};
    capture(k.facts, 0ms);
    cancel("O1", {.stage = "fixture result O1"}, {H1, Choice::continue_queue});
    expect_reply(Out::applied, "fixture result O1");
    capture(k.facts, 0ms);
    cancel("O2", {.stage = "fixture result O2"}, {H3});
    expect_reply(Out::applied, "fixture result O2");
    ASSERT_EQ(store.staged.size(), 2u);
    ASSERT_TRUE(store.staged[1].hold_after);
    capture(k.facts, 0ms);
    svc.restart("fixture lifetime two", std::vector{kept(H2)});
    life = "fixture lifetime two";
    capture(k.facts);
    k.facts.clear();
    resume("O3", {.stage = "fixture result O3"}, {*store.staged[1].hold_after, H2});
    expect_reply(Out::applied, "fixture result O3");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_LiveHoldSamplelessCaptureAfterARestartReusesNoFormerSample) {
    recover({kept(H1)});
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::current}};
    capture(k.facts, 5ms);
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture(k.facts, 5ms);
    svc.restart("fixture lifetime two", std::vector{kept(H2)});
    life = "fixture lifetime two";
    capture(k.facts);
    resume("O2", {.stage = "fixture result O2"}, {*store.staged[0].hold_after, H2});
    expect_reply(Out::applied, "fixture result O2");
    EXPECT_EQ(playing(10ms), "none");
}

TEST_F(ServiceTest, C0_127_LiveHoldFormerSampleDoesNotBlockALowerNewLifetimeSample) {
    recover({kept(H1)});
    admit(H2);
    k.facts = {{H1, ActionAuthority::grant_withdrawn}, {H2, ActionAuthority::current}};
    cancel("O1", {.stage = "fixture result O1"});
    expect_reply(Out::applied, "fixture result O1");
    ASSERT_EQ(store.staged.size(), 1u);
    ASSERT_TRUE(store.staged[0].hold_after);
    capture({}, 5ms);
    svc.restart("fixture lifetime two", std::vector{kept(H2)});
    life = "fixture lifetime two";
    k.facts.clear();
    resume("O2", {.stage = "fixture result O2"}, {*store.staged[0].hold_after, H2});
    expect_reply(Out::applied, "fixture result O2");
    capture({{H2, ActionAuthority::current}}, 3ms);
    EXPECT_EQ(playing(3ms), "H2");
}

TEST_F(ServiceTest, C0_127_ReadyFormerSampleDoesNotBlockALowerNewLifetimeSample) {
    recover({kept(H1)}, K1);
    capture({{H1, ActionAuthority::current}}, 5ms);
    svc.restart("fixture lifetime two", std::vector{kept(H1)});
    life = "fixture lifetime two";
    capture({});
    k.facts.clear();
    resume("O1", {.stage = "fixture result O1"}, {K1, H1});
    expect_reply(Out::applied, "fixture result O1");
    capture({{H1, ActionAuthority::current}}, 3ms);
    EXPECT_EQ(playing(3ms), "H1");
}

} // namespace
