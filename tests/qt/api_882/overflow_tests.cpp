// SPDX-License-Identifier: GPL-3.0-or-later
// API-882 (#882) Half 2: amount overflow holds. One method per row of
// connector-intake-holds-v1.md §6 (O1-O15c, C1-C4) and PR #1155's examples (E9, E13,
// E14a-E14i). "Hold o" is IntakeResult::hold == numeric_overflow. Hold rows are compared whole
// (fixture.hpp hold1: length, the first min(length, 512) bytes and SHA-256 of every byte, H5).
// An Item's overflow row carries the fixture capture's arrival {8000, connection, cfg,
// arrival-L} (H4: inputs.capture(item).arrival), which overflow() uses by default.
#include "fixture.hpp"

using namespace api_882;

namespace {
const Hold overflowed{HR::numeric_overflow};
const Hold repeated{HR::repeated_payment_reference};

// State O1: G under K, 600-byte token, ref (ns, "tx-9"), held with hold o.
[[maybe_unused]] intake::AmountOverflow o1(Holds &f) {
    const auto g = overflow("K", "G", T);
    const auto result = f.send(g);
    require(result.status == S::held, "O1: G is held");
    require(result.hold == overflowed, "O1: hold o numeric_overflow");
    return g;
}
[[maybe_unused]] intake::Item with_money(intake::Item item, const QByteArray &amount) {
    item.facts.money = core::ReceiptMoney{amount.toStdString(), "CHF"};
    return item;
}
} // namespace

class Api882OverflowTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
#ifndef SUBATHON_OLD_STORE_CASES // The old-store program has the row below head 28.

    // O1 (l.150, H5): one reason-1 row, the registry names the hold, no receipt, credit 0.
    void o1_overflow_is_held() {
        check([] {
            Holds f;
            const auto credit = f.credit();
            const auto g = o1(f);
            require(f.holds() == SqlRows{hold1(g)}, "O1: one reason-1 row, length 600, head 512");
            require(f.keys() == SqlRows{key_hold("tx-9", "K")}, "O1: the registry names G's hold");
            require(f.receipt("G").isEmpty(), "O1: no receipt");
            require(f.credit() == credit, "O1: credit 0");
        });
    }

    // O2 (exact-decimal-v1 l.61-63): a 300-digit Item amount is held whole.
    void o2_item_300_digits_is_held() {
        check([] {
            Holds f;
            const auto result = f.send(support("K2", "G2", {}, one_zeros(299)));
            require(result.status == S::held && result.hold == overflowed,
                    "O2: the Item is held with hold o");
            require(f.holds() == SqlRows{hold1(overflow("K2", "G2", one_zeros(299), {}))},
                    "O2: one row, head = the whole 300-byte token");
            require(f.receipt("G2").isEmpty(), "O2: no receipt");
        });
    }

    // O3 (exact-decimal-v1 l.61-63): exponent 257 overflows.
    void o3_item_exponent_is_held() {
        check([] {
            Holds f;
            const auto result = f.send(support("K3", "G3", {}, "1e257"));
            require(result.status == S::held && result.hold == overflowed,
                    "O3: the Item is held with hold o");
            require(f.holds() == SqlRows{hold1(overflow("K3", "G3", "1e257", {}))},
                    "O3: one row for 1e257");
        });
    }

    // O4 (H6): G again with a new arrival replays and keeps the first arrival.
    void o4_new_arrival_replays() {
        check([] {
            Holds f;
            const auto g = o1(f);
            auto again = g;
            again.arrival.server_timestamp_utc_ms = 9000;
            const auto result = f.send(again);
            require(result.status == S::exact_replay && result.hold == overflowed,
                    "O4: exact_replay with hold o");
            require(f.holds() == SqlRows{hold1(g)}, "O4: one row with the first arrival");
        });
    }

    // O5 (H6): G with another overflowing amount conflicts.
    void o5_other_amount_conflicts() {
        check([] {
            Holds f;
            const auto g = o1(f);
            const auto before = f.counts();
            require(f.send(overflow("K", "G", one_zeros(600))).status == S::conflict,
                    "O5: conflict");
            require(f.counts() == before && f.holds() == SqlRows{hold1(g)}, "O5: no write");
        });
    }

    // O6 (H6, order A.3): a live Item with G's identity at free key J conflicts, not through
    // the cut.
    void o6_item_with_held_identity_conflicts() {
        check([] {
            Holds f;
            (void)o1(f);
            const auto before = f.counts();
            const auto credit = f.credit();
            require(f.send(support("J", "G", {}, "4.2")).status == S::conflict,
                    "O6: conflict, not baseline_only");
            require(f.counts() == before && f.credit() == credit,
                    "O6: no receipt, credit or hold change");
        });
    }

    // O7 (882.1 Q2, H3): H with G's registered reference is held with hold r.
    void o7_reference_of_overflow_holds_support() {
        check([] {
            Holds f;
            const auto g = o1(f);
            const auto result = f.send(support("kH", "H", pay("tx-9"), "4.2"));
            require(result.status == S::held && result.hold == repeated,
                    "O7: H is held with hold r");
            require(f.holds() == SqlRows{hold1(g), hold0("kH", f.receipt("H"))},
                    "O7: G's row and H's reason-0 row");
            require(f.keys() == SqlRows{key_hold("tx-9", "K")}, "O7: the registry is unchanged");
        });
    }

    // O8 (H7): a 262144-byte token is held with a 512-byte head.
    void o8_largest_token_is_held() {
        check([] {
            Holds f;
            const auto g = overflow("K8", "G8", one_zeros(262143), {});
            const auto result = f.send(g);
            require(result.status == S::held && result.hold == overflowed, "O8: held with hold o");
            require(f.holds() == SqlRows{hold1(g)}, "O8: length 262144, head 512");
        });
    }

    // O9b (H4 step 2): the malformed 600-byte token is invalid_input on both inputs.
    void o9b_malformed_long_token_is_invalid() {
        check([] {
            Holds f;
            const auto before = f.counts();
            require(f.send(overflow("K9", "G9", malformed600())).status == S::invalid_input,
                    "O9b: AmountOverflow -> invalid_input");
            require(f.send(support("K9i", "G9i", {}, malformed600())).status == S::invalid_input,
                    "O9b: Item -> invalid_input");
            require(f.counts() == before, "O9b: no row, no receipt");
        });
    }

    // O10 (l.319, H8): a parseable amount without a rate is no overflow.
    void o10_missing_rate_is_not_overflow() {
        check([] {
            Holds f;
            f.missing_rate = true;
            require(!f.send(support("K10", "G10")).hold, "O10: no hold");
            require(f.holds() == SqlRows{}, "O10: no hold row");
            const auto rows = f.store.db.rows(
                "SELECT missing_rate FROM main.subathon_contributions WHERE original_receipt_id=?",
                {f.receipt("G10")});
            require(rows.size() == 1 && rows.front().front().toBool(),
                    "O10: the contribution is missing_rate");
        });
    }

    // O11 (H5), author reading: AmountOverflow has no before_commit route, so the veto runs on
    // the overflowing Item's receipt phase (fixture phase()); the retry is held as O1.
    void o11_vetoed_overflow_leaves_nothing() {
        check([] {
            Holds f;
            const auto input = support("K", "G", pay("tx-9"), T);
            const auto before = f.counts();
            (void)f.phase("K", P::receipt, input, {}, [] { return false; }, f.selection());
            require(f.counts() == before, "O11: the veto leaves no row");
            const auto result = f.send(input);
            require(result.status == S::held && result.hold == overflowed,
                    "O11: the retry is held with hold o");
            require(f.holds() == SqlRows{hold1(overflow("K", "G", T))}, "O11: one row after retry");
        });
    }

    // O12 (order A.1, CD-6): G's identity outside the selection's scope (origin account B on
    // O's lane) is conflict, the intake surface's wrong_scope, with no write.
    void o12_outside_scope_conflicts() {
        check([] {
            Holds f;
            auto g = overflow("K12", "G12", T);
            g.identity = identity("G12", "B");
            const auto before = f.counts();
            require(f.send(g).status == S::conflict, "O12: outside the scope -> conflict");
            require(f.counts() == before, "O12: no write");
        });
    }

    // O12 twin (882.10): the same AmountOverflow with the identity inside the scope, on the
    // same starting state, is held as O1, so the conflict above is the scope check's.
    void o12_twin_inside_scope_is_held() {
        check([] {
            Holds f;
            const auto g = overflow("K12", "G12", T);
            const auto result = f.send(g);
            require(result.status == S::held && result.hold == Hold{HR::numeric_overflow},
                    "O12 twin: inside the scope -> held with hold o");
            require(f.holds() == SqlRows{hold1(g)}, "O12 twin: one reason-1 row");
        });
    }

    // O12 (order A.1): no lane at the head's policy revision is stale with no write.
    void o12_no_lane_is_stale() {
        check([] {
            Holds f;
            const auto other = copy_source(f, "other");
            const auto before = f.counts();
            require(f.send(overflow("K12", "G12", T), other).status == S::stale,
                    "O12: no lane -> stale");
            require(f.counts() == before, "O12: no write");
        });
    }

    // O15 (H4 step 5): an overflowing Item with A's identity: kZ adds a conflict attempt, kA
    // conflicts without one; no hold row.
    void o15_overflow_of_received_identity_conflicts() {
        check([] {
            Holds f;
            (void)f.send(support("kA", "A"));
            const auto a = f.receipt("A");
            const auto attempts = f.attempts_of(a);
            const auto other = f.send(support("kZ", "A", {}, T));
            require(other.status == S::conflict && !other.hold, "O15: kZ -> conflict");
            require(f.attempts_of(a) == attempts + 1, "O15: kZ adds a conflict attempt");
            const auto own = f.send(support("kA", "A", {}, T));
            require(own.status == S::conflict && !own.hold, "O15: kA -> conflict");
            require(f.attempts_of(a) == attempts + 1, "O15: kA adds no attempt");
            require(f.holds() == SqlRows{}, "O15: no hold row");
        });
    }

    // O15b (H4 step 5): an AmountOverflow with A's identity conflicts, no write.
    void o15b_amount_overflow_of_received_identity_conflicts() {
        check([] {
            Holds f;
            (void)f.send(support("kA", "A"));
            const auto before = f.counts();
            require(f.send(overflow("kG", "A", T)).status == S::conflict, "O15b: conflict");
            require(f.counts() == before, "O15b: no write");
        });
    }

    // O15c (order A.2b): the kZ conflict attempt replays on identical re-delivery.
    void o15c_conflict_attempt_replays() {
        check([] {
            Holds f;
            (void)f.send(support("kA", "A"));
            const auto a = f.receipt("A");
            (void)f.send(support("kZ", "A", {}, T));
            const auto before = f.counts();
            const auto attempts = f.attempts_of(a);
            const auto result = f.send(support("kZ", "A", {}, T));
            require(result.status == S::exact_replay && !result.hold, "O15c: exact_replay");
            require(f.attempts_of(a) == attempts && f.counts() == before,
                    "O15c: no new attempt, hold or registry change");
            require(f.holds() == SqlRows{}, "O15c: no hold row");
        });
    }

    // C1 (H7, 882.1 Q6): 256 overflow rows in the stream: another is quarantine_full.
    void c1_stream_cap() {
        check([] {
            Holds f;
            seed_overflows(f, source.scope, 256, "C1: the hold table exists for 256 rows");
            const auto before = f.counts();
            require(f.send(overflow("K", "G", T)).status == S::quarantine_full,
                    "C1: quarantine_full");
            require(f.counts() == before, "C1: no write");
        });
    }

    // C2 (H7): 1024 rows in the installation, none in this stream: quarantine_full.
    void c2_installation_cap() {
        check([] {
            Holds f;
            for (const auto *stream : {"s0", "s1", "s2", "s3"})
                seed_overflows(f, copy_source(f, stream), 256,
                               "C2: the hold table exists for 1024 rows");
            const auto before = f.counts();
            require(f.send(overflow("K", "G", T)).status == S::quarantine_full,
                    "C2: quarantine_full");
            require(f.counts() == before, "C2: no write");
        });
    }

    // C3 (H7, H4 step 1): a 262145-byte token is limit_exceeded.
    void c3_raw_amount_cap() {
        check([] {
            Holds f;
            const auto before = f.counts();
            require(f.send(overflow("K", "G", one_zeros(262144))).status == S::limit_exceeded,
                    "C3: limit_exceeded");
            require(f.counts() == before, "C3: no write");
        });
    }

    // C4 (H5): 512 and 513 bytes are both held; the head is all 512, then 512 of 513.
    void c4_head_bound() {
        check([] {
            Holds f;
            const auto g1 = overflow("K1", "G1", one_zeros(511), {});
            const auto g2 = overflow("K2", "G2", one_zeros(512), {});
            require(f.send(g1).status == S::held, "C4: the 512-byte token is held");
            require(f.send(g2).status == S::held, "C4: the 513-byte token is held");
            require(f.holds() == SqlRows{hold1(g1), hold1(g2)}, "C4: heads 512 and 512 of 513");
        });
    }

    // E9 (H4 steps 2-3): "1.2.3" (5 bytes) is no overflow: today's receipt, no hold row.
    void e9_short_malformed_amount_unchanged() {
        check([] {
            Holds f;
            require(!f.send(support("K9", "G9", {}, "1.2.3")).hold, "E9: no hold");
            require(!f.receipt("G9").isEmpty(), "E9: today's receipt");
            require(f.holds() == SqlRows{}, "E9: no hold row");
        });
    }

    // E13 (H6): G's identity under a second key conflicts, no write.
    void e13_held_identity_other_key_conflicts() {
        check([] {
            Holds f;
            (void)o1(f);
            const auto before = f.counts();
            require(f.send(overflow("k2", "G", T)).status == S::conflict, "E13: k2 -> conflict");
            require(f.counts() == before, "E13: no write");
        });
    }

    // E14a (order A.4): a confirmation before the cut carrying T is baseline_only, no write.
    void e14a_confirmation_before_cut() {
        check([] {
            Holds f;
            auto input = with_money(confirmation("k14a", "X", pay("tx-8")), T);
            input.position = "9";
            const auto before = f.counts();
            require(f.send(input).status == S::baseline_only, "E14a: baseline_only");
            require(f.counts() == before, "E14a: nothing written");
        });
    }

    // E14b: a confirmation with verified V: pending_original without its original, linked with
    // it; a receipt each, no registry or hold row (H2).
    void e14b_confirmation_with_activity() {
        check([] {
            Holds f;
            const auto x = f.send(with_money(confirmation("k14b", "X", pay("tx-8")), T));
            require(x.status == S::pending_original && !x.hold, "E14b: pending_original");
            auto original = item("kO", "12");
            original.identifier = "O";
            original.activity->identity.opaque_id = "V2";
            original.evidence = core::PaymentEvidence::unconfirmed;
            (void)f.send(original);
            auto linked = with_money(confirmation("k14b2", "Y", pay("tx-8")), T);
            linked.activity = original.activity;
            const auto y = f.send(linked);
            require(y.status == S::linked && !y.hold, "E14b: linked to its original");
            require(!f.receipt("X").isEmpty() && !f.receipt("Y").isEmpty(),
                    "E14b: each confirmation has its receipt");
            require(f.keys() == SqlRows{} && f.holds() == SqlRows{},
                    "E14b: no registry or hold row");
        });
    }

    // E14c: a confirmation without activity is held audit-only: a receipt, no registry row.
    void e14c_confirmation_without_activity() {
        check([] {
            Holds f;
            auto input = with_money(confirmation("k14c", "X", pay("tx-8")), T);
            input.activity.reset();
            const auto result = f.send(input);
            require(result.status == S::held && !result.hold, "E14c: held without hold r");
            require(!f.receipt("X").isEmpty(), "E14c: a receipt");
            require(f.keys() == SqlRows{} && f.holds() == SqlRows{},
                    "E14c: no registry or hold row");
        });
    }

    // E14d: an aggregate Item on its lane after the cut: baseline_only (no earlier total), no
    // delta, a receipt, no registry or hold row.
    void e14d_aggregate_lane_total() {
        check([] {
            Holds f(M::review, false);
            activate_with(f, Lane::aggregate);
            auto total = with_money(item("k14d", "11"), T);
            total.activity.reset();
            total.award_class = "aggregate";
            total.aggregate_metric = "qualified-cumulative-support";
            total.facts.payment_reference = pay("tx-8");
            const auto result = f.send(total, account_b());
            require(result.status == S::baseline_only && !result.aggregate_delta && !result.hold,
                    "E14d: baseline_only, no delta");
            require(!f.receipt("k14d", "B").isEmpty(), "E14d: a receipt");
            require(f.keys() == SqlRows{} && f.holds() == SqlRows{},
                    "E14d: no registry or hold row");
        });
    }

    // E14e: an aggregate Item on a non-aggregate lane is held, nothing written.
    void e14e_aggregate_on_individual_lane() {
        check([] {
            Holds f;
            auto total = with_money(item("k14e", "12"), T);
            total.award_class = "aggregate";
            const auto before = f.counts();
            const auto result = f.send(total);
            require(result.status == S::held && !result.hold, "E14e: held without hold r");
            require(f.counts() == before, "E14e: nothing written");
        });
    }

    // E14f: an aggregate history Item is held audit-only: a receipt, no registry or hold row.
    // Author reading: its `held` is the receipt unit's return (:504-515), which the page route
    // does not report; the row checks the writes and Inspect's empty hold (H9).
    void e14f_aggregate_history_item() {
        check([] {
            Holds f(M::review, false);
            auto request = open_catch_up(f);
            auto total = with_money(item("H", "12"), T);
            total.award_class = "aggregate";
            total.facts.payment_reference = pay("tx-8");
            request.items = {total};
            require(f.send(request).status == S::committed, "Precondition: the page commits");
            require(!f.inspect("H").hold, "E14f: Inspect of H carries no hold");
            require(!f.receipt("H").isEmpty(), "E14f: a receipt");
            require(f.keys() == SqlRows{} && f.holds() == SqlRows{},
                    "E14f: no registry or hold row");
        });
    }

    // E14g: individual support with T on a non-primary lane is held audit-only.
    void e14g_mirror_lane_support() {
        check([] {
            Holds f(M::review, false);
            activate_with(f, Lane::mirror);
            const auto result = f.send(support("k14g", "M", pay("tx-8"), T), account_b());
            require(result.status == S::held && !result.hold, "E14g: held without hold r");
            require(!f.receipt("M", "B").isEmpty(), "E14g: a receipt");
            require(f.keys() == SqlRows{} && f.holds() == SqlRows{},
                    "E14g: no registry or hold row");
        });
    }

    // E14h: a non-individual, non-aggregate award class: before the cut as E14a; after it
    // held audit-only.
    void e14h_other_award_class() {
        check([] {
            Holds f;
            auto before_cut = support("k14h", "N1", pay("tx-8"), T);
            before_cut.award_class = "community";
            before_cut.position = "9";
            const auto before = f.counts();
            require(f.send(before_cut).status == S::baseline_only, "E14h: before C baseline_only");
            require(f.counts() == before, "E14h: nothing written before C");
            auto after_cut = before_cut;
            after_cut.key = "k14h2";
            after_cut.identifier = "N2";
            after_cut.position = "12";
            const auto result = f.send(after_cut);
            require(result.status == S::held && !result.hold, "E14h: after C held without hold r");
            require(!f.receipt("N2").isEmpty(), "E14h: a receipt after C");
            require(f.keys() == SqlRows{} && f.holds() == SqlRows{},
                    "E14h: no registry or hold row");
        });
    }

    // E14i: lane and award class disagree: held, nothing written, on both lanes.
    void e14i_lane_class_mismatch() {
        check([] {
            Holds f(M::review, false);
            activate_with(f, Lane::aggregate);
            auto community = with_money(item("k14i", "11"), T);
            community.award_class = "community";
            const auto before = f.counts();
            const auto on_aggregate = f.send(community, account_b());
            require(on_aggregate.status == S::held && !on_aggregate.hold,
                    "E14i: other class on the aggregate lane held");
            auto total = with_money(item("k14i2", "12"), T);
            total.award_class = "aggregate";
            const auto on_primary = f.send(total);
            require(on_primary.status == S::held && !on_primary.hold,
                    "E14i: aggregate on the primary lane held");
            require(f.counts() == before, "E14i: nothing written");
        });
    }

#else
    // B3 (CD-4): below head 28 an `AmountOverflow` (O1's G) and an overflowing creation-eligible
    // `Item` (the same 600-byte amount) on the primary lane are `unavailable` with no write.
    void b3_below_head_overflow_is_unavailable() {
        check([] {
            Holds f(Holds::Below{}, M::review, true);
            const auto before = f.counts();
            const auto credit = f.credit();
            require(before.holds == -1 && before.keys == -1, "Given: below 28, no v28 tables");
            const auto g = f.send(overflow("K", "G", T));
            require(g.status == S::unavailable && !g.hold, "B3: AmountOverflow G is unavailable");
            require(f.counts() == before && f.credit() == credit, "B3: G writes nothing");
            const auto i = f.send(support("kI", "I", {}, T));
            require(i.status == S::unavailable && !i.hold,
                    "B3: the overflowing Item is unavailable");
            require(f.counts() == before && f.credit() == credit, "B3: the Item writes nothing");
        });
    }
#endif
};

QTEST_GUILESS_MAIN(Api882OverflowTests)
#include "overflow_tests.moc"
