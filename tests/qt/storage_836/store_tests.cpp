// SPDX-License-Identifier: GPL-3.0-or-later
// #836 STORAGE-003 live clock store: one method per row of EXAMPLES.md (S, F, U1R and L rows;
// #1328 adds the read rows R1-R3).
#include "fixture.hpp"
#include "live_fixture.hpp"

namespace storage_836 {
using L = core::TimerLifecycle;
using Ph = core::CountdownPhase;
using T = core::TimerTransition;

class Storage836StoreTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // ---- Checkpoint (W5) ----
    void s01_heartbeat() {
        row([] {
            s41::Store store(f0());
            const auto o = checkpoint(store, {"A", 1}, {"O1", 1'000, 1'000});
            expect_write(o, Write::heartbeat, "S1");
            require(o.head && o.head->token == "A" && o.generation == 2 && o.revision == 1,
                    "S1: the outcome names head A and S(2, 1)");
            expect_slot(store, 2, 1, 9'000, 3'000, "S1");
            require(store.slot().document == slot_doc("O1", "K1", 1'000, 1'000),
                    "S1: the document holds the observation, UTC 1,000 and elapsed 1,000");
            require(store.head_token() == "A" && store.evidence_count() == 1,
                    "S1: head A and one evidence row (root 1)");
            expect_head(store, head_a, "S1");
        });
    }
    void s02_heartbeat_again_generation_does_not_stale() {
        row([] {
            s41::Store store(f0());
            s1(store);
            const auto states = state_rows(store);
            // The request expects (A, revision 1) while the slot is at generation 2.
            const auto o = checkpoint(store, {"A", 1}, {"O2", 2'250, 2'250});
            expect_write(o, Write::heartbeat, "S2");
            expect_slot(store, 3, 1, 7'750, 3'000, "S2");
            require(store.slot().document == slot_doc("O2", "K1", 2'250, 2'250),
                    "S2: the document holds UTC 2,250 and elapsed 2,250");
            const auto root = store.at(1, 0);
            require(store.evidence_count() == 1 && root && root->kind == 0,
                    "S2: root (1, 0) is kept and no evidence row is added");
            require(state_rows(store) == states && store.head_token() == "A",
                    "S2: no state row is added and the head stays A");
        });
    }
    void s03_regressed() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto before = store.seal();
            expect_refused(checkpoint(store, {"A", 1}, {"O3", 2'249, 2'249}), Refusal::regressed,
                           before, store.seal(), "S3");
        });
    }
    void s04_stale_head() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            expect_refused(checkpoint(store, {"B", 1}, {"O1", 1'000, 1'000}), Refusal::stale_head,
                           before, store.seal(), "S4");
        });
    }
    void s05_stale_revision() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            expect_refused(checkpoint(store, {"A", 2}, {"O1", 1'000, 1'000}),
                           Refusal::stale_revision, before, store.seal(), "S5");
        });
    }
    void s07_stale_configuration() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            Options opt;
            opt.configuration_ref = "C2";
            expect_refused(checkpoint(store, {"A", 1}, {"O1", 1'000, 1'000}, opt),
                           Refusal::stale_configuration, before, store.seal(), "S7");
        });
    }
    void s08_stale_lineage() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            expect_refused(checkpoint(store, {"A", 1}, {"O1", 1'000, 1'000, "K2"}),
                           Refusal::stale_lineage, before, store.seal(), "S8");
        });
    }
    void s09_invalid_input() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            const auto o = checkpoint(store, {"A", 1}, {"O1", 1'000, -1});
            expect_refused(o, Refusal::invalid_input, before, store.seal(), "S9");
            require(o.transaction == TransactionOutcome::not_started,
                    "S9: refused before any SQL (no transaction began)");
        });
    }

    // ---- Semantic checkpoints ----
    void s10_semantic_main_to_grace() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto o = checkpoint(store, {"A", 1}, {"O3", 10'400, 10'400});
            expect_write(o, Write::semantic, "S10");
            expect_transitions(o, {T::MainExpired, T::GraceStarted}, "S10");
            const auto n = timer(L::Active, Ph::Grace, 0, 2'600);
            expect_head(store, n, "S10");
            const auto token = store.head_token();
            require(token != "A" && o.head && o.head->token == str(token) && o.generation == 4 &&
                        o.revision == 2,
                    "S10: the outcome names the new head and S(4, 2)");
            expect_clock(store, QByteArray("A"), "K1", "O3", 10'400,
                         {{2'250, 2'250, false}, {8'150, 10'400, false}}, "S10");
            const auto op = live_ref("K1", 3, 1);
            const auto root = store.at(2, 0);
            require(root && root->kind == 0 && root->member_count == 1 && root->base == token &&
                        root->configuration == "K" && root->scope == "clock.live.v1" &&
                        root->op == op && root->installation == "I" && root->timer == "T" &&
                        root->lineage == "L" && root->ledger == 0 &&
                        root->document ==
                            s41::root_document("clock.live.v1", op, "A", token, {3, 1, 4, 2}),
                    "S10: root (2, 0), member_count 1, envelope (3, 1, 4, 2), D6 key");
            expect_slot(store, 4, 2, 0, 2'600, "S10");
            require(store.slot().base == token &&
                        store.slot().document == slot_doc("O3", "K1", 10'400, 0),
                    "S10: the slot names n; document UTC 10,400, elapsed 0");
        });
    }
    void s11_semantic_grace_expiry() {
        row([] {
            s41::Store store(f0());
            s10(store);
            const auto o = checkpoint(store, cut_of(store), {"O4", 13'000, 2'600});
            expect_write(o, Write::semantic, "S11");
            expect_transitions(o, {T::GraceExpired, T::Finished}, "S11");
            expect_head(store, timer(L::Finished, Ph::Grace, 0, 0), "S11");
            expect_slot(store, 5, 3, 0, 0, "S11");
        });
    }
    void s12_immediate_mode() {
        row([] {
            s41::Store store(f0());
            Options opt;
            opt.config = config({}, core::TimerEndMode::Immediate);
            const auto o = checkpoint(store, {"A", 1}, {"O1", 10'000, 10'000}, opt);
            expect_write(o, Write::semantic, "S12");
            expect_transitions(o, {T::MainExpired, T::Finished}, "S12");
            expect_head(store, timer(L::Finished, Ph::Main, 0, 3'000), "S12");
            expect_slot(store, 2, 2, 0, 3'000, "S12");
        });
    }
    void s13_hard_end_unpaused() {
        row([] {
            s41::Store store(f0());
            Options opt;
            opt.config = config(5'000);
            expect_write(checkpoint(store, {"A", 1}, {"O1", 4'000, 4'000}, opt), Write::heartbeat,
                         "S13 heartbeat");
            expect_slot(store, 2, 1, 6'000, 3'000, "S13 heartbeat");
            const auto o = checkpoint(store, {"A", 1}, {"O2", 5'150, 5'150}, opt);
            expect_write(o, Write::semantic, "S13");
            expect_transitions(o, {T::HardEndReached, T::Finished}, "S13");
            expect_head(store, timer(L::Finished, Ph::Main, 6'000, 3'000), "S13");
            expect_clock(store, QByteArray("A"), "K1", "O2", 5'150,
                         {{4'000, 4'000, false}, {1'150, 5'150, false}}, "S13");
        });
    }

    // ---- Manual pause (D8) ----
    void s14_pause_on() {
        row([] {
            s41::Store store(f0());
            const auto o = pause(store, {"A", 1}, {"O1", 3'000, 3'000}, true);
            expect_write(o, Write::semantic, "S14");
            expect_head(store, timer(L::Active, Ph::Main, 7'000, 3'000), "S14");
            expect_slot(store, 2, 2, 7'000, 3'000, "S14");
            require(store.slot().document == slot_doc("O1", "K1", 3'000, 0, manual_mask),
                    "S14: the slot pause is {Manual}; document UTC 3,000, elapsed 0");
        });
    }
    void s15_paused_checkpoint() {
        row([] {
            s41::Store store(f0());
            s14(store);
            const auto before = store.seal();
            const auto o = checkpoint(store, cut_of(store), {"O2", 8'000, 5'000});
            require(o.refused == Refusal::none && o.write == Write::none && o.paused,
                    "S15: none, paused; got " + tuple(o));
            require(before == store.seal(), "S15: no write");
        });
    }
    void s16_resume() {
        row([] {
            s41::Store store(f0());
            s14(store);
            const auto o = pause(store, cut_of(store), {"O2", 8'000, 5'000}, false);
            expect_write(o, Write::semantic, "S16");
            expect_head(store, timer(L::Active, Ph::Main, 7'000, 3'000), "S16");
            expect_slot(store, 3, 3, 7'000, 3'000, "S16");
            require(store.slot().document == slot_doc("O2", "K1", 8'000, 0),
                    "S16: the slot pause is empty; document UTC 8,000, elapsed 0");
        });
    }
    void s17_unchanged() {
        row([] {
            s41::Store store(f0());
            s14(store);
            const auto before = store.seal();
            expect_refused(pause(store, cut_of(store), {"O2", 4'000, 1'000}, true),
                           Refusal::unchanged, before, store.seal(), "S17");
        });
    }
    void s18_hard_end_while_paused() {
        row([] {
            s41::Store store(f0());
            Options opt;
            opt.config = config(9'000);
            s14(store, opt);
            const auto o = checkpoint(store, cut_of(store), {"O2", 9'500, 6'500}, opt);
            expect_write(o, Write::semantic, "S18");
            expect_transitions(o, {T::HardEndReached, T::Finished}, "S18");
            expect_head(store, timer(L::Finished, Ph::Main, 7'000, 3'000), "S18");
        });
    }
    void s19_finished() {
        row([] {
            s41::Store store(f0());
            s11(store);
            const auto before = store.seal();
            expect_refused(checkpoint(store, cut_of(store), {"O5", 14'000, 1'000}),
                           Refusal::finished, before, store.seal(), "S19 checkpoint");
            expect_refused(pause(store, cut_of(store), {"O5", 14'000, 1'000}, true),
                           Refusal::finished, before, store.seal(), "S19 Manual on");
        });
    }
    void s20_review_pending() {
        row([] {
            s41::Store store(f0());
            x3(store);
            const auto cut = cut_of(store);
            require(cut.token == "A" && cut.revision == 3, "S20 fixture: X3 keeps A at S(3, 3)");
            const auto before = store.seal();
            expect_refused(checkpoint(store, cut, {"O1", 1'000, 1'000}), Refusal::review_pending,
                           before, store.seal(), "S20 checkpoint");
            expect_refused(pause(store, cut, {"O1", 1'000, 1'000}, true), Refusal::review_pending,
                           before, store.seal(), "S20 Manual on");
        });
    }

    // ---- Normal-entry anchor (D7) ----
    void s21_anchor_after_heartbeats() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto o = anchor(store, {"A", 1}, {"R1", 60'000, 0, "K2"});
            expect_write(o, Write::semantic, "S21");
            expect_transitions(o, {}, "S21");
            expect_head(store, timer(L::Active, Ph::Main, 7'750, 3'000), "S21");
            expect_clock(store, QByteArray("A"), "K2", "R1", 60'000, {{2'250, 2'250, false}},
                         "S21");
            expect_slot(store, 4, 2, 7'750, 3'000, "S21");
            require(store.slot().document == slot_doc("R1", "K2", 60'000, 0),
                    "S21: document K2, UTC 60,000, elapsed 0");
        });
    }
    void s22_anchor_no_heartbeat() {
        row([] {
            s41::Store store(f0());
            const auto o = anchor(store, {"A", 1}, {"R1", 60'000, 0, "K2"});
            expect_write(o, Write::semantic, "S22");
            expect_head(store, head_a, "S22");
            expect_clock(store, QByteArray("A"), "K2", "R1", 60'000, {}, "S22");
            expect_slot(store, 2, 2, 10'000, 3'000, "S22");
        });
    }
    void s23_anchor_hard_end_passed() {
        row([] {
            s41::Store store(f0());
            Options opt;
            opt.config = config(50'000);
            expect_write(checkpoint(store, {"A", 1}, {"O1", 1'000, 1'000}, opt), Write::heartbeat,
                         "S23 S1");
            expect_write(checkpoint(store, {"A", 1}, {"O2", 2'250, 2'250}, opt), Write::heartbeat,
                         "S23 S2");
            const auto o = anchor(store, {"A", 1}, {"R1", 60'000, 0, "K2"}, opt);
            expect_write(o, Write::semantic, "S23");
            expect_transitions(o, {T::HardEndReached, T::Finished}, "S23");
            expect_head(store, timer(L::Finished, Ph::Main, 7'750, 3'000), "S23");
            expect_clock(store, QByteArray("A"), "K2", "R1", 60'000,
                         {{2'250, 2'250, false}, {0, 60'000, false}}, "S23");
        });
    }
    void s24_anchor_finished() {
        row([] {
            s41::Store store(f0());
            s11(store);
            const auto finished = head(store);
            const auto o = anchor(store, cut_of(store), {"R1", 60'000, 0, "K2"});
            expect_write(o, Write::semantic, "S24");
            expect_transitions(o, {}, "S24");
            expect_head(store, finished.timer, "S24");
            require(finished.timer.lifecycle == L::Finished, "S24: the head stays Finished");
            expect_clock(store, finished.token, "K2", "R1", 60'000, {}, "S24");
        });
    }
    void s25_contradictory() {
        row([] {
            s41::Store store(f0());
            s2(store);
            store.exec("UPDATE subathon_clock_checkpoint SET main_ms=7751");
            const auto before = store.seal();
            expect_refused(checkpoint(store, {"A", 1}, {"O3", 3'000, 3'000}),
                           Refusal::contradictory, before, store.seal(), "S25 checkpoint");
            expect_refused(pause(store, {"A", 1}, {"O3", 3'000, 3'000}, true),
                           Refusal::contradictory, before, store.seal(), "S25 Manual on");
        });
    }
    void s26_policy_unavailable() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            for (const auto policy :
                 {core::DowntimePolicy::CountElapsed, core::DowntimePolicy::Review})
                expect_refused(anchor(store, {"A", 1}, {"R1", 60'000, 0, "K2"}, {}, policy),
                               Refusal::policy_unavailable, before, store.seal(), "S26");
        });
    }
    void s27_anchor_review_pending() {
        row([] {
            s41::Store store(f0());
            x3(store);
            const auto before = store.seal();
            expect_refused(anchor(store, cut_of(store), {"R1", 60'000, 0, "K2"}),
                           Refusal::review_pending, before, store.seal(), "S27");
        });
    }
    void s28_anchor_stale() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            expect_refused(anchor(store, {"A", 2}, {"R1", 60'000, 0, "K2"}),
                           Refusal::stale_revision, before, store.seal(), "S28");
        });
    }

    // ---- The follow (D3 with the 836.1 condition, D4) ----
    void f1_follow_accepts_heartbeat_form() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            s2(store);
            const auto c = command(store, {{2'250, 2'250, false}, {250, 2'500, false}});
            require(c.transaction == TransactionOutcome::committed &&
                        c.work_error == WorkError::none && c.response &&
                        c.response->disposition == ApplicationServiceDisposition::applied,
                    "F1: the #312 stage commits the applied command");
            require(store.head_token() == "B", "F1: the head is B");
            expect_head(store, timer(L::Active, Ph::Main, 7'637, 3'000), "F1");
            expect_slot(store, 4, 2, 7'637, 3'000, "F1");
            const auto root = store.at(2, 0);
            require(root && root->document == s41::root_document("S", "Q", "A", "B", {3, 1, 4, 2}),
                    "F1: root (2, 0) with envelope (3, 1, 4, 2)");
        });
    }
    void f2_follow_strict_without_heartbeat() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            store.exec("UPDATE subathon_clock_checkpoint SET main_ms=9999");
            const auto before = store.seal();
            const auto c = command(store, {{250, 250, false}});
            require(c.transaction != TransactionOutcome::committed &&
                        c.work_error == WorkError::sql_failure && !c.response,
                    "F2: the #312 stage is refused (sql_failure)");
            require(before == store.seal(), "F2: no write");
        });
    }
    void f3_follow_refuses_raised_projection() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            s2(store);
            store.exec("UPDATE subathon_clock_checkpoint SET main_ms=10001");
            const auto before = store.seal();
            const auto c = command(store, {{2'250, 2'250, false}, {250, 2'500, false}});
            require(c.transaction != TransactionOutcome::committed &&
                        c.work_error == WorkError::sql_failure && !c.response,
                    "F3: the #312 stage is refused (sql_failure)");
            require(before == store.seal(), "F3: no write");
        });
    }
    void f4_keyed_store_refuses() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto before = store.seal();
            s41::expect_refused(store.restore(s41::Facts{}), s41::Step::a1_cut, before,
                                store.seal(), "F4");
        });
    }
    void f5_command_first_segment() {
        row([] {
            s41::Store store(f0());
            seed_sources(store);
            s2(store);
            const auto before = store.seal();
            const auto c = command(store, {{250, 2'500, false}});
            require(c.transaction != TransactionOutcome::committed &&
                        c.work_error == WorkError::sql_failure && !c.response,
                    "F5: the #312 stage that skips the heartbeat step is refused (sql_failure)");
            require(before == store.seal(), "F5: no write");
        });
    }
    void f6_refund_first_segment() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto before = store.seal();
            const auto skipped = follow_h1(store,
                                           state("R",
                                                 sas1("A", "K1", "N", 2'500, {{250, 2'500, false}},
                                                      timer(L::Active, Ph::Main, 9'750, 3'000)),
                                                 timer(L::Active, Ph::Main, 9'750, 3'000)),
                                           {"S", "F6"});
            require(skipped.transaction != TransactionOutcome::committed &&
                        skipped.error == WorkError::sql_failure,
                    "F6: the H1 follow that skips the heartbeat step is refused (sql_failure)");
            require(before == store.seal(), "F6: no write");
            const auto after = timer(L::Active, Ph::Main, 7'500, 3'000);
            const auto accepted =
                follow_h1(store,
                          state("R",
                                sas1("A", "K1", "N", 2'500,
                                     {{2'250, 2'250, false}, {250, 2'500, false}}, after),
                                after),
                          {"S", "F6"});
            require(accepted.transaction == TransactionOutcome::committed &&
                        accepted.error == WorkError::none,
                    "F6: the H1 follow that starts with the heartbeat step commits");
            expect_slot(store, 4, 2, 7'500, 3'000, "F6");
        });
    }
    void f7_anchor_first_segment() {
        row([] {
            s41::Store store(f0());
            s2(store);
            store.exec("UPDATE subathon_clock_checkpoint SET main_ms=7751");
            const auto before = store.seal();
            expect_refused(anchor(store, {"A", 1}, {"R1", 60'000, 0, "K2"}), Refusal::contradictory,
                           before, store.seal(), "F7");
        });
    }
    void f8_review_refuses_heartbeat_form() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto before = store.seal();
            // contribution_review_operation.hpp:332-338: the Review stages row.after, a copy of
            // the current state that keeps the head's own SAS1 document with a new timer.
            const auto own = s41::sas1(f0().head);
            const auto result = follow_h1(
                store, state("V", own, timer(L::Active, Ph::Main, 7'887, 3'000)), {"S", "F8"});
            require(result.transaction != TransactionOutcome::committed &&
                        result.error == WorkError::sql_failure,
                    "F8: the Review stage's follow is refused (sql_failure)");
            require(before == store.seal(), "F8: no write");
        });
    }

    // ---- U1R (D14) ----
    void u1r_reopen_refused() {
        row([] {
            s41::Store store(f0());
            s11(store);
            const auto finished = timer(L::Finished, Ph::Grace, 0, 0);
            const auto before = store.seal();
            expect_refused(pause(store, cut_of(store), {"O5", 14'000, 1'000}, false),
                           Refusal::finished, before, store.seal(), "U1R Manual off");
            expect_write(anchor(store, cut_of(store), {"R1", 60'000, 0, "K2"}), Write::semantic,
                         "U1R anchor");
            expect_head(store, finished, "U1R anchor");
            const auto anchored = store.seal();
            expect_refused(checkpoint(store, cut_of(store), {"O6", 61'000, 1'000, "K2"}),
                           Refusal::finished, anchored, store.seal(), "U1R checkpoint");
            expect_head(store, finished, "U1R");
        });
    }

    // ---- Lost acknowledgement, rollback and readback (W6) ----
    void l1_lost_commit_ack() {
        row([] {
            s41::Store store(f0());
            Options opt;
            opt.fault = Fault::lose_next_commit_ack;
            const auto o = checkpoint(store, {"A", 1}, {"O1", 1'000, 1'000}, opt);
            require(o.transaction == TransactionOutcome::outcome_unknown &&
                        o.error == WorkError::uncertain_outcome && !o.head,
                    "L1: outcome_unknown, nothing published; got " + tuple(o));
            store.restart();
            const auto s = store.slot();
            const bool is_new = s.generation == 2 && s.revision == 1 && s.main == 9'000 &&
                                s.document == slot_doc("O1", "K1", 1'000, 1'000);
            const bool is_old = s.generation == 1 && s.revision == 1 && s.main == 10'000 &&
                                s.document == slot_doc("O0", "K1", 0, 0);
            require((is_new || is_old) && s.grace == 3'000 && store.head_token() == "A" &&
                        store.evidence_count() == 1,
                    "L1: the reopened store is exactly the new or the old closure");
        });
    }
    void l2_known_rollback() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto before = store.seal();
            Options opt;
            opt.before_readback = [](const SqliteWorkSession &) {
                throw std::runtime_error("L2: abort before the readback");
            };
            const auto o = checkpoint(store, {"A", 1}, {"O3", 10'400, 10'400}, opt);
            require(o.transaction == TransactionOutcome::rolled_back && !o.head,
                    "L2: rolled_back, nothing published; got " + tuple(o));
            require(store.head_token() == "A" && !store.at(2, 0), "L2: head A and no root 2");
            expect_slot(store, 3, 1, 7'750, 3'000, "L2");
            require(before == store.seal(), "L2: the old closure");
        });
    }
    void l3_readback_mismatch() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto before = store.seal();
            Options opt;
            opt.before_readback = [](const SqliteWorkSession &s) {
                (void)s.execute({"UPDATE main.subathon_clock_checkpoint SET cadence_ms=2000", {}});
            };
            const auto o = checkpoint(store, {"A", 1}, {"O3", 10'400, 10'400}, opt);
            require(o.transaction == TransactionOutcome::rolled_back &&
                        o.error == WorkError::sql_failure && !o.head,
                    "L3: refused before COMMIT (sql_failure); got " + tuple(o));
            require(before == store.seal(), "L3: the old closure");
        });
    }

    // ---- The read (#1328 N1) ----
    void r1_read_f0() {
        row([] {
            s41::Store store(f0());
            const auto before = store.seal();
            const auto o = read(store.file().path());
            require(o.transaction == TransactionOutcome::rolled_back &&
                        o.error == WorkError::not_committed,
                    "R1: the read rolls back (rolled_back, not_committed)");
            sd::LiveStoredCut expected;
            expected.head = s41::snapshot_of(f0().head);
            expected.generation = 1;
            expected.revision = 1;
            expected.cadence_ms = 1'000;
            expected.clock_lineage = "K1";
            require(o.cut && same(*o.cut, expected),
                    "R1: head A, S(1,1), cadence 1,000, lineage K1, no heartbeat, pause {}");
            require(before == store.seal(), "R1: the store file is unchanged");
        });
    }
    void r2_read_heartbeat() {
        row([] {
            s41::Store store(f0());
            s2(store);
            const auto before = store.seal();
            const auto o = read(store.file().path());
            require(o.transaction == TransactionOutcome::rolled_back &&
                        o.error == WorkError::not_committed,
                    "R2: the read rolls back (rolled_back, not_committed)");
            sd::LiveStoredCut expected;
            expected.head = s41::snapshot_of(f0().head);
            expected.generation = 3;
            expected.revision = 1;
            expected.cadence_ms = 1'000;
            expected.clock_lineage = "K1";
            expected.heartbeat = step(2'250, 2'250);
            require(o.cut && same(*o.cut, expected),
                    "R2: head A, S(3,1), heartbeat {2,250, 2,250, 0}, cadence 1,000, lineage K1");
            require(before == store.seal(), "R2: the store file is unchanged");
        });
    }
    void r3_read_empty() {
        row([] {
            EmptyStore store;
            const auto before = store.seal();
            const auto o = read(store.path());
            require(o.transaction == TransactionOutcome::rolled_back &&
                        o.error == WorkError::not_committed && !o.cut,
                    "R3: the read rolls back (rolled_back, not_committed) and the cut is absent");
            require(before == store.seal(), "R3: no write");
        });
    }
};

} // namespace storage_836

QTEST_GUILESS_MAIN(storage_836::Storage836StoreTests)
#include "store_tests.moc"
