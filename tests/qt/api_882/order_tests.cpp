// SPDX-License-Identifier: GPL-3.0-or-later
// API-882 (#882) key ownership and check order: connector-intake-holds-v1.md §6 P1-P8, P11,
// P12 and the order file's §D L1-L9, L11-L17. P9, P10, P13 and L10 need a receipt written
// below head 28 and wait for the code stage (deferred-rows.md). "No write" compares every
// counted table (fixture.hpp Counts) before and after the row's own input.
#include "fixture.hpp"

using namespace api_882;

namespace {
const Hold overflowed{HR::numeric_overflow};
const QByteArray large(40000, 'n'); // a normalized document over the 32768-byte item limit

// State O1: G under K, held with hold o.
intake::AmountOverflow o1(Holds &f, intake::AmountOverflow g = overflow("K", "G", T)) {
    const auto result = f.send(g);
    require(result.status == S::held && result.hold == overflowed, "O1: G is held with hold o");
    return g;
}
// Replaces O's profile with the fixture's own whose qualify_live_item is `qualify` (the
// #1348 outside-profile seam, intake_fixture.hpp Registry::bind).
void bind_qualifier(Holds &f, decltype(intake::StartupProfile::qualify_live_item) qualify) {
    auto profile = *f.registry.select(source.scope, source.profile, cursor);
    profile.qualify_live_item = std::move(qualify);
    f.registry.bind(source.scope, std::make_shared<const intake::StartupProfile>(profile));
}
// A policy revision that makes O's lane non-primary: the new-only handoff to O′
// (policy_tests.cpp:1027-1044).
void demote(Holds &f) {
    const auto target = f.enroll(account_b());
    const auto previous = f.selection();
    const intake::Baseline handoff{
        intake::CutPurpose::new_only_handoff,
        {{previous.scope, "individual", "main", "overlap", false, "old-primary"},
         {account_b(), "individual", "main", "overlap", true, "new-primary"}},
        M::review,
        previous};
    f.history.proof = "proved-new-only-including-old-pending-envelope";
    f.history.upper = "14";
    require(f.submit(handoff, target).status == S::committed,
            "Precondition: the handoff makes O's lane non-primary");
}
} // namespace

class Api882OrderTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // P1 (H6): an AmountOverflow at A's key conflicts; Inspect{K} returns A's entry result.
    void p1_overflow_at_entry_key_conflicts() {
        check([] {
            Holds f;
            const auto a = f.send(support("K", "A"));
            const auto before = f.counts();
            require(f.send(overflow("K", "G", T)).status == S::conflict, "P1: conflict");
            require(f.counts() == before, "P1: no write");
            const auto inspected = f.inspect("K");
            require(inspected.status == a.status && !inspected.hold,
                    "P1: Inspect{K} returns A's entry result");
        });
    }

    // P2 (H6, H9): an Item of another identity at G's key conflicts; Inspect{K} -> held, hold o.
    void p2_item_at_hold_key_conflicts() {
        check([] {
            Holds f;
            (void)o1(f);
            const auto before = f.counts();
            require(f.send(support("K", "A")).status == S::conflict, "P2: conflict");
            require(f.counts() == before && f.receipt("A").isEmpty(), "P2: no receipt, no write");
            const auto inspected = f.inspect("K");
            require(inspected.status == S::held && inspected.hold == overflowed &&
                        !inspected.attempt && !inspected.contribution && !inspected.projection,
                    "P2: Inspect{K} -> held, hold o, nothing else");
        });
    }

    // P3 (H6, order B.3): a fresh recovery::admit of A at G's key conflicts.
    void p3_recovery_at_hold_key_conflicts() {
        check([] {
            Holds f;
            (void)o1(f, storage_overflow("K", "G"));
            const auto before = f.counts();
            const auto a =
                managed(f, "K", "A", Adm::creation_eligible_verified_support, Kind::support);
            require(admit(f, a, Entry::recovery).first.status == MS::conflict, "P3: conflict");
            require(f.counts() == before, "P3: no receipt, entry or write");
        });
    }

    // P4 (H6, order C.2): an unidentified history item at G's key: the page's quarantine
    // preflight conflicts and nothing is staged.
    void p4_history_quarantine_at_hold_key_conflicts() {
        check([] {
            Holds f(M::review, false);
            (void)open_catch_up(f);
            (void)o1(f);
            auto request = f.catch_up_page();
            auto unknown = item("K", "12");
            unknown.identifier.reset();
            request.items = {unknown};
            const auto before = f.counts();
            require(f.send(request).status == S::conflict, "P4: the page conflicts");
            require(f.counts() == before, "P4: nothing staged");
        });
    }

    // P5 (H6): at O2's key, an identified Item before the cut conflicts (not baseline_only);
    // G2's identical Item replays with hold o.
    void p5_hold_key_before_cut() {
        check([] {
            Holds f;
            const auto g2 = support("K", "G2", {}, one_zeros(299));
            require(f.send(g2).hold == overflowed, "P5: O2 holds G2 under K");
            auto a = support("K", "A");
            a.position = "9";
            const auto before = f.counts();
            require(f.send(a).status == S::conflict, "P5: A -> conflict, not baseline_only");
            require(f.counts() == before, "P5: no write");
            const auto replay = f.send(g2);
            require(replay.status == S::exact_replay && replay.hold == overflowed,
                    "P5: G2 -> exact_replay, hold o");
        });
    }

    // P6 (H6, order A): at G's key, A's identity with an overflowing amount and a document over
    // the item limit conflicts before the limit.
    void p6_hold_key_before_document_limit() {
        check([] {
            Holds f;
            (void)o1(f);
            (void)f.send(support("kA", "A"));
            auto input = support("K", "A", {}, T);
            input.normalized = large;
            const auto before = f.counts();
            require(f.send(input).status == S::conflict, "P6: conflict, not limit_exceeded");
            require(f.counts() == before, "P6: no receipt, attempt, hold or registry change");
        });
    }

    // P7 (H6, order B.3): recovery::admit at G's key with a document over the limit conflicts.
    void p7_recovery_hold_key_before_limit() {
        check([] {
            Holds f;
            (void)o1(f, storage_overflow("K", "G"));
            auto a = managed(f, "K", "A", Adm::creation_eligible_verified_support, Kind::support);
            a.managed.normalized = large;
            const auto before = f.counts();
            require(admit(f, a, Entry::recovery).first.status == MS::conflict,
                    "P7: conflict, not intake_limit");
            require(f.counts() == before, "P7: no receipt, entry or write");
        });
    }

    // P8 (H6, order C.2): stage_quarantine at G's key over the charged-size limit conflicts.
    void p8_quarantine_hold_key_before_limit() {
        check([] {
            Holds f;
            (void)o1(f);
            const auto before = f.counts();
            require(quarantine(f, unidentified(f, "K", large)) == QS::conflict,
                    "P8: QuarantineStatus::conflict, not intake_limit");
            require(f.counts() == before, "P8: nothing staged");
        });
    }

    // P11 (H6, order A.3): a history Item with G's identity at free key J conflicts.
    void p11_history_item_with_held_identity() {
        check([] {
            Holds f(M::review, false);
            (void)open_catch_up(f);
            (void)o1(f);
            auto request = f.catch_up_page();
            auto g = support("J", "G", {}, "4.2");
            request.items = {g};
            const auto before = f.counts();
            const auto credit = f.credit();
            require(f.send(request).status == S::conflict, "P11: conflict");
            require(f.counts() == before && f.credit() == credit,
                    "P11: no receipt, credit or hold change");
        });
    }

    // A.2a on a history slot (882.20): page P's slot overflows at K and holds G (reason 1); P's
    // identical re-send is not refused at the slot and reports what the identical re-send of
    // sibling page Q (the same slot with an ordinary amount, own store) reports, so finalize's
    // value for a held slot stays open (reading 4). Nothing is written; Inspect{K} stays held.
    void a2a_history_slot_replays_overflow() {
        check([] {
            S sibling{};
            {
                Holds q(M::review, false);
                (void)open_catch_up(q);
                auto page = q.catch_up_page();
                page.items = {support("K", "G")};
                (void)q.send(page);
                sibling = q.send(page).status;
            }
            Holds f(M::review, false);
            (void)open_catch_up(f);
            auto page = f.catch_up_page();
            page.items = {support("K", "G", {}, T)};
            (void)f.send(page);
            require(f.count("subathon_intake_holds") == 1, "Given: P holds G at K (reason 1)");
            const auto before = f.counts();
            const auto credit = f.credit();
            const auto held = f.holds();
            const auto again = f.send(page).status;
            require(again != S::conflict, "A.2a: P's re-send is not refused at the slot");
            require(again == sibling, "A.2a: P's re-send reports as Q's identical re-send");
            require(f.counts() == before && f.credit() == credit && f.holds() == held,
                    "A.2a: the re-send writes nothing");
            const auto inspected = f.inspect("K");
            require(inspected.status == S::held && inspected.hold == overflowed &&
                        !inspected.attempt,
                    "A.2a: Inspect{K} is held with hold o, no attempt");
        });
    }

    // P12 (H6, order B.3): a fresh recovery::admit of G's identity at free key J conflicts.
    // The managed arrival carries the fixture's ordinary amount (20.00 EUR).
    void p12_recovery_with_held_identity() {
        check([] {
            Holds f;
            (void)o1(f, storage_overflow("K", "G"));
            const auto g =
                managed(f, "J", "G", Adm::creation_eligible_verified_support, Kind::support);
            const auto before = f.counts();
            const auto credit = f.credit();
            require(admit(f, g, Entry::recovery).first.status == MS::conflict, "P12: conflict");
            require(f.counts() == before && f.credit() == credit,
                    "P12: no receipt, entry, credit or hold change");
        });
    }

    // L1 (A.4): an overflowing support Item before the cut is baseline_only, no hold.
    void l1_before_cut_overflow() {
        check([] {
            Holds f;
            auto input = support("kL1", "L1", {}, T);
            input.position = "9";
            const auto before = f.counts();
            require(f.send(input).status == S::baseline_only, "L1: baseline_only");
            require(f.counts() == before, "L1: no write, no hold");
        });
    }

    // L2 (A.4, R882C-36 (b)): on a non-primary lane the overflowing Item is audit-only.
    void l2_mirror_overflow_audit_only() {
        check([] {
            Holds f(M::review, false);
            activate_with(f, Lane::mirror);
            const auto result = f.send(support("kL2", "L2", pay("tx-7"), T), account_b());
            require(result.status == S::held && !result.hold, "L2: held without hold");
            require(!f.receipt("L2", "B").isEmpty(), "L2: the audit-only receipt");
            require(f.holds() == SqlRows{} && f.keys() == SqlRows{},
                    "L2: no hold, no registry row");
        });
    }

    // L3 (A.4): a history Item in a non-member slot is audit-only as shipped.
    void l3_non_member_slot_audit_only() {
        check([] {
            Holds f(M::review, false);
            auto request = open_catch_up(f);
            auto input = support("kL3", "L3", pay("tx-7"), T);
            input.membership_proof.clear();
            request.items = {input};
            require(f.send(request).status == S::committed, "Precondition: the page commits");
            require(!f.receipt("L3").isEmpty(), "L3: the audit-only receipt");
            require(f.holds() == SqlRows{} && f.keys() == SqlRows{},
                    "L3: no hold, no registry row");
        });
    }

    // L4 (A.3, 882.9): G's identity before the cut at free key J conflicts, not baseline_only.
    void l4_held_identity_before_cut() {
        check([] {
            Holds f;
            (void)o1(f);
            auto input = support("J", "G");
            input.position = "9";
            const auto before = f.counts();
            require(f.send(input).status == S::conflict, "L4: conflict, not baseline_only");
            require(f.counts() == before, "L4: no receipt");
        });
    }

    // L5 (A.3, 882.9): G's identity once O's lane is non-primary conflicts, not audit-only.
    void l5_held_identity_on_mirror() {
        check([] {
            Holds f;
            f.checkpoint();
            (void)o1(f);
            demote(f);
            const auto before = f.counts();
            require(f.send(support("J", "G")).status == S::conflict,
                    "L5: conflict, not audit-only");
            require(f.counts() == before, "L5: no receipt");
        });
    }

    // L6 (A.2b, 288.27): I re-delivered at K after the cut moved past it replays. Author
    // reading: the moved cut is the profile's relation answering BeforeCut (#1348 seam).
    void l6_replay_survives_moved_cut() {
        check([] {
            Holds f;
            const auto first = f.send(support("K", "I"));
            bind_qualifier(f, [](const auto &, const auto &) {
                return intake::StartupPreCutRelation::BeforeCut;
            });
            const auto before = f.counts();
            const auto replay = f.send(support("K", "I"));
            require(replay.status == S::exact_replay && replay.attempt == first.attempt,
                    "L6: exact_replay with I's original attempt, not baseline_only");
            require(f.counts() == before, "L6: no write");
            require(f.holds() == SqlRows{} && f.keys() == SqlRows{}, "L6: no hold or registry row");
        });
    }

    // L7 (A.2b, R882C-38): I admitted creation-eligible; once its lane is non-primary the
    // identical I conflicts with no attempt.
    void l7_changed_admission_conflicts() {
        check([] {
            Holds f;
            f.checkpoint();
            (void)f.send(support("K", "I"));
            demote(f);
            const auto before = f.counts();
            require(f.send(support("K", "I")).status == S::conflict, "L7: conflict");
            require(f.counts() == before, "L7: no attempt or write");
            require(f.holds() == SqlRows{}, "L7: no hold row");
        });
    }

    // L8 (B.5, R882C-35): the identical recovery::admit at K replays.
    void l8_recovery_replay() {
        check([] {
            Holds f;
            const auto a = managed(f, "K", "A", Adm::creation_eligible_verified_support,
                                   Kind::support, pay("tx-8"));
            require(admit(f, a, Entry::recovery).first.status == MS::committed,
                    "Precondition: the recovery closure is retained at K");
            const auto keys = f.keys();
            require(admit(f, a, Entry::recovery).first.status == MS::exact_replay,
                    "L8: exact_replay");
            require(f.keys() == keys && f.holds() == SqlRows{}, "L8: no hold or registry change");
        });
    }

    // L9 (C.5, R882C-35): the identical stage_quarantine at K replays.
    void l9_quarantine_replay() {
        check([] {
            Holds f;
            const auto entry = unidentified(f, "K");
            require(quarantine(f, entry) == QS::staged, "Precondition: K is quarantined");
            require(quarantine(f, entry) == QS::exact_replay, "L9: exact_replay");
            require(f.holds() == SqlRows{} && f.keys() == SqlRows{}, "L9: no hold or registry row");
        });
    }

    // L11 (A.4, R882C-37 (a)): an AmountOverflow on a non-primary lane is held without hold.
    void l11_overflow_on_mirror_refused() {
        check([] {
            Holds f(M::review, false);
            activate_with(f, Lane::mirror);
            auto g = overflow("K", "G", T);
            g.identity = identity("G", "B");
            const auto before = f.counts();
            const auto result = f.send(g, account_b());
            require(result.status == S::held && !result.hold, "L11: held without hold");
            require(f.counts() == before, "L11: no hold row, registry key or cap slot");
        });
    }

    // L12 (A.4, R882C-37 (a)): an AmountOverflow on an aggregate lane is held without hold.
    void l12_overflow_on_aggregate_refused() {
        check([] {
            Holds f(M::review, false);
            activate_with(f, Lane::aggregate);
            auto g = overflow("K", "G", T);
            g.identity = identity("G", "B");
            const auto before = f.counts();
            const auto result = f.send(g, account_b());
            require(result.status == S::held && !result.hold, "L12: held without hold");
            require(f.counts() == before, "L12: no hold row, registry key or cap slot");
        });
    }

    // L13 (A.2a before A.4): G again under K after its lane became non-primary replays.
    void l13_hold_replay_after_demotion() {
        check([] {
            Holds f;
            f.checkpoint();
            const auto g = o1(f);
            demote(f);
            const auto result = f.send(g);
            require(result.status == S::exact_replay && result.hold == overflowed,
                    "L13: exact_replay, hold o");
            require(f.holds() == SqlRows{hold1(g)}, "L13: one row");
        });
    }

    // L14 (A.4, R882C-39): an unproved disjointness verdict demotes the overflowing Item to
    // audit-only: no hold, no registry row.
    void l14_unproved_overflow_audit_only() {
        check([] {
            Holds f;
            auto input = support("K", "L14", pay("tx-7"), T);
            input.disjointness_proof = "unproved-partition";
            const auto result = f.send(input);
            require(result.status == S::held && !result.hold, "L14: held without hold");
            require(!f.receipt("L14").isEmpty(), "L14: the audit-only receipt");
            require(f.holds() == SqlRows{} && f.keys() == SqlRows{},
                    "L14: no hold, no registry row");
        });
    }

    // L15 (A.4, 882.14): an AmountOverflow is held although the profile answers BeforeCut,
    // which is never consulted.
    void l15_overflow_skips_cut() {
        check([] {
            Holds f;
            int calls = 0;
            bind_qualifier(f, [&calls](const auto &, const auto &) {
                ++calls;
                return intake::StartupPreCutRelation::BeforeCut;
            });
            const auto credit = f.credit();
            const auto g = o1(f);
            require(calls == 0, "L15: qualify_live_item is not called");
            require(f.holds() == SqlRows{hold1(g)} && f.receipt("G").isEmpty(),
                    "L15: one row as O1, no receipt");
            require(f.credit() == credit, "L15: credit 0");
        });
    }

    // L16 (A.4, 882.14): without qualify_live_item the AmountOverflow is held, not stale.
    void l16_overflow_without_qualifier() {
        check([] {
            Holds f;
            bind_qualifier(f, {});
            const auto credit = f.credit();
            const auto g = o1(f);
            require(f.holds() == SqlRows{hold1(g)} && f.receipt("G").isEmpty(),
                    "L16: one row as O1, no receipt");
            require(f.credit() == credit, "L16: credit 0");
        });
    }

    // L17 (A.2b, V882C-12): L14's Item, retained audit-only, replays at K without calling the
    // validator.
    void l17_demoted_replay() {
        check([] {
            Holds f;
            auto input = support("K", "L17", pay("tx-7"), T);
            input.disjointness_proof = "unproved-partition";
            const auto first = f.send(input);
            const auto calls = f.disjointness_calls;
            const auto before = f.counts();
            const auto replay = f.send(input);
            require(replay.status == S::exact_replay && replay.attempt == first.attempt,
                    "L17: exact_replay with the retained attempt, not conflict");
            require(f.disjointness_calls == calls, "L17: the validator is not called");
            require(f.counts() == before, "L17: no other write");
            require(f.holds() == SqlRows{} && f.keys() == SqlRows{},
                    "L17: no hold or registry row");
        });
    }
};

QTEST_GUILESS_MAIN(Api882OrderTests)
#include "order_tests.moc"
