// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 examples C1-C43, C30b, C38b and A1 (776.33). Expected values come from
// docs/contracts/rule-chain-state-v1.md §7, r3 G1-G10 and specification v0.45.
// Part (c) target server_rules_007_milestones (776.86, RULES-009).
#include "chain_state_cases.hpp"

namespace {
class RulesChainState : public QObject {
    Q_OBJECT
  private slots:
    void c9DelayedReleaseRunsBeforePendingPasses() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        stage(s, "R", {"M1", "M2"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        CHAIN_OK(s.restart());
        const auto turns = s.run();
        QVERIFY(turns.size() >= 2 && turns.at(0).purpose == UnitPurpose::released_occurrences);
        const auto r = s.rows("R");
        const auto &x1 = r.events.at(2).event;
        QVERIFY((x1.depth == 1 && x1.ordinal == 2 &&
                 x1.binding.cause ==
                     chain::ChainCause{chain::MilestoneOccurrence{r.units.at(0).unit, "O1-R", 0}}));
        QVERIFY(turns.at(1).anchor == s.event("R", 1));
        QVERIFY(r.events.at(3).event.ordinal == 3 &&
                r.events.at(3).event.binding.parent == s.event("R", 1));
        QCOMPARE(r.events.size(), std::size_t{4});
        QVERIFY(!disposition(r, "O2-R"));
    }
    void c10ReleaseOfferedOnceOrHeld() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1", "M2"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        CHAIN_OK(s.restart());
        s.run();
        QCOMPARE(count(s.rows("R").occurrences,
                       [](auto &o) { return o.occurrence.occurrence == "O1-R"; }),
                 std::size_t{1});
        s.group("O2-R", GroupState::released);
        CHAIN_OK(s.crash_next_unit());
        QVERIFY(s.step().outcome == TurnOutcome::stopped);
        CHAIN_OK(s.restart());
        QVERIFY(s.run().empty());
        QVERIFY(!disposition(s.rows("R"), "O2-R"));
        const auto held = s.host->review();
        QVERIFY(!held.empty() && held.at(0).reason == HoldReason::open_attempt);
    }
    void c11GroupStatesMapOntoOccurrenceStates() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1", "M2", "M3", "M4"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        s.group("O2-R", GroupState::skip);
        s.group("O3-R", GroupState::review);
        s.group("O4-R", GroupState::released);
        s.group("O4-R", GroupState::stopped);
        s.run();
        QCOMPARE(s.credit(s.event("R", 1)), 1000);
        CHAIN_OK(s.reset({"M1"}, "r1"));
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        for (int pass = 0; pass < 2; ++pass) {
            s.run();
            const auto r = s.rows("R");
            QVERIFY(disposition(r, "O2-R") == OccurrenceDisposition::skipped &&
                    !disposition(r, "O3-R") &&
                    disposition(r, "O4-R") == OccurrenceDisposition::skipped);
            QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::skipped);
            QCOMPARE(r.events.size(), std::size_t{2});
            QCOMPARE(s.rows("R2").events.size(), std::size_t{1});
            CHAIN_OK(s.restart());
        }
    }
    void c22HeldChainsStayClosedAndCeilingsOnlyNotify() {
        auto one = ChainStoreLimits{};
        one.profile.active_roots = 1;
        one.held_bytes = 1;
        Scenario s(one);
        CHAIN_OK(s.vn());
        s.arrive("T", milestones());
        s.arrive("H", milestones());
        stage(s, "H", {"M1"});
        s.run();
        s.group("O1-H", GroupState::review);
        CHAIN_OK(s.restart());
        QVERIFY(s.host->open_chains().empty());
        QCOMPARE(count(s.host->notices(),
                       [](auto &n) { return n.kind == NoticeKind::held_work_ceiling; }),
                 std::size_t{1});
        s.arrive("N", milestones({add("n", 1), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QVERIFY(s.host->open_chains() == std::vector{s.key("N")});
        s.group("O1-H", GroupState::released);
        QVERIFY(s.host->load(s.key("H")) == ChainRefusal::capacity_hold);
        s.run();
        QVERIFY(s.rows("N").terminal);
        QVERIFY(disposition(s.rows("H"), "O1-H") == OccurrenceDisposition::admitted);
    }
    void c26CaptureLimitEndsGenerationOnly() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 1), spawn("to-a", "a"), spawn("to-a2", "a")}));
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = true;
        QVERIFY(s.step().outcome == TurnOutcome::committed); // A's emit of E1 is refused
        s.actions.oversized_context = false;
        const auto ended = s.rows("R"); // the end is pinned before O1 is released (V776T-10)
        QVERIFY(!ended.terminal && ended.ends.size() == 1 &&
                ended.ends.at(0).kind == EndKind::capture_limit); // terminal later [45]
        s.group("O1-R", GroupState::released); // eligible after the end: no release unit
        QCOMPARE(s.scalar("SELECT count(*) FROM rules007_groups WHERE occurrence=? AND state=?",
                          {QByteArray("O1-R"), int(GroupState::released)}),
                 1); // exactly one staged group is now released (V776T-14)
        s.run();
        const auto r = s.rows("R");
        QVERIFY(r.terminal && !disposition(r, "O1-R"));
        // Only the remaining event pass (E2) ran after the end: one attempt, one unit, no closure.
        QCOMPARE(r.attempts.size(), ended.attempts.size() + 1);
        QCOMPARE(r.closures.size(), ended.closures.size());
        QVERIFY(r.units.size() == ended.units.size() + 1 &&
                r.units.back().anchor == s.event("R", 2) &&
                r.units.back().purpose == UnitPurpose::event_pass);
        QCOMPARE(r.events.size(), std::size_t{3});
        QVERIFY(r.ends.size() == 1 && r.ends.at(0).kind == EndKind::capture_limit);
        QVERIFY(has(s.host->audits(), AuditKind::capture_limit));
        for (const std::size_t i :
             {1U, 2U}) { // C776-2: both admitted children credit and stop typed
            QCOMPARE(s.credit(s.event("R", i)), 7000);
            const auto unit =
                std::ranges::find_if(r.units, [&](auto &u) { return u.anchor == s.event("R", i); });
            QVERIFY(unit != r.units.end() && unit->pass && !unit->pass->rules.empty());
            const auto &stop = unit->pass->rules.at(0).stop;
            QVERIFY(stop && stop->detail &&
                    stop->detail->opaque_reason == "child_capture_resource_limit");
        }
        s.arrive("R2", milestones());
        s.run();
        QCOMPARE(s.credit("R2"), 5000);
    }
    void c29ResetCancelsAdmittedUnpassedOccurrence() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        QVERIFY(s.step().purpose == UnitPurpose::released_occurrences);
        const auto x1 = s.event("R", 1);
        CHAIN_OK(s.reset({"M1"}, "r1"));
        expect_cancellation_unit(s.rows("R"), x1, m1_rule);
        QVERIFY(has(s.host->audits(), AuditKind::reset_cancellation));
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        s.run();
        QCOMPARE(s.credit(x1), 0);
        QCOMPARE(s.credit(s.event("R2", 1)), 1000);
    }
    void c30AuthorizedReplayRunsOnce() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.actions.refuse_chat = true; // X1 accepts 1 of 2 actions
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        s.run();
        QVERIFY(x1_partly_performed(s.rows("R")));
        CHAIN_OK(s.reset({"M1"}, "r1", true));
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        s.run();
        QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::admitted);
        QCOMPARE(s.credit(s.event("R2", 1)), 1000);
    }
    void c30bLateReplayHasNoEffectAndIsAudited() {
        for (const bool after_skip : {false, true}) {
            Scenario s;
            CHAIN_OK(s.vn());
            s.actions.refuse_chat = true; // as C30: X1 accepts 1 of 2 actions (V776T-5)
            s.arrive("R", milestones());
            stage(s, "R", {"M1"});
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            s.group("O1-R", GroupState::released);
            s.run();
            QVERIFY(x1_partly_performed(s.rows("R")));
            CHAIN_OK(s.reset({"M1"}, "r1"));
            s.arrive("R2", milestones());
            stage(s, "R2", {"M1"});
            QVERIFY(s.step().outcome == TurnOutcome::committed); // pins authorized 0
            s.group("O1-R2", GroupState::released);
            if (after_skip) { // (b): the skip row is committed before the late replay
                s.run();
                QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::skipped);
            }
            CHAIN_OK(FakeResetOwner::authorize_replay(*s.host, "M1", "r1"));
            s.run();
            QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::skipped);
            QCOMPARE(s.rows("R2").events.size(), std::size_t{1});
            QVERIFY(has(s.host->audits(), AuditKind::late_replay));
        }
    }
    void c32FullyCancelledEarlierOccurrenceDoesNotBlock() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        CHAIN_OK(s.reset({"M1"}, "r1"));
        s.run();
        QVERIFY(disposition(s.rows("R"), "O1-R") == OccurrenceDisposition::skipped);
        QCOMPARE(s.rows("R").events.size(), std::size_t{1});
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        s.run();
        QCOMPARE(s.credit(s.event("R2", 1)), 1000);
    }
    // C26 is the run that continues; this is the run that restarts first. Both credit
    // E2 7000 ms (review T776-6).
    void c33CaptureLimitThenRestartCreditsTheSame() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 1), spawn("to-a", "a"), spawn("to-a2", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = true;
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = false;
        QVERIFY(!s.rows("R").terminal);
        CHAIN_OK(s.restart());
        s.run();
        const auto e2 = s.event("R", 2);
        QCOMPARE(s.credit(e2), 7000);
        const auto r = s.rows("R");
        QVERIFY(r.terminal);
        const auto unit = std::ranges::find_if(r.units, [&](auto &u) { return u.anchor == e2; });
        QVERIFY(unit != r.units.end() && unit->pass && !unit->pass->rules.empty());
        const auto &stop = unit->pass->rules.at(0).stop;
        QVERIFY(stop && stop->detail &&
                stop->detail->opaque_reason == "child_capture_resource_limit");
    }
    void c34OverLimitReleaseEndsBeforeUnit() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        s.actions.oversized_context = true;
        const auto before = s.rows("R");
        s.run();
        const auto r = s.rows("R");
        QVERIFY(r.units.size() == 1 && !disposition(r, "O1-R"));
        // No release attempt began: neither an attempt nor a closure row was added.
        QCOMPARE(r.attempts.size(), before.attempts.size());
        QCOMPARE(r.closures.size(), before.closures.size());
        QVERIFY(r.ends.size() == 1 && r.ends.at(0).kind == EndKind::capture_limit);
        QVERIFY(has(s.host->audits(), AuditKind::capture_limit));
    }
    void c35CaptureLimitThenOperatorEndKeepsBoth() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 1), spawn("to-a", "a"), spawn("to-a2", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = true;
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QVERIFY(!s.rows("R").terminal);
        const std::vector keys{s.key("R")};
        CHAIN_OK(s.host->end_chains(keys, operator_decision));
        const auto r = s.rows("R");
        QVERIFY(r.terminal && r.ends.size() == 2);
        QVERIFY(count(r.ends, [](auto &e) { return e.kind == EndKind::capture_limit; }) == 1 &&
                count(r.ends, [](auto &e) { return e.kind == EndKind::operator_end; }) == 1);
    }
    void c37SkipBeforeProjectionIsProjectedOnce() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::skip);
        CHAIN_OK(s.restart());
        s.run();
        const auto r = s.rows("R");
        QVERIFY(count(r.occurrences, [](auto &o) {
                    return o.disposition == OccurrenceDisposition::skipped;
                }) == 1);
        QVERIFY(r.events.size() == 1 && r.terminal);
    }
    // C38 (restart) and C38b (no restart) in one body (review T776-6).
    void c38CancelledSiblingFreesPendingWithAndWithoutRestart() {
        for (const bool restart : {true, false}) {
            auto two = ChainStoreLimits{};
            two.profile.pending_events = 2;
            Scenario s(two);
            CHAIN_OK(s.vn());
            s.arrive("R", milestones({add("r", 1), spawn("to-a", "a")}));
            stage(s, "R", {"M1"});
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            s.group("O1-R", GroupState::released);
            QVERIFY(s.step().purpose == UnitPurpose::released_occurrences);
            const auto x1 = s.event("R", 2);
            CHAIN_OK(s.reset({"M1"}, "r1"));
            if (restart)
                CHAIN_OK(s.restart());
            else // the open view is replaced before E1's turn [61]
                QVERIFY(s.host->begin_disposition(s.key("R"), x1) ==
                        chain::BeginDisposition::duplicate_event);
            const auto turns = s.run();
            QVERIFY(std::ranges::none_of(
                turns, [](auto &t) { return t.outcome == TurnOutcome::rolled_back; }));
            QCOMPARE(s.credit(s.event("R", 1)), 7000);
            QCOMPARE(s.rows("R").events.size(), std::size_t{4});
            expect_cancellation_unit(s.rows("R"), x1, m1_rule);
        }
    }
    // Variants: M expires before the release (with and without a restart), and a control
    // where M is still active at the release turn (V776T-7: not the parent's context).
    void c39ReleaseChildTakesReleaseTurnContext() {
        for (const auto [expire, restart] :
             {std::pair{true, false}, {true, true}, {false, false}}) {
            Scenario s;
            CHAIN_OK(s.vn());
            s.arrive("R",
                     configure({32, 256},
                               {rule("S", Kind::cheer, {}, {add("r", 1), activate("x2", "M")}),
                                rule("M2", Kind::milestone_completion, "M2", {add("m2", 60000)})}));
            stage(s, "R", {"M2"});
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            if (expire)
                s.expire("M");
            if (restart)
                CHAIN_OK(s.restart());
            s.group("O2-R", GroupState::released);
            s.run();
            QCOMPARE(s.credit(s.event("R", 1)), expire ? 60000 : 120000);
            QVERIFY(s.rows("R").events.at(1).context_modifiers ==
                    (expire ? std::vector<std::string>{} : std::vector<std::string>{"M"}));
        }
    }

  private:
    // C40 base: X1's attempt open after a crash, X2 admitted and not passed,
    // then a reset of M1 and M2. O3 is released afterwards in X1's chain.
    static void reset_over_open_attempt(Scenario &s, bool commit_x1) {
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1", "M2", "M3"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        for (const std::string occurrence : {"O1-R", "O2-R"}) {
            s.group(occurrence, GroupState::released);
            QVERIFY(s.step().purpose == UnitPurpose::released_occurrences);
        }
        if (commit_x1) {
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            CHAIN_OK(s.corrupt("R", s.event("R", 1), Corruption::hide_unit));
        } else {
            CHAIN_OK(s.crash_next_unit());
            QVERIFY(s.step().outcome == TurnOutcome::stopped);
        }
        CHAIN_OK(s.restart());
        CHAIN_OK(s.reset({"M1", "M2"}, "r1"));
        const auto r = s.rows("R");
        QVERIFY(last_cancellation(r, s.event("R", 1)) == CancellationKind::pending);
        QVERIFY(last_cancellation(r, s.event("R", 2)) == CancellationKind::applied);
    }
  private slots:
    void c40ResetOverOpenAttemptHoldsWholeChain() {
        auto one = ChainStoreLimits{};
        one.profile.active_roots = 1;
        one.held_pending_events = 0; // §4: the held chain's pending work crosses the ceiling
        Scenario s(one);
        reset_over_open_attempt(s, false);
        if (QTest::currentTestFailed())
            return;
        CHAIN_OK(s.restart());
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::none); // no conflict
        QVERIFY(s.host->open_chains().empty());                  // C776-4: held, not counted
        s.group("O3-R", GroupState::released);                   // waits behind X1 (in_flight_hold)
        s.arrive("R2", milestones());
        s.run();
        QCOMPARE(s.credit("R2"), 5000);
        QVERIFY(!disposition(s.rows("R"), "O3-R"));
        QVERIFY(std::ranges::any_of(s.host->review(), [](auto &h) {
            return h.reason == HoldReason::pending_cancellation;
        }));
        QCOMPARE(count(s.host->notices(),
                       [](auto &n) { return n.kind == NoticeKind::held_work_ceiling; }),
                 std::size_t{1}); // notice only: R2 above was admitted
        expect_cancellation_unit(s.rows("R"), s.event("R", 2), m2_rule);
    }
    void c41PendingCancellationVoidedByCommitWitness() {
        Scenario s;
        reset_over_open_attempt(s, true);
        if (QTest::currentTestFailed())
            return;
        const auto x1 = s.event("R", 1);
        CHAIN_OK(s.corrupt("R", x1, Corruption::reveal_unit));
        CHAIN_OK(s.restart());
        QVERIFY(last_cancellation(s.rows("R"), x1) == CancellationKind::voided);
        QCOMPARE(s.credit(x1), 1000);
    }
    void c42PendingCancellationAppliedByRollbackWitness() {
        Scenario s;
        reset_over_open_attempt(s, false);
        if (QTest::currentTestFailed())
            return;
        const auto x1 = s.event("R", 1);
        CHAIN_OK(s.corrupt("R", x1, Corruption::closure_rolled_back));
        CHAIN_OK(s.restart());
        s.run();
        expect_cancellation_unit(s.rows("R"), x1, m1_rule);
        QCOMPARE(s.credit(x1), 0);
    }
    void c43OperatorAppliesPendingCancellationAtomically() {
        Scenario s;
        reset_over_open_attempt(s, false);
        if (QTest::currentTestFailed())
            return;
        const auto x1 = s.event("R", 1);
        const auto held = s.host->review();
        QVERIFY(held.size() == 1 &&
                held.at(0).offers == std::vector{Offer::apply_reset_cancellation});
        QVERIFY(s.host->resume(held.at(0).attempt_unit, operator_decision) ==
                ChainRefusal::not_offered);
        // The decision writes the closure, the cancellation unit's attempt, the unit and
        // _cancellations in one transaction (§6 reset transaction; review T776-14). The ack of
        // the first COMMIT that writes any of those rows is lost (an audit-only transaction is
        // not targeted), so a split decision leaves rows missing (T776-15, V776T-1).
        CHAIN_OK(s.lose_decision_commit_ack());
        const auto applied = s.host->apply_reset_cancellation(s.key("R"), x1, operator_decision);
        QVERIFY(applied != ChainRefusal::none && applied != ChainRefusal::not_implemented);
        QVERIFY(s.step().outcome == TurnOutcome::stopped); // the fault was consumed: fail-closed
        CHAIN_OK(s.restart());
        const auto r = s.rows("R");
        QVERIFY(decided(r, held.at(0).attempt_unit, ClosureKind::abandoned));
        expect_cancellation_unit(r, x1, m1_rule);
        QVERIFY(r.ends.empty());
        s.group("O3-R", GroupState::released);
        s.run();
        QVERIFY(disposition(s.rows("R"), "O3-R") == OccurrenceDisposition::admitted);
    }
};
} // namespace

QTEST_GUILESS_MAIN(RulesChainState)
#include "milestone_tests.moc"
