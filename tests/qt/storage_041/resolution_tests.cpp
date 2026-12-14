// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-041 (#835) contract C1b (docs/contracts/storage-041-keyed-resolution-v1.md): one
// method per row of the §15 examples table (X25, X26, X30-X50) and per §16 obligation (M1, M4,
// K1 x3, K2 x2, K4 x5, K5 x11, K6 x2). Expected values come from the contract, fix2 l.52 and
// core's cited rules, never from the implementation.
#include "fixture.hpp"

using namespace storage_041;

namespace {
using Life = core::TimerLifecycle;
using Choice = core::RecoveryOfflineChoice;

core::TimerConfig hard_end(qint64 at) {
    return {core::TimerEndMode::Grace, 120'000, core::GraceReuse::Fresh, at};
}
// C1b K4 N2/N3, K6: the new head's typed timer in hard-end form of o.
core::TimerState finished(core::TimerState t) {
    t.lifecycle = Life::Finished;
    t.awaiting_confirmation = false;
    return t;
}
// The admitted cut after one admission at S(1, 1).
constexpr qint64 g_admitted = 3, s_admitted = 3;

// One resolution through K5-bound inputs on a store admitted with `facts`.
Outcome resolve_bound(Store &store, const Outcome &admitted, const HeadSpec &o,
                      const core::TimerConfig &config, Choice choice, qint64 g = g_admitted,
                      qint64 s = s_admitted, std::optional<qint64> observed = 13'000,
                      const Hooks &hooks = {}) {
    return store.resolve(
        request_of(review_of(*admitted.episode, o, config, g, s, held_pause(), choice, observed)),
        hooks);
}
void expect_resolved(Store &store, const Outcome &o, qint64 s = s_admitted) {
    expect_committed(o, "The resolution commits");
    const auto slot = store.slot();
    require(slot.revision == s + 2 && slot.generation == s + 2 && !slot.pending_revision &&
                !slot.pending_ordinal,
            "K1 (5): S(g+2, s+2) with the pending pair cleared");
    const auto doc = sd::decode_keyed_slot(slot.document);
    require(doc && !doc->pause.reasons.contains(core::PauseReason::RecoveryReview),
            "K1 (5): RecoveryReview cleared");
}
// A K5-bound review that refuses: StaleReview and no write.
void expect_stale(Store &store, const sd::KeyedResolveRequest &request, const QString &what) {
    const auto before = store.seal();
    const auto o = store.resolve(request);
    expect_refused(o, Step::k5, before, store.seal(), what);
    require(o.review == core::RecoveryKeyedReviewRefusal::StaleReview, what + ": StaleReview");
}
// K5 timer rows: the snapshot timer is the record's review hold (`hold`), o differs from it.
void k5_timer_row(core::TimerState hold, core::TimerState o_timer, core::TimerConfig config,
                  const QString &what) {
    StoreSpec spec;
    spec.head.timer = o_timer;
    Store store(spec);
    Facts facts;
    facts.timer = hold;
    facts.config = config;
    const auto admitted = admit(store, facts);
    auto bound = spec.head;
    bound.timer = hold;
    expect_stale(store,
                 request_of(review_of(*admitted.episode, bound, config, g_admitted, s_admitted,
                                      held_pause(), Choice::Freeze)),
                 what);
}
SqliteWorkResult attempt(Store &store, const std::function<void(const SqliteWorkSession &)> &body) {
    SqliteWriter writer;
    require(writer.open(store.file().path(), setup_limits) == StorageError::none,
            "The writer opens the store");
    return qt_test_support::run_work(
        writer,
        [&body](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            body(session);
            session.commit();
            return 1;
        },
        timeout_ms);
}
// A resolution request for a store whose episode is synthetic (§8 fails before K5).
sd::KeyedResolveRequest synthetic_request(core::RecoveryKeyedReviewAccess access) {
    sd::KeyedEpisode episode;
    episode.episode_ref = "e";
    auto input = std::make_shared<sd::KeyedInputStorage>();
    input->input.original.basis = {"L", "c", "K", "f"};
    episode.input = input;
    episode.record.ref = {"r", 1};
    auto r = review_of(episode, HeadSpec{}, Facts{}.config, g_admitted, s_admitted, held_pause(),
                       Choice::Freeze);
    r.access = std::move(access);
    return request_of(r);
}
// C1a X19's store: an admitted two-page episode whose second page is altered.
void make_x19(Store &store) {
    auto body = body_of(524'288);
    expect_committed(store.admit_body(body), "X19 store admission (X4)");
    auto page = body.mid(262'144);
    page[1000] = char(page[1000] ^ 0x01);
    store.exec("UPDATE subathon_clock_evidence SET document=? WHERE revision=2 AND ordinal=3",
               {page});
}
// A slot document as the codec rows build it: the defaults of SlotSpec.
sd::KeyedSlotDocument base_slot() {
    const auto d = sd::decode_keyed_slot(slot_document(SlotSpec{}));
    require(d.has_value(), "The default form-0 slot document decodes");
    return *d;
}
HeadSpec with_balances() {
    HeadSpec o;
    o.balances = {{2, "m", 7}, {3, "n", 9}};
    return o;
}
} // namespace

class Storage041Resolution : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void x25_slot_lineage_differs() {
        row([] {
            Store store;
            admit(store);
            auto slot = store.spec().slot;
            slot.lineage = "Z";
            slot.mask = 0x10;
            slot.frontier = 12'000;
            store.set_slot(slot);
            store.exec("UPDATE subathon_clock_evidence SET lineage_ref=X'5a' WHERE revision=3 AND "
                       "ordinal=0");
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::v1, sd::KeyedW6::w6_4, before, store.seal(),
                           "X25");
        });
    }
    void x26_reload_input_basis() {
        row([] {
            Store store;
            admit(store);
            const auto before = store.seal();
            const auto o = store.restore({});
            expect_committed(o, "X26 reload");
            require(!o.admitted && o.episode && o.review_hold && store.seal() == before,
                    "X26: the reload validates without a write");
            const auto &basis = o.episode->input->input.original.basis;
            require(basis.timer_lineage == "L" && basis.checkpoint_ref == cut(1, 1) &&
                        basis.configuration_revision == "K",
                    "X26: input basis = slot lineage, cut generation/revision, config ref");
        });
    }
    void x30_gap_unknown_count_configured() {
        row([] {
            Store store;
            Facts facts;
            facts.policy = core::DowntimePolicy::CountElapsed;
            facts.gap_unavailable = core::RecoveryGapUnavailable::Unknown;
            const auto o = admit(store, facts);
            require(o.episode->record.preview.preview.gap_unavailable ==
                            core::RecoveryGapUnavailable::Unknown &&
                        o.review_hold &&
                        o.review_hold->pause.reasons.contains(core::PauseReason::RecoveryReview),
                    "X30: restore proceeds with the Review hold");
        });
    }
    void x31_resolve_freeze() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            const auto o =
                resolve_bound(store, admitted, store.spec().head, facts.config, Choice::Freeze);
            expect_resolved(store, o);
            const auto kind2 = store.at(4, 1);
            require(kind2 && kind2->kind == 2 && kind2->link_revision == 2 &&
                        kind2->link_ordinal == 1 && kind2->document.front() == '\0' &&
                        kind2->episode_ref == admitted.episode->episode_ref,
                    "X31: kind 2 inline at (s+1, 1), linked to (r+1, 1)");
            require(store.at(4, 0)->member_count == 2 && store.at(5, 0)->member_count == 1,
                    "X31: member root 2, slot root member_count 1");
            const auto &selected = o.resolution->resolution.selected_at_restart;
            require(o.resolution && selected.timer.main_remaining_ms == 600'000 &&
                        selected.timer.lifecycle == Life::Active &&
                        same_basis(o.resolution->resolution.basis,
                                   admitted.episode->input->input.original.basis),
                    "X31: rebuilt selected = freeze, rebuilt basis = input basis");
        });
    }
    void x32_second_resolve() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            expect_resolved(store, resolve_bound(store, admitted, store.spec().head, facts.config,
                                                 Choice::Freeze));
            const auto before = store.seal();
            const auto o = resolve_bound(store, admitted, store.spec().head, facts.config,
                                         Choice::Freeze, 5, 5);
            expect_refused(o, Step::k1_no_pending, before, store.seal(), "X32");
            require(o.review == core::RecoveryKeyedReviewRefusal::NoReviewPending,
                    "X32: NoReviewPending");
        });
    }
    void x33_denied_access() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            auto r = review_of(*admitted.episode, store.spec().head, facts.config, g_admitted,
                               s_admitted, held_pause(), Choice::Freeze);
            r.access = core::RecoveryReviewAccessRefusal::Denied;
            const auto before = store.seal();
            const auto o = store.resolve(request_of(r));
            expect_refused(o, Step::k1_access, before, store.seal(), "X33");
            require(o.review == core::RecoveryKeyedReviewRefusal::AccessDenied && !o.episode &&
                        !o.resolution,
                    "X33: AccessDenied, nothing from the record disclosed");
        });
    }
    void x34_frontier_absent_then_5000() {
        row([] {
            Store absent;
            require(!admit(absent).episode->input->input.delivery.last_proved_frontier,
                    "X34: input frontier absent");
            StoreSpec spec;
            spec.slot.frontier = 5'000;
            Store present(spec);
            const auto frontier =
                admit(present).episode->input->input.delivery.last_proved_frontier;
            require(frontier && frontier->ms == 5'000, "X34: input frontier 5,000");
        });
    }
    void x35_frontier_after_checkpoint() {
        row([] {
            StoreSpec spec;
            spec.slot.frontier = 9'000;
            Store store(spec);
            const auto before = store.seal();
            expect_blocked(store.restore({}), Step::p2, sd::KeyedW6::w6_6, before, store.seal(),
                           "X35");
        });
    }
    void x36_coverage_hold() {
        row([] {
            StoreSpec spec;
            spec.slot.coverage = std::tuple<quint8, quint8, qint64>{1, 2, 7'000};
            Store store(spec);
            require(admit(store).episode->input->input.delivery.declared_unavailable ==
                        core::RecoveryKeyedUnavailable::UnresolvedFrontier,
                    "X36: declared UnresolvedFrontier");
        });
    }
    void x37_frontier_after_closure_then_unavailable() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            auto held = store.spec().slot;
            held.mask = 0x10;
            held.frontier = 12'000;
            require(store.slot().document == slot_document(held),
                    "X37: a closure at restart 12,000 sets the slot frontier 12,000");
            expect_resolved(store, resolve_bound(store, admitted, store.spec().head, facts.config,
                                                 Choice::Freeze));
            // A later checkpoint at 16,000 (#836's live projection, simulated), then a restart
            // at 20,000 whose keyed outcome is unavailable.
            auto later = store.spec().slot;
            later.utc = 16'000;
            later.frontier = 12'000;
            store.set_slot(later);
            Facts unavailable;
            unavailable.checkpoint = 16'000;
            unavailable.restart = 20'000;
            unavailable.schedule_unavailable = core::RecoveryScheduleUnavailable::Coverage;
            admit(store, unavailable, {"S", "R2"});
            later.mask = 0x10;
            require(store.slot().document == slot_document(later),
                    "X37: then unavailable: the slot frontier stays 12,000");
        });
    }
    void x38_pending_cleared_input_keeps() {
        row([] {
            StoreSpec spec;
            spec.slot.pending = {900, 400, 200};
            spec.slot.notice = true;
            Store store(spec);
            const auto o = admit(store);
            auto held = spec.slot;
            held.mask = 0x10;
            held.pending = {};
            held.frontier = 12'000;
            require(store.slot().document == slot_document(held), "X38: live pending all absent");
            const auto &pause = o.episode->input->input.original.pause;
            require(pause.stream_offline_pending_ms == 900 &&
                        pause.client_disconnect_pending_ms == 400 &&
                        pause.stream_unknown_pending_ms == 200,
                    "X38: the episode input keeps 900/400/200");
        });
    }
    void x39_stream_absent_vs_unknown() {
        row([] {
            const auto base = base_slot();
            const auto unknown = sd::observe_keyed_slot_stream(
                base, core::PauseConfig{}, {"Q", core::StreamStatus::Unknown, "F"}, 0);
            SlotSpec expected;
            expected.stream = std::tuple<QByteArray, quint8, QByteArray>{"Q", 2, "F"};
            expected.notice = true;
            require(sd::encode_keyed_slot(base) == slot_document(SlotSpec{}) &&
                        sd::encode_keyed_slot(unknown) == slot_document(expected) &&
                        sd::encode_keyed_slot(base) != sd::encode_keyed_slot(unknown),
                    "X39: absent stream fact and admitted Unknown give different slot bytes; "
                    "Unknown sets the notice");
        });
    }
    void x40_store_without_slot() {
        row([] {
            // Main's v22 head trigger (subathon_clock_head_insert) admits no head without a
            // slot, so the slotless v22 store here has neither.
            s3::DisposableFile file;
            file.create_blank();
            {
                const auto witness =
                    s3::candidate(file, {0, detail::ClockPredecessor::blank, {}, {}});
                SqliteWriter migrator;
                require(migrator.open(file.path(), s3::profile(s3::blank_advance)) ==
                            StorageError::none,
                        "Migration writer opens the blank file");
                s3::expect_guarded_v22_advance(migrator, s3::compiled_successor(), witness);
            }
            const auto before = file.seal();
            auto out = std::make_shared<std::optional<Outcome>>();
            {
                SqliteWriter writer;
                require(writer.open(file.path()) == StorageError::none, "The writer opens");
                require(sd::KeyedRecoveryStore::restore(writer, {input_of({}), {"S", "R1"}},
                                                        [out](Outcome o) { out->emplace(o); }) ==
                            StorageError::none,
                        "The restore work is admitted");
                require(QTest::qWaitFor([out] { return out->has_value(); }, timeout_ms),
                        "The restore completes");
            }
            const auto o = **out;
            require(o.refused == Step::g3 && o.transaction != TransactionOutcome::committed,
                    "X40: restore refuses with G3");
            require(file.seal() == before, "X40: no slot staged; the file is unchanged");
        });
    }
    void x41_second_kind2() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            expect_resolved(store, resolve_bound(store, admitted, store.spec().head, facts.config,
                                                 Choice::Freeze));
            const auto kind2 = *store.at(4, 1);
            const auto before = store.seal();
            const auto result = attempt(store, [&](const SqliteWorkSession &s) {
                (void)s.execute({"INSERT INTO main.subathon_clock_evidence VALUES(9,1,2,?,?,?,?,?,"
                                 "0,NULL,NULL,?,NULL,NULL,NULL,NULL,2,1,NULL,1,?)",
                                 {kind2.installation, kind2.timer, kind2.lineage, kind2.base,
                                  kind2.configuration, kind2.episode_ref, kind2.document}});
            });
            require(result.error == WorkError::sql_failure &&
                        result.transaction == TransactionOutcome::rolled_back,
                    "X41: SQL error, known rollback");
            require(store.seal() == before, "X41: the file is unchanged");
        });
    }
    void x42_denied_access_on_x19_store() {
        row([] {
            Store store;
            make_x19(store);
            const auto before = store.seal();
            const auto o =
                store.resolve(synthetic_request(core::RecoveryReviewAccessRefusal::Denied));
            expect_refused(o, Step::k1_access, before, store.seal(), "X42");
            require(o.review == core::RecoveryKeyedReviewRefusal::AccessDenied && !o.episode,
                    "X42: AccessDenied; no V4 result disclosed");
        });
    }
    void x43_client_unknown_leaves_fact_absent() {
        row([] {
            const auto connected = sd::observe_keyed_slot_client(
                base_slot(), core::PauseConfig{}, "D", core::ClientConnectivity::Connected, "F", 0);
            require(connected.client && connected.client->connected,
                    "X43 setup: client connected 1");
            const auto unknown = sd::observe_keyed_slot_client(
                connected, core::PauseConfig{}, "D", core::ClientConnectivity::Unknown, "G", 0);
            require(!unknown.client && sd::encode_keyed_slot(unknown) == slot_document(SlotSpec{}),
                    "X43: an admitted client Unknown leaves the client fact absent");
        });
    }
    void x44_count_head_move_at_limits() {
        row([] {
            StoreSpec spec;
            spec.head = full_head(true);
            spec.slot.installation = filled(4096, 'i');
            spec.slot.timer = filled(4096, 'j');
            spec.slot.lineage = filled(4096, 'l');
            Store store(spec);
            require(sas1(spec.head).size() == 262'144, "X44 fixture: o's document is 262,144");
            Facts facts;
            const auto admitted = admit(store, facts);
            require(admitted.episode->record.preview.preview.count_elapsed.has_value(),
                    "X44 fixture: the record admits CountElapsed");
            const auto o =
                resolve_bound(store, admitted, spec.head, facts.config, Choice::CountElapsed);
            expect_resolved(store, o);
            const auto n = store.head_token();
            auto expected = spec.head;
            expected.basis = spec.head.token;
            expected.timer.main_remaining_ms = 596'000;
            const auto state = store.state(n);
            require(n != spec.head.token && state[2].toByteArray() == sas1(expected) &&
                        state[2].toByteArray().size() == 262'144 &&
                        state[6].toLongLong() == 596'000 && state[10].toLongLong() == 1024,
                    "X44: n's document is 262,144 bytes and holds o's balances");
            require(store.balances(n) == store.balances(spec.head.token),
                    "X44: n's 1,024 rows equal o's");
            const auto slot = store.slot();
            const auto root = store.at(5, 0);
            require(slot.base == n && slot.main == 596'000 && root->base == n &&
                        root->document ==
                            root_document("S", "X1", spec.head.token, n, {4, 4, 5, 5}),
                    "X44: head, slot base and root after = n; root before = o");
        });
    }
    void x45_n3_result_limit() {
        row([] {
            StoreSpec spec;
            spec.head = full_head(false);
            Store store(spec);
            require(sas1(spec.head).size() == 262'144, "X45 fixture: o's document is 262,144");
            Facts facts;
            const auto admitted = admit(store, facts);
            const auto before = store.seal();
            const auto o =
                resolve_bound(store, admitted, spec.head, facts.config, Choice::CountElapsed);
            expect_refused(o, Step::k4_limit, before, store.seal(), "X45");
            require(o.error == WorkError::result_limit && store.slot().pending_revision == 2,
                    "X45: result_limit before any write; Review hold kept");
        });
    }
    void x46_e1_hold_finished_at_restart() {
        row([] {
            Store store;
            Facts facts;
            facts.config = hard_end(11'000);
            const auto admitted = admit(store, facts);
            const auto n = store.head_token();
            const auto state = store.state(n);
            require(admitted.head_moved && n != "A" && state[4].toLongLong() == 2 &&
                        state[5].toLongLong() == 0 && state[6].toLongLong() == 600'000 &&
                        state[7].toLongLong() == 120'000 && state[8].toLongLong() == 0 &&
                        state[9].toLongLong() == 0 && store.slot().base == n,
                    "X46: admission moves the head to n (Finished, awaiting 0, o's Main, Grace, "
                    "debt); slot base n");
            auto o_n = store.spec().head;
            o_n.token = n;
            o_n.timer = finished(o_n.timer);
            const auto o = resolve_bound(store, admitted, o_n, facts.config, Choice::Freeze);
            expect_resolved(store, o);
            require(!o.head_moved && store.head_token() == n && store.at(4, 1)->kind == 2,
                    "X46: the resolution equals n and moves no head; kind 2 written");
        });
    }
    void x47_e2_hard_end_during_wait() {
        row([] {
            Store store;
            Facts facts;
            facts.config = hard_end(15'000);
            const auto admitted = admit(store, facts);
            require(!admitted.head_moved, "X47: the hold is o's Active timer");
            const auto &o_head = store.spec().head;
            const auto before = store.seal();
            const auto early = resolve_bound(store, admitted, o_head, facts.config, Choice::Freeze,
                                             g_admitted, s_admitted, 16'000);
            expect_refused(early, Step::core, before, store.seal(), "X47 before the wait write");
            require(early.review == core::RecoveryKeyedReviewRefusal::WaitObservationRequired,
                    "X47: WaitObservationRequired");
            auto wait = review_of(*admitted.episode, o_head, facts.config, g_admitted, s_admitted,
                                  held_pause(), Choice::Freeze, 16'000);
            const auto w = store.resume_wait(wait.snapshot);
            expect_committed(w, "X47 wait write");
            const auto n = store.head_token();
            const auto slot = store.slot();
            require(w.head_moved && n != "A" && store.state(n)[4].toLongLong() == 2 &&
                        slot.pending_revision == 2 && slot.pending_ordinal == 1 &&
                        slot.revision == 4 && slot.base == n &&
                        sd::decode_keyed_slot(slot.document)
                            ->pause.reasons.contains(core::PauseReason::RecoveryReview),
                    "X47: the wait write moves the head to n, keeping pair and mask");
            auto o_n = o_head;
            o_n.token = n;
            o_n.timer = finished(o_n.timer);
            expect_resolved(
                store,
                resolve_bound(store, admitted, o_n, facts.config, Choice::Freeze, 4, 4, 16'000), 4);
        });
    }
    void x48_hard_end_while_running() {
        row([] {
            Store store;
            Facts facts;
            facts.config = hard_end(15'000);
            const auto admitted = admit(store, facts);
            const auto &o_head = store.spec().head;
            const auto before = store.seal();
            const auto o = resolve_bound(store, admitted, o_head, facts.config, Choice::Freeze,
                                         g_admitted, s_admitted, 16'000);
            expect_refused(o, Step::core, before, store.seal(), "X48");
            require(o.review == core::RecoveryKeyedReviewRefusal::WaitObservationRequired &&
                        store.head_token() == "A" && store.slot().pending_revision == 2,
                    "X48: WaitObservationRequired; head o and the pending pair kept");
            auto finished_head = o_head;
            finished_head.timer = finished(o_head.timer);
            expect_stale(
                store,
                request_of(review_of(*admitted.episode, finished_head, facts.config, g_admitted,
                                     s_admitted, held_pause(), Choice::Freeze, 16'000)),
                "X48 Finished snapshot");
        });
    }
    void x49_e1_at_document_limit() {
        row([] {
            StoreSpec spec;
            spec.head = full_head(false);
            Store store(spec);
            Facts facts;
            facts.config = hard_end(11'000);
            for (int attempt = 0; attempt < 2; ++attempt) {
                const auto before = store.seal();
                const auto o = store.restore(facts);
                expect_refused(o, Step::k4_limit, before, store.seal(), "X49");
                require(o.error == WorkError::result_limit && !o.admitted &&
                            store.evidence_count() == 1,
                        "X49: result_limit before any write; no episode admitted");
            }
        });
    }
    void x50_e2_at_document_limit() {
        row([] {
            StoreSpec spec;
            spec.head = full_head(false);
            Store store(spec);
            Facts facts;
            facts.config = hard_end(15'000);
            const auto admitted = admit(store, facts);
            const auto wait = review_of(*admitted.episode, spec.head, facts.config, g_admitted,
                                        s_admitted, held_pause(), Choice::Freeze, 16'000);
            const auto before = store.seal();
            const auto w = store.resume_wait(wait.snapshot);
            expect_refused(w, Step::k4_limit, before, store.seal(), "X50 wait write");
            require(w.error == WorkError::result_limit && store.slot().pending_revision == 2,
                    "X50: result_limit; head o and the Review hold kept");
            const auto o = resolve_bound(store, admitted, spec.head, facts.config, Choice::Freeze,
                                         g_admitted, s_admitted, 16'000);
            require(o.review == core::RecoveryKeyedReviewRefusal::WaitObservationRequired &&
                        o.transaction != TransactionOutcome::committed,
                    "X50: the resolution gives WaitObservationRequired, no write");
        });
    }

    // ---- §16 obligations ----
    void m1_mask_bits() {
        row([] {
            for (int i = 0; i < 6; ++i) {
                SlotSpec spec;
                spec.mask = quint8(1u << i);
                const auto decoded = sd::decode_keyed_slot(slot_document(spec));
                require(decoded &&
                            decoded->pause.reasons == core::PauseReasons{core::PauseReason(i)},
                        QString("M1: mask bit %1 is PauseReason index %1").arg(i));
                require(sd::encode_keyed_slot(*decoded) == slot_document(spec),
                        QString("M1: bit %1 encodes back").arg(i));
            }
            for (const quint8 high : {quint8(0x40), quint8(0x80)}) {
                SlotSpec spec;
                spec.mask = high;
                require(!sd::decode_keyed_slot(slot_document(spec)), "M1: bits 6-7 do not decode");
            }
        });
    }
    void m4_lane_composition() {
        row([] {
            const core::PauseConfig config;
            const auto base = base_slot();
            const sd::KeyedSlotStreamFact offline{"Q", core::StreamStatus::Offline, "F"};
            const auto stream_first = sd::observe_keyed_slot_client(
                sd::observe_keyed_slot_stream(base, config, offline, 10'000), config, "D",
                core::ClientConnectivity::Disconnected, "G", 10'000);
            const auto client_first = sd::observe_keyed_slot_stream(
                sd::observe_keyed_slot_client(base, config, "D",
                                              core::ClientConnectivity::Disconnected, "G", 10'000),
                config, offline, 10'000);
            const auto combined = core::observe_pause_signals(
                base.pause, config, {10'000, core::StreamStatus::Offline, false});
            require(sd::encode_keyed_slot(stream_first) == sd::encode_keyed_slot(client_first) &&
                        stream_first.pause.reasons == combined.reasons &&
                        stream_first.pause.stream_offline_pending_ms ==
                            combined.stream_offline_pending_ms &&
                        stream_first.pause.client_disconnect_pending_ms ==
                            combined.client_disconnect_pending_ms,
                    "M4: both lanes compose on one PauseState in either order");
        });
    }
    void k1_access_unknown() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            auto r = review_of(*admitted.episode, store.spec().head, facts.config, g_admitted,
                               s_admitted, held_pause(), Choice::Freeze);
            r.access = core::RecoveryReviewAccessRefusal::Unknown;
            const auto before = store.seal();
            const auto o = store.resolve(request_of(r));
            expect_refused(o, Step::k1_access, before, store.seal(), "K1 AccessUnknown");
            require(o.review == core::RecoveryKeyedReviewRefusal::AccessUnknown,
                    "K1: AccessUnknown");
        });
    }
    void k1_v_step_under_allowed_access() {
        row([] {
            Store store;
            make_x19(store);
            auto request = synthetic_request(core::RecoveryReviewAccessRefusal::Denied);
            request.access = core::RecoveryKeyedReviewAuthorization{
                {request.command.command, request.snapshot.review.current.revision, "N", "U", "P2",
                 std::nullopt},
                request.command.expected_record};
            const auto before = store.seal();
            expect_refused(store.resolve(request), Step::v4, before, store.seal(),
                           "K1 (3): a §8 failure names the V-step");
        });
    }
    void k1_generation_at_limit() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            store.exec("UPDATE subathon_clock_checkpoint SET generation=?", {max_counter - 1});
            const auto before = store.seal();
            const auto o = resolve_bound(store, admitted, store.spec().head, facts.config,
                                         Choice::Freeze, max_counter - 1, s_admitted);
            expect_refused(o, Step::a1_limit, before, store.seal(), "K1 at g = max - 1");
            require(o.error == WorkError::resource_limit, "K1: resource_limit before any write");
        });
    }
    void k2_basis_differs() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            Hooks hooks;
            hooks.resolution = [](core::RecoveryKeyedReviewResolution &r) {
                r.resolution.basis.checkpoint_ref = "other";
            };
            const auto before = store.seal();
            expect_refused(resolve_bound(store, admitted, store.spec().head, facts.config,
                                         Choice::Freeze, g_admitted, s_admitted, 13'000, hooks),
                           Step::k2, before, store.seal(), "K2 basis");
        });
    }
    void k2_selected_differs() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            Hooks hooks;
            hooks.resolution = [](core::RecoveryKeyedReviewResolution &r) {
                r.resolution.selected_at_restart.timer.main_remaining_ms += 1;
            };
            const auto before = store.seal();
            expect_refused(resolve_bound(store, admitted, store.spec().head, facts.config,
                                         Choice::Freeze, g_admitted, s_admitted, 13'000, hooks),
                           Step::k2, before, store.seal(), "K2 selected_at_restart");
        });
    }
    void k4_h3_copied_balance_differs() {
        row([] {
            StoreSpec spec;
            spec.head = with_balances();
            Store store(spec);
            Facts facts;
            const auto admitted = admit(store, facts);
            Hooks hooks;
            hooks.after_balances = [](const SqliteWorkSession &s) {
                (void)s.execute({"UPDATE main.subathon_app_balances SET units=units+1 WHERE "
                                 "token<>X'41' AND target_ref=X'6d'",
                                 {}});
            };
            const auto before = store.seal();
            const auto o =
                resolve_bound(store, admitted, spec.head, facts.config, Choice::CountElapsed,
                              g_admitted, s_admitted, 13'000, hooks);
            expect_refused(o, Step::k4_h3, before, store.seal(), "K4 H3: one balance differs");
            require(o.transaction == TransactionOutcome::rolled_back, "K4 H3: known rollback");
        });
    }
    void k4_h3_state_row_missing() {
        row([] {
            StoreSpec spec;
            spec.head = with_balances();
            Store store(spec);
            Facts facts;
            const auto admitted = admit(store, facts);
            Hooks hooks;
            hooks.after_balances = [](const SqliteWorkSession &s) {
                (void)s.execute({"DELETE FROM main.subathon_app_balances WHERE token<>X'41'", {}});
                (void)s.execute({"DELETE FROM main.subathon_app_states WHERE token<>X'41'", {}});
            };
            const auto before = store.seal();
            const auto o =
                resolve_bound(store, admitted, spec.head, facts.config, Choice::CountElapsed,
                              g_admitted, s_admitted, 13'000, hooks);
            expect_refused(o, Step::k4_h3, before, store.seal(), "K4 H3: state row missing");
            require(o.transaction == TransactionOutcome::rolled_back, "K4 H3: known rollback");
        });
    }
    void k4_n1_contradictory() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            auto other = store.spec().head;
            other.debt = 5;
            store.exec("UPDATE subathon_app_states SET document=? WHERE token=X'41'",
                       {sas1(other)});
            const auto before = store.seal();
            const auto o = resolve_bound(store, admitted, store.spec().head, facts.config,
                                         Choice::CountElapsed);
            expect_refused(o, Step::k4_contradictory, before, store.seal(),
                           "K4 N1: contradictory document");
        });
    }
    void k4_n1_unknown_format() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            store.exec("UPDATE subathon_app_states SET format_ref=X'6f74686572' WHERE token=X'41'");
            const auto before = store.seal();
            const auto o = resolve_bound(store, admitted, store.spec().head, facts.config,
                                         Choice::CountElapsed);
            expect_refused(o, Step::k4_unsupported, before, store.seal(),
                           "K4 N1: unsupported format");
        });
    }
    void k4_n1_invalid_document() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            store.exec("UPDATE subathon_app_states SET document=X'5341533100000001' WHERE "
                       "token=X'41'");
            const auto before = store.seal();
            const auto o = resolve_bound(store, admitted, store.spec().head, facts.config,
                                         Choice::CountElapsed);
            expect_refused(o, Step::k4_invalid, before, store.seal(), "K4 N1: invalid document");
        });
    }
    void k5_timer_lifecycle() {
        row([] {
            k5_timer_row({Life::Active, core::CountdownPhase::Main, 600'000, 120'000, false},
                         {Life::Ready, core::CountdownPhase::Main, 600'000, 120'000, false},
                         Facts{}.config, "K5 lifecycle");
        });
    }
    void k5_timer_phase() {
        row([] {
            k5_timer_row({Life::Active, core::CountdownPhase::Grace, 0, 60'000, false},
                         {Life::Active, core::CountdownPhase::Main, 0, 60'000, false},
                         Facts{}.config, "K5 phase");
        });
    }
    void k5_timer_main() {
        row([] {
            k5_timer_row({Life::Active, core::CountdownPhase::Main, 600'000, 120'000, false},
                         {Life::Active, core::CountdownPhase::Main, 599'999, 120'000, false},
                         Facts{}.config, "K5 Main");
        });
    }
    void k5_timer_grace() {
        row([] {
            k5_timer_row({Life::Active, core::CountdownPhase::Main, 600'000, 120'000, false},
                         {Life::Active, core::CountdownPhase::Main, 600'000, 119'999, false},
                         Facts{}.config, "K5 Grace");
        });
    }
    void k5_timer_awaiting() {
        row([] {
            k5_timer_row(
                {Life::Active, core::CountdownPhase::Main, 0, 120'000, true},
                {Life::Active, core::CountdownPhase::Main, 0, 120'000, false},
                {core::TimerEndMode::Confirmation, 120'000, core::GraceReuse::Fresh, std::nullopt},
                "K5 awaiting_confirmation");
        });
    }
    void k5_debt() {
        row([] {
            StoreSpec spec;
            spec.head.debt = 5;
            Store store(spec);
            Facts facts;
            const auto admitted = admit(store, facts);
            auto bound = spec.head;
            bound.debt = 0;
            expect_stale(store,
                         request_of(review_of(*admitted.episode, bound, facts.config, g_admitted,
                                              s_admitted, held_pause(), Choice::Freeze)),
                         "K5 debt");
        });
    }
    void k5_pause() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            auto pause = held_pause();
            pause.reasons.insert(core::PauseReason::Manual);
            expect_stale(store,
                         request_of(review_of(*admitted.episode, store.spec().head, facts.config,
                                              g_admitted, s_admitted, pause, Choice::Freeze)),
                         "K5 pause");
        });
    }
    void k5_episode_ref() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            auto episode = *admitted.episode;
            episode.episode_ref = sha256("another episode");
            expect_stale(store,
                         request_of(review_of(episode, store.spec().head, facts.config, g_admitted,
                                              s_admitted, held_pause(), Choice::Freeze)),
                         "K5 episode_ref");
        });
    }
    void k5_revision() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            expect_stale(store,
                         request_of(review_of(*admitted.episode, store.spec().head, facts.config, 1,
                                              1, held_pause(), Choice::Freeze)),
                         "K5 revision (another cut)");
        });
    }
    void k5_config_bound() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            auto other = facts.config;
            other.grace_duration_ms = 120'001;
            expect_stale(
                store,
                request_of(review_of(*admitted.episode, store.spec().head, other, g_admitted,
                                     s_admitted, held_pause(), Choice::Freeze)),
                "K5 config with configuration_ref unchanged");
        });
    }
    void k5_config_after_configuration_change() {
        row([] {
            Store store;
            Facts facts;
            const auto admitted = admit(store, facts);
            store.exec("INSERT INTO subathon_retained_configurations(reference,document) "
                       "VALUES(X'4b32',X'6332')");
            HeadSpec next = store.spec().head;
            next.token = "B";
            next.configuration = "K2";
            follow_head_move(store, next, {"S", "F1"});
            auto caller = facts.config;
            caller.grace_duration_ms = 90'000;
            const auto o = resolve_bound(store, admitted, next, caller, Choice::Freeze, 4, 4);
            expect_resolved(store, o, 4);
            require(o.resolution->resolution.resolved.config.grace_duration_ms == 90'000,
                    "K5: committed on the caller's config; kind 2 records it");
        });
    }
    void k6_e1_form_check() {
        row([] {
            Store store;
            Facts facts;
            facts.config = hard_end(11'000);
            facts.timer.main_remaining_ms = 300'000;
            const auto before = store.seal();
            const auto o = store.restore(facts);
            expect_blocked(o, Step::k6, sd::KeyedW6::w6_6, before, store.seal(), "K6 E1 form");
            require(store.head_token() == "A" && store.evidence_count() == 1,
                    "K6 E1: no episode, head o, old closure kept");
        });
    }
    void k6_e2_form_check() {
        row([] {
            Store store;
            Facts facts;
            facts.config = hard_end(15'000);
            const auto admitted = admit(store, facts);
            auto other = store.spec().head;
            other.timer.main_remaining_ms = 300'000;
            const auto wait = review_of(*admitted.episode, other, facts.config, g_admitted,
                                        s_admitted, held_pause(), Choice::Freeze, 16'000);
            const auto before = store.seal();
            const auto w = store.resume_wait(wait.snapshot);
            expect_blocked(w, Step::k6, sd::KeyedW6::w6_6, before, store.seal(), "K6 E2 form");
            require(store.head_token() == "A" && store.slot().pending_revision == 2,
                    "K6 E2: head o, Review hold kept as stored");
        });
    }
};

QTEST_GUILESS_MAIN(Storage041Resolution)
#include "resolution_tests.moc"
