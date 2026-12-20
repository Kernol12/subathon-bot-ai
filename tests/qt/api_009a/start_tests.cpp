// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3) Q/S rows: the program's first Start (318.1), its timer family ports under
// the #280 Dispatcher, the pending pair at opening and the provider connection gate (EQ A). One
// method per row of the PR case table (plan §4 with errata E1, amended by 1468.2). Samples are
// (monotonic since the head's anchor, UTC) as TL §7 gives them. Server file: config_1305 F
// (timer "main", Main 3600000, Grace 120000 fresh, no hard end) unless a row edits it.
#include "start_fixture.hpp"

using namespace api009a3;
namespace {
const auto l02 = state("active", "main", 3600000, 120000, "[]", 1000);            // TL l.225
const auto l04 = state("active", "main", 3598000, 120000, R"(["manual"])", 3000); // TL l.227
const auto hard_end = [](QByteArray bytes) {
    return edit(bytes, R"("hard_end_utc_ms": null)", R"("hard_end_utc_ms": 1000)");
};
} // namespace

class StartTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // B03a (318.1; TL S01, L02, G4, G5; EQ A): Start on a Ready store commits W1 once: head
    // Active Main 3600000 Grace 120000 observed at the Start sample, R and R2 retained unlinked,
    // score(track) 0, slot S(1, 1); the gate opens once after the COMMIT.
    void B03a_first_start_commits_w1() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.connects, 0);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.connects, 1);
            QCOMPARE(r.call(Route::state), l02);
            r.stop();
            const auto file = r.settings();
            const auto read = r.cut();
            QVERIFY(read.cut);
            const auto &head = read.cut->head;
            QCOMPARE(head.configuration_ref, file.configuration_ref);
            QVERIFY(head.timer.lifecycle == core::TimerLifecycle::Active &&
                    head.timer.phase == core::CountdownPhase::Main &&
                    head.timer.main_remaining_ms == 3600000 &&
                    head.timer.grace_remaining_ms == 120000 && !head.timer.awaiting_confirmation);
            QCOMPARE(head.balances.size(), std::size_t(1));
            QVERIFY(head.balances[0].kind == ApplicationBalanceKind::score);
            QCOMPARE(head.balances[0].target_ref, file.milestones.track_ref);
            QCOMPARE(head.balances[0].units, std::int64_t(0));
            QVERIFY(r.retained(file.configuration_ref, file.rules_document));
            QVERIFY(r.retained(file.file_ref, file.file_document));
            QCOMPARE(r.inspect("SELECT generation,revision FROM subathon_clock_checkpoint"),
                     (SqlRows{{1, 1}}));
        });
    }
    // B03b (TL S02): the same operation after W1's commit answers already_started and writes
    // nothing.
    void B03b_repeat_start_already_started() {
        row([] {
            StartRig r;
            r.prepare();
            seed::started(r.db, r.settings(), 1000);
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            r.now = {5000, 6000};
            QCOMPARE(r.call(Route::start, start_01), disposition("already_started"));
            QVERIFY(r.image() == before);
        });
    }
    // B04 (318.1, ST11; Q8 way 1: the production entry's writer bound_value_bytes, set below
    // R2's file bytes and above R's document): R2 retention fails inside the Start work, so the
    // work rolls back: 503 unavailable (TL §3 "any WorkError"), nothing written, gate closed,
    // GET L01. Control: the same store under default limits starts.
    void B04_retention_failure_rolls_back() {
        row([] {
            StartRig r;
            r.prepare();
            const auto file = r.settings();
            StorageLimits limits;
            limits.bound_value_bytes = file.file_document.size() - 1;
            require(file.rules_document.size() < limits.bound_value_bytes,
                    "FIXTURE: R fits the bound, R2 does not");
            QCOMPARE(r.launch(limits).status, Status::ready);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), unavailable);
            QVERIFY(r.image() == before);
            QCOMPARE(r.connects, 0);
            QCOMPARE(r.call(Route::state), ready_state);
            r.stop();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
        });
    }
    // B05a (TL S03; spec l.171 "at or before"): a hard end at the Start observation refuses
    // with deadline_reached; nothing written; GET L01; gate closed.
    void B05a_hard_end_at_start_deadline_reached() {
        row([] {
            StartRig r;
            r.bytes = hard_end(r.bytes);
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("deadline_reached"));
            QVERIFY(r.image() == before);
            QCOMPARE(r.call(Route::state), ready_state);
            QCOMPARE(r.connects, 0);
        });
    }
    // B05b (TL S04, S12, G5): issue_start samples UTC 999 and every later read gives 1000;
    // admission sees 999, so the Start is admitted and the head is observed at 999.
    void B05b_hard_end_after_observation_started() {
        row([] {
            StartRig r;
            r.bytes = hard_end(r.bytes);
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.next = {{0, 999}, {1, 1000}};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.call(Route::state), state("active", "main", 3600000, 120000, "[]", 999));
        });
    }
    // B06b (TL S09, §1 "missing or unknown authority denies"): B's session holds no timer USE:
    // the in-work check denies, 403 not_authorized, nothing written, gate closed.
    void B06b_session_without_use_denied() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01, 'B'), refused(403, "not_authorized"));
            QVERIFY(r.image() == before);
            QCOMPARE(r.connects, 0);
        });
    }
    // B06c (TL S11; EQ A): the COMMIT acknowledgement of the Start work is lost: 503
    // outcome_unknown, the gate stays closed; the stopped store shows the committed head.
    void B06c_lost_commit_ack_outcome_unknown() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QVERIFY(r.writer);
            QCOMPARE(
                subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *r.writer, subathon::server::testing::WorkControlFault::lose_next_commit_ack),
                StorageError::none);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), refused(503, "outcome_unknown"));
            QCOMPARE(r.connects, 0);
            r.stop();
            QCOMPARE(r.count("subathon_app_head"), qint64(1));
        });
    }
    // B07 (TL L03; #836 restart): after Start, a heartbeat at (5000, 6000) gives L03; after a
    // restart (new process, sample (0, 600000)) Main is still 3595000: no offline debit and no
    // pending review.
    void B07_heartbeat_then_restart_no_debit() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.fire({5000, 6000}));
            QCOMPARE(r.call(Route::state), state("active", "main", 3595000, 120000, "[]", 6000));
            r.stop();
            r.now = {0, 600000};
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.call(Route::state), state("active", "main", 3595000, 120000, "[]", 600000));
            r.stop();
            const auto read = r.cut();
            QVERIFY(read.cut && !read.cut->pending);
        });
    }
    // B08 (1468.2 Q4: TL l.34-35, P08 l.251, L06 l.229): a pending keyed pair at opening: the
    // program serves, the clock is review_pending, all three routes answer 503 unavailable,
    // nothing is written, no Review is created and the gate stays closed.
    void B08_pending_pair_routes_unavailable() {
        row([] {
            StartRig r;
            r.prepare();
            const auto file = r.settings();
            seed::started(r.db, file, 1000);
            seed::pending_pair(
                r.db,
                {core::TimerLifecycle::Active, core::CountdownPhase::Main, 3600000, 120000, false},
                file.timer.config, 0);
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.program->unavailable(), Off::review_pending);
            const auto before = r.image();
            QCOMPARE(r.call(Route::state), unavailable);
            QCOMPARE(r.call(Route::start, start_01), unavailable);
            QCOMPARE(r.call(Route::manual_pause, pause(true)), unavailable);
            QVERIFY(r.image() == before);
            QCOMPARE(r.connects, 0);
        });
    }
    // B10a (TL P01, L04): pause true at (2000, 3000) after Start: applied, then L04.
    void B10a_pause_applied() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            r.now = {2000, 3000};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("applied"));
            QCOMPARE(r.call(Route::state), l04);
        });
    }
    // B10b (TL P02): the same pause again: unchanged, nothing written.
    void B10b_pause_again_unchanged() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            r.now = {2000, 3000};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("applied"));
            const auto before = r.image();
            r.now = {2500, 3500};
            QCOMPARE(r.call(Route::manual_pause, pause(true, "03")), disposition("unchanged"));
            QVERIFY(r.image() == before);
        });
    }
    // B10c (TL P03): pause false at (10000, 13000) after B10a: applied; Main stays 3598000.
    void B10c_unpause_applied() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            r.now = {2000, 3000};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("applied"));
            r.now = {10000, 13000};
            QCOMPARE(r.call(Route::manual_pause, pause(false, "03")), disposition("applied"));
            QCOMPARE(r.call(Route::state), state("active", "main", 3598000, 120000, "[]", 13000));
        });
    }
    // B10d (TL P04): pause before any Start: not_started, nothing written.
    void B10d_pause_before_start_not_started() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto before = r.image();
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("not_started"));
            QVERIFY(r.image() == before);
        });
    }
    // B10e (TL P05, L05, G2): the head is Finished after an unpaused Grace expiry (the wake at
    // elapsed 3720000 = Main 3600000 + Grace 120000, UTC 3721000): pause answers finished,
    // and the GET after the refusal equals the GET before it (L05), not 503.
    void B10e_pause_on_finished_head() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.fire({3720000, 3721000}));
            const auto l05 = state("finished", "grace", 0, 0, "[]", 3721000);
            QCOMPARE(r.call(Route::state), l05);
            const auto before = r.image();
            QCOMPARE(r.call(Route::manual_pause, pause(true)), disposition("finished"));
            QVERIFY(r.image() == before);
            QCOMPARE(r.call(Route::state), l05);
        });
    }
    // B10f (TL P10, G2): after Start, a head move by an observation this clock did not issue
    // (a semantic checkpoint written on the program's writer by the store owner); the pause's
    // prerequisite resync fails other than by no head or a Ready head: one 503 unavailable,
    // nothing written.
    void B10f_pause_resync_fails_unavailable() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QVERIFY(r.writer);
            auto read = std::make_shared<std::optional<sd::LiveReadOutcome>>();
            QCOMPARE(sd::LiveClockStore::read(*r.writer, [read](auto o) { *read = std::move(o); }),
                     StorageError::none);
            QVERIFY(QTest::qWaitFor([read] { return read->has_value(); }, 10000));
            QVERIFY((**read).cut);
            const auto &c = *(**read).cut;
            const auto file = r.settings();
            auto moved = std::make_shared<std::optional<sd::LiveOutcome>>();
            QCOMPARE(
                sd::LiveClockStore::checkpoint(*r.writer,
                                               {{c.head.token, c.revision},
                                                {file.configuration_ref, file.timer.config},
                                                {"foreign", c.clock_lineage, 3602000, 3601000}},
                                               [moved](auto o) { *moved = std::move(o); }),
                StorageError::none);
            QVERIFY(QTest::qWaitFor([moved] { return moved->has_value(); }, 10000));
            QVERIFY((**moved).write == sd::LiveWrite::semantic);
            const auto before = r.image();
            r.now = {3602500, 3603500};
            QCOMPARE(r.call(Route::manual_pause, pause(true)), unavailable);
            QVERIFY(r.image() == before);
        });
    }
    // C01g (EQ A; 1348.1): with provider settings present, the adapter is not invoked at a
    // Ready startup or by a refused Start, once after W1's acknowledged COMMIT, and once at a
    // restart on the started store.
    void C01g_gate_opens_once_after_w1() {
        row([] {
            StartRig r;
            r.bytes = edit(r.bytes, R"("revision": 1)", R"("revision": 2)"); // Twitch: revision 2
            r.bytes = edit(r.bytes, "\"streamelements\": {",
                           "\"streamelements\": {\"channel_id\":\"room\",");
            r.bytes = edit(r.bytes, "\"providers\": {",
                           "\"providers\": {\"twitch\":{\"installation_callback_url\":"
                           "\"https://example.invalid/callback\"},");
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.connects, 0);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01, 'B'), refused(403, "not_authorized"));
            QCOMPARE(r.connects, 0);
            QCOMPARE(r.call(Route::start, start_01), disposition("started"));
            QCOMPARE(r.connects, 1);
            QCOMPARE(r.call(Route::start, start_01), disposition("already_started"));
            QCOMPARE(r.connects, 1);
            r.stop();
            r.now = {0, 60000};
            QCOMPARE(r.launch().status, Status::ready);
            QCOMPARE(r.connects, 1);
        });
    }
    // C08g (EQ A; DF.5): a Ready store after startup and after a refused Start holds no R, no
    // R2 and no application head; the gate is closed.
    void C08g_ready_store_retains_nothing() {
        row([] {
            StartRig r;
            r.prepare();
            QCOMPARE(r.launch().status, Status::ready);
            const auto empty = SqlRows{{0, 0}};
            const QString counts = "SELECT (SELECT count(*) FROM subathon_retained_configurations),"
                                   "(SELECT count(*) FROM subathon_app_head)";
            QCOMPARE(r.inspect(counts), empty);
            r.now = {0, 1000};
            QCOMPARE(r.call(Route::start, start_01, 'B'), refused(403, "not_authorized"));
            QCOMPARE(r.inspect(counts), empty);
            QCOMPARE(r.connects, 0);
        });
    }
    // G01 (1468.2 Q4 added row): the gate stays closed in every latched state at entry:
    // review_pending (pending pair), configuration (R2 missing), unqualified (sampler fails).
    // Control: the same started store with R2 and a qualified sampler opens it once at entry.
    void G01_gate_closed_in_latched_states() {
        row([] {
            enum class Latch { review_pending, configuration, unqualified, none };
            for (const auto latch :
                 {Latch::review_pending, Latch::configuration, Latch::unqualified, Latch::none}) {
                StartRig r;
                r.prepare();
                const auto file = r.settings();
                seed::started(r.db, file, 1000, "\x01", latch != Latch::configuration);
                if (latch == Latch::review_pending)
                    seed::pending_pair(r.db,
                                       {core::TimerLifecycle::Active, core::CountdownPhase::Main,
                                        3600000, 120000, false},
                                       file.timer.config, 0);
                r.qualified = latch != Latch::unqualified;
                r.now = {0, 60000};
                (void)r.launch();
                QCOMPARE(r.connects, latch == Latch::none ? 1 : 0);
            }
        });
    }
};
QTEST_GUILESS_MAIN(StartTests)
#include "start_tests.moc"
