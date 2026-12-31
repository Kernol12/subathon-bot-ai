// SPDX-License-Identifier: GPL-3.0-or-later
// API-882 (#882) Half 1: a repeated payment reference within one exact ReceiptOrigin. One method
// per row of connector-intake-holds-v1.md §6 (R1-R16), PR #1155's examples table (E3, E8,
// E10-E13b, E17, E18), K1 and U2. "Hold r" is IntakeResult::hold == repeated_payment_reference.
// Every row compares the whole hold and registry tables (fixture.hpp hold0/key_receipt).
// Attempt and credit checks are relative to the state before the row's own action.
#include "fixture.hpp"

#include <subathon/server/sqlite_receipts.hpp>

using namespace api_882;

namespace {
const auto tx1 = pay("tx-1");
const Hold repeated{HR::repeated_payment_reference};

// State R1 for later rows: support A under kA, reference (ns, "tx-1"); the ordinary chain's
// final status for this item is committed (policy_tests.cpp:414). The R1 row itself compares
// the tables, so a later row reaches its own assertions first.
[[maybe_unused]] QByteArray r1(Holds &f) {
    const auto result = f.send(support("kA", "A", tx1));
    require(result.status == S::committed, "R1: A commits through the ordinary chain");
    require(!result.hold, "R1: A carries no hold");
    const auto a = f.receipt("A");
    require(!a.isEmpty(), "R1: A has its receipt");
    return a;
}
// State R2 for later rows: B under kB, same reference: held with hold r, its own receipt.
[[maybe_unused]] QByteArray r2(Holds &f, const QByteArray &a) {
    const auto result = f.send(support("kB", "B", tx1));
    require(result.status == S::held, "R2: B is held");
    require(result.hold == repeated, "R2: hold r repeated");
    const auto b = f.receipt("B");
    require(!b.isEmpty() && b != a, "R2: B has its own receipt ID");
    return b;
}
} // namespace

class Api882RepeatTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
#ifndef SUBATHON_OLD_STORE_CASES // The old-store program has the row below head 28.

    void r1_first_reference_registers() {
        check([] {
            Holds f;
            const auto a = r1(f);
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R1: the registry row names A");
            require(f.holds() == SqlRows{}, "R1: no hold row");
        });
    }

    // R2 (369.3, H3): own contribution, credit 0, A unchanged; B's evidence replay carries
    // hold r (H9).
    void r2_repeat_is_held() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto contributions_a = f.contributions(a);
            const auto attempts_a = f.attempts_of(a);
            const auto credit = f.credit();
            const auto b = r2(f, a);
            require(f.contributions(b) == 1, "R2: B has its own contribution");
            require(f.holds() == SqlRows{hold0("kB", b)}, "R2: one reason-0 hold row for B");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R2: the registry still names A");
            require(f.credit() == credit, "R2: no claim, applied effect or job for B");
            require(f.contributions(a) == contributions_a && f.attempts_of(a) == attempts_a,
                    "R2: A keeps its contribution and attempts");
            const auto replay = f.phase("kB", P::evidence, {}, {}, {}, f.selection());
            require(replay.result && replay.result->hold == repeated,
                    "R2: B's evidence replay carries hold r repeated");
        });
    }

    // E3 (369.3, H1): the reported provider label is metadata. The fixture's Item has no label
    // field, so B's other label travels in its normalized observation only.
    void e3_other_provider_label_is_held() {
        check([] {
            Holds f;
            const auto a = r1(f);
            auto b = support("kB", "B", tx1);
            b.normalized = "reported-provider:other-label";
            const auto result = f.send(b);
            require(result.status == S::held, "E3: B is held");
            require(result.hold == repeated, "E3: hold r repeated");
            require(f.holds() == SqlRows{hold0("kB", f.receipt("B"))}, "E3: one hold row for B");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "E3: the registry names A");
        });
    }

    // E8 (H1): the key is exact bytes; (ns′, "tx-1") and (ns, "TX-1") are other keys.
    void e8_near_miss_keys_are_not_held() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto d = f.send(support("kD", "D", pay("tx-1", ns2)));
            require(d.status == S::committed && !d.hold, "E8: D (ns′, tx-1) is not held");
            const auto e = f.send(support("kE", "E", pay("TX-1")));
            require(e.status == S::committed && !e.hold, "E8: E (ns, TX-1) is not held");
            require(f.holds() == SqlRows{}, "E8: no hold row");
            require(f.keys() == SqlRows{key_receipt("TX-1", f.receipt("E")), key_receipt("tx-1", a),
                                        key_receipt("tx-1", f.receipt("D"), ns2)},
                    "E8: one registry row per exact key");
        });
    }

    // E10 (l.508): under automatic catch-up the repeat is still held, and nothing is
    // dispatched for it.
    void e10_automatic_catch_up_still_holds() {
        check([] {
            Holds f(M::automatic);
            f.requested_ms = 5000;
            const auto first = support("kA", "A", tx1);
            f.arm_award(first, 5000);
            require(!f.send(first).hold, "E10: A carries no hold");
            const auto a = f.receipt("A");
            const auto credit = f.credit();
            const auto result = f.send(support("kB", "B", tx1));
            require(result.status == S::held, "E10: B is held");
            require(result.hold == repeated, "E10: hold r repeated");
            require(f.credit() == credit, "E10: nothing is dispatched for B");
            require(f.holds() == SqlRows{hold0("kB", f.receipt("B"))}, "E10: one hold row for B");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "E10: the registry names A");
        });
    }

    // E11 (H3): a third support receipt with the same reference is held like B.
    void e11_third_repeat_is_held() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto b = r2(f, a);
            const auto result = f.send(support("kC", "C", tx1));
            require(result.status == S::held, "E11: C is held");
            require(result.hold == repeated, "E11: hold r repeated");
            require(f.holds() == SqlRows{hold0("kB", b), hold0("kC", f.receipt("C"))},
                    "E11: one hold row each for B and C");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "E11: the registry names A");
        });
    }

    // E12 (l.510): in one catch-up page (policy_tests.cpp gap()), A at 12 registers the
    // reference (state R1); the creation-eligible member-slot item H at 13 with the same
    // reference is held like R2.
    void e12_history_item_is_held() {
        check([] {
            Holds f(M::review, false);
            auto request = open_catch_up(f);
            auto first = support("kA", "A", tx1);
            auto history = support("H", "H", tx1);
            history.position = "13";
            request.items = {first, history};
            require(f.send(request).status == S::committed, "Precondition: the page commits");
            const auto a = f.receipt("A");
            require(!a.isEmpty(), "E12: A has its receipt");
            const auto h = f.receipt("H");
            require(!h.isEmpty(), "E12: H has its own receipt");
            require(f.holds() == SqlRows{hold0("H", h)}, "E12: one hold row for H");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "E12: the registry names A");
            require(f.inspect("H").hold == repeated, "E12: Inspect of H carries hold r repeated");
        });
    }

    // R4 (H6, H9): B again under its own key with a new arrival replays its retained attempt.
    void r4_own_key_replay_keeps_hold() {
        check([] {
            Holds f;
            const auto b = r2(f, r1(f));
            const auto attempts = f.attempts_of(b);
            f.arrival = 9000;
            const auto result = f.send(support("kB", "B", tx1));
            require(result.status == S::exact_replay, "R4: exact_replay");
            require(result.hold == repeated, "R4: hold r repeated");
            require(f.attempts_of(b) == attempts, "R4: no new attempt");
            require(f.holds() == SqlRows{hold0("kB", b)}, "R4: still one hold row");
        });
    }

    // R4b (H2, H9): B's identity and facts under a new key: a retry attempt, exact_replay.
    void r4b_new_key_retry_keeps_one_hold() {
        check([] {
            Holds f;
            const auto b = r2(f, r1(f));
            const auto attempts = f.attempts_of(b);
            const auto result = f.send(support("kB2", "B", tx1));
            require(result.status == S::exact_replay, "R4b: exact_replay");
            require(result.hold == repeated, "R4b: hold r repeated");
            require(f.attempts_of(b) == attempts + 1, "R4b: one retry attempt added");
            require(f.holds() == SqlRows{hold0("kB", b)}, "R4b: still one hold row");
        });
    }

    // R5 (H2): A again, identical: own key replays without an attempt, a new key adds a retry.
    void r5_same_receipt_retry_unchanged() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto attempts = f.attempts_of(a);
            const auto own = f.send(support("kA", "A", tx1));
            require(own.status == S::exact_replay && !own.hold,
                    "R5: own key exact_replay, no hold");
            require(f.attempts_of(a) == attempts, "R5: own key adds no attempt");
            const auto other = f.send(support("kA2", "A", tx1));
            require(other.status == S::exact_replay && !other.hold,
                    "R5: new key exact_replay, no hold");
            require(f.attempts_of(a) == attempts + 1, "R5: new key adds a retry attempt");
            require(f.holds() == SqlRows{}, "R5: no hold row");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R5: the registry names A");
        });
    }

    // R6 (H2, :507-519): A with reference tx-2 conflicts on both keys; registry unchanged.
    void r6_same_receipt_conflict_unchanged() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto attempts = f.attempts_of(a);
            const auto own = f.send(support("kA", "A", pay("tx-2")));
            require(own.status == S::conflict && !own.hold, "R6: own key conflict, no hold");
            require(f.attempts_of(a) == attempts, "R6: own key adds no attempt");
            const auto other = f.send(support("kA3", "A", pay("tx-2")));
            require(other.status == S::conflict && !other.hold, "R6: new key conflict, no hold");
            require(f.attempts_of(a) == attempts + 1, "R6: new key adds a conflict attempt");
            require(f.holds() == SqlRows{}, "R6: no hold row");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R6: the registry is unchanged");
        });
    }

    // R7 (369.3, l.117): C in O′ (account B, its own primary lane) is not held and registers its
    // own key.
    void r7_other_origin_independent() {
        check([] {
            Holds f(M::review, false);
            auto policy = baseline();
            auto other = source.scope;
            other.account = "B";
            policy.members.append({other, "individual", "main", "overlap-b", true, "other"});
            require(f.activate(policy).status == S::committed,
                    "Precondition: primary lanes in O and O′ commit");
            const auto a = r1(f);
            auto c = support("kC", "C", tx1);
            const auto result = f.send(c, other);
            require(result.status == S::committed && !result.hold, "R7: C in O′ is not held");
            require(f.holds() == SqlRows{}, "R7: no hold row");
            require(f.keys() == SqlRows{key_receipt("tx-1", a),
                                        key_receipt("tx-1", f.receipt("C", "B"), ns, "B")},
                    "R7: O and O′ each register their own key");
        });
    }

    // R9 (H1): F without a reference is not held and registers nothing.
    void r9_no_reference_no_registry() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto result = f.send(support("kF", "F"));
            require(result.status == S::committed && !result.hold, "R9: F is not held");
            require(f.holds() == SqlRows{}, "R9: no hold row");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R9: only A's registry row");
        });
    }

    // R13 (882.1 Q1, l.129): a confirmation with the same reference takes the existing
    // confirmation path; its activity has no original, so pending_original (E13b's cite,
    // connector_intake_live.cpp:555-556).
    void r13_confirmation_not_held() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto result = f.send(confirmation("kX", "X", tx1));
            require(result.status == S::pending_original && !result.hold,
                    "R13: X waits for its original, not held");
            require(f.holds() == SqlRows{}, "R13: no hold row");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R13: the registry is unchanged");
        });
    }

    // E13b (882.1 Q1): a confirmation registers nothing, so a later support A is as R1.
    void e13b_confirmation_first_registers_nothing() {
        check([] {
            Holds f;
            const auto x = f.send(confirmation("kX", "X", tx1));
            require(x.status == S::pending_original && !x.hold, "E13b: X -> pending_original");
            require(f.keys() == SqlRows{}, "E13b: X adds no registry row");
            (void)r1(f);
        });
    }

    // R14 (l.131-137): B's receipt phase vetoed before COMMIT changes no table; a retry is R2.
    void r14_vetoed_repeat_leaves_nothing() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto before = f.counts();
            (void)f.phase(
                "kB", P::receipt, support("kB", "B", tx1), {}, [] { return false; }, f.selection());
            require(f.counts() == before, "R14: the veto leaves every counted table unchanged");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R14: the registry is unchanged");
            require(f.receipt("B").isEmpty(), "R14: no receipt for B");
            (void)r2(f, a);
        });
    }

    // R15 (H3, H9, l.216-225): an authorized reviewer accepts B: the preview shows
    // review_pending, and the ordinary accept applies against B's retained plan (the accept
    // flow of phase_tests.cpp:178-194).
    void r15_review_accepts_held_receipt() {
        check([] {
            Holds f;
            (void)r2(f, r1(f));
            const auto projected = f.inspect("kB");
            require(projected.projection.has_value(), "R15: Inspect selects B's contribution");
            ReviewEntryIntent intent;
            intent.selector = {projected.projection->contribution, projected.projection->original};
            intent.milestones = std::vector<MilestoneAcceptanceChoice>{};
            const std::vector entries{intent};
            const auto claims = f.count("subathon_app_claims");
            f.store.db.reopen(review_profile);
            auto review = f.store.service();
            const auto preview = f.store.preview(review, entries);
            require(preview.size() == 1 && preview.front().facts &&
                        preview.front().facts->may_decide &&
                        preview.front().facts->blockers.empty(),
                    "R15: the preview may decide B's pending review; no application blocker");
            const auto accepted =
                f.store.execute(review, f.store.bind("accept-b", entries, preview));
            const auto &reply = f.store.reply(accepted);
            require(!reply.stop && reply.rows.size() == 1 && reply.rows.front().outcome &&
                        reply.rows.front().outcome->status == ReviewStatus::applied,
                    "R15: the ordinary accept applies B");
            require(f.count("subathon_app_claims") == claims + 1,
                    "R15: one claim, against B's retained plan");
        });
    }

    // R16 (H3, contribution_evidence.hpp:96): A carries verified activity V; B with the same V
    // links under the activity rule: held with hold r, no contribution of its own, credit 0.
    void r16_shared_activity_links_and_holds() {
        check([] {
            Holds f;
            auto first = item("kA", "12");
            first.identifier = "A";
            first.facts.payment_reference = tx1;
            require(!f.send(first).hold, "R16: A carries no hold");
            const auto a = f.receipt("A");
            auto second = first;
            second.key = "kB";
            second.identifier = "B";
            const auto credit = f.credit();
            const auto result = f.send(second);
            require(result.status == S::held, "R16: B is held");
            require(result.hold == repeated, "R16: hold r repeated");
            const auto b = f.receipt("B");
            require(!b.isEmpty() && f.contributions(b) == 0,
                    "R16: B has its receipt and no contribution of its own");
            require(f.holds() == SqlRows{hold0("kB", b)}, "R16: one hold row for B");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "R16: the registry names A");
            require(f.credit() == credit, "R16: credit 0");
        });
    }

    // E17 (R882C-36 (b)): audit-only S registers nothing, so A with its reference is as R1.
    void e17_audit_only_first_registers_nothing() {
        check([] {
            Holds f;
            const auto s = f.send(audit_support("kS", "S", pay("tx-7")));
            require(s.status == S::held && !s.hold, "E17: S is held audit-only, without hold r");
            require(f.holds() == SqlRows{}, "E17: S writes no hold row");
            require(f.keys() == SqlRows{}, "E17: S writes no registry row");
            const auto a = f.send(support("kA", "A", pay("tx-7")));
            require(a.status == S::committed && !a.hold, "E17: A is not held");
            require(f.keys() == SqlRows{key_receipt("tx-7", f.receipt("A"))},
                    "E17: the registry names A");
        });
    }

    // E18 (H3, H9): audit-only S after A is never held for the repeat.
    void e18_audit_only_repeat_not_held() {
        check([] {
            Holds f;
            const auto a = r1(f);
            const auto s = f.send(audit_support("kS", "S", tx1));
            require(s.status == S::held && !s.hold, "E18: S is held audit-only, without hold r");
            require(f.holds() == SqlRows{}, "E18: no hold row");
            require(f.keys() == SqlRows{key_receipt("tx-1", a)}, "E18: the registry is unchanged");
        });
    }

    // K1 (§2, H2): a fresh recovery::admit, audit_only with kind confirmation, creates its
    // receipt and registers nothing; a later support A, same reference, is not held.
    void k1_recovery_confirmation_registers_nothing() {
        check([] {
            Holds f;
            const auto x = managed(f, "kX", "X", Adm::audit_only, Kind::confirmation, tx1);
            require(admit(f, x, Entry::recovery).first.status == MS::committed,
                    "K1: the recovery admission commits");
            require(!storage_receipt(f, "X").isEmpty(), "K1: X's receipt is created");
            require(f.keys() == SqlRows{}, "K1: no registry row");
            const auto a =
                managed(f, "kA", "A", Adm::creation_eligible_verified_support, Kind::support, tx1);
            require(admit(f, a, Entry::managed).first.status == MS::committed, "K1: A commits");
            require(f.holds() == SqlRows{}, "K1: A is not held");
            require(f.keys() == SqlRows{key_receipt("tx-1", storage_receipt(f, "A"))},
                    "K1: the registry names A");
        });
    }

    // U2 (H10, 882.2 point 1): a support receipt P that predates the registry, ref
    // (ns, "tx-5"), is never registered: a new support A with the same reference is not held
    // and registers it; B then is held. Author reading: P is written through the receipt
    // repository, not the intake writer, as U1 writes its receipts, so it has no registry row.
    void u2_pre_upgrade_receipt_not_registered() {
        check([] {
            Holds f;
            const core::ReceiptFacts facts{
                "support", 1, 45, {}, {}, core::ReceiptMoney{"4.2", "CHF"}, pay("tx-5"), {}};
            const core::ReceiptArrival arrival{50, "connection", "cfg", "arrival-L"};
            storage::finance::normal(qt_test_support::run_work(
                f.store.db.writer(),
                [&](auto ctx) {
                    SqliteReceiptRepository repo(ctx);
                    auto unit = repo.begin();
                    const auto p = unit->create(identity("P"), facts, arrival);
                    unit->append_attempt(p, {arrival, facts, core::ReceiptDisposition::created});
                    unit->commit();
                    return 1;
                },
                10000));
            require(!f.receipt("P").isEmpty(), "Given: P is a receipt without intake");
            const auto a = f.send(support("kA", "A", pay("tx-5")));
            require(a.status == S::committed && !a.hold, "U2: A is not held");
            require(f.keys() == SqlRows{key_receipt("tx-5", f.receipt("A"))},
                    "U2: the registry names A");
            const auto b = f.send(support("kB", "B", pay("tx-5")));
            require(b.status == S::held && b.hold == repeated, "U2: B is held with hold r");
        });
    }

#else
    // B2 (CD-4, 882.15 point 5): below head 28 the moved policy row's primary
    // (api_006 policy_tests.cpp:408-413), a creation-eligible support with a payment reference,
    // is `unavailable` with no write. Control: the same support without a reference commits as
    // today (DV = A: every other input works as today).
    void b2_below_head_reference_is_unavailable() {
        check([] {
            Holds f(Holds::Below{}, M::review, false);
            auto policy = baseline();
            auto mirror = source.scope;
            mirror.account = "B";
            policy.members.append({mirror, "individual", "main", "overlap", false, "mirror"});
            require(f.activate(policy).status == S::committed, "Given: the policy row's lanes");
            const auto before = f.counts();
            const auto credit = f.credit();
            require(before.holds == -1 && before.keys == -1, "Given: below 28, no v28 tables");
            auto primary = item("primary", "11");
            primary.identifier = QByteArray::fromHex("410062");
            primary.activity.reset();
            primary.disjointness_proof = "proved-partition";
            primary.facts.actor_display_name = "Same name";
            primary.facts.payment_reference = core::ReceiptLinkReference{"payments", "p"};
            const auto result = f.send(primary);
            require(result.status == S::unavailable && !result.hold, "B2: unavailable, no hold");
            require(f.counts() == before && f.credit() == credit, "B2: no write");
            auto plain = primary;
            plain.key = "plain";
            plain.identifier = QByteArray::fromHex("410063");
            plain.facts.payment_reference.reset();
            require(f.send(plain).status == S::committed,
                    "B2 control: without a reference it commits as today");
        });
    }
#endif
};

QTEST_GUILESS_MAIN(Api882RepeatTests)
#include "repeat_tests.moc"
