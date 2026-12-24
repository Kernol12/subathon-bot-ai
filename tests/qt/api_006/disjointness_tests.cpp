// SPDX-License-Identifier: GPL-3.0-or-later
// #1002 (API-006): a live disjointness proof admits only on the registered profile's verdict.
// One test per row D1-D11 (with D9b) of the contract in PR #1080 (merged d4dc43e3; body
// SHA-256 1af9f54c…1df7). "body l.N" cites a line of that body; code lines are on d4dc43e3.
#include "intake_fixture.hpp"

using namespace api_006_fixture;

namespace {
using S = intake::IntakeStatus;

void expect(const intake::IntakeResult &result, S expected, const char *message) {
    require(result.status == expected, message);
}

intake::Selection live_source(Fixture &f, const intake::Scope &scope = source.scope) {
    const auto fence = f.fence(scope);
    return {scope, fence, source.profile};
}

// C1002-1, the frozen live setup: first connect in Review mode configures the primary
// (and an optional mirror of the same overlap set), with no gap, no pending review and no
// armed award. Every live row then submits with the current selection read back here.
void configure(Fixture &f, bool with_mirror = false,
               intake::CatchUpMode mode = intake::CatchUpMode::review) {
    auto policy = baseline(mode);
    if (with_mirror) {
        auto mirror = source.scope;
        mirror.account = "B";
        policy.members.append({mirror, "individual", "main", "overlap", false, "mirror"});
    }
    expect(f.activate(policy), S::committed, "First connect configures the overlap set");
    require(f.store.db.rows("SELECT count(*) FROM main.subathon_intake_gaps") == SqlRows{{0}},
            "The frozen live setup runs outside gap recovery");
}

// A live primary item with a receipt identifier, no verified activity and the given bytes
// (body l.37-38). C1002-1: its position lies beyond the scope's first-connect cut, so the
// profile's pre-cut relation is NewSide (intake_fixture.hpp History::relation).
intake::Item live(Fixture &f, QByteArray key, QByteArray bytes, QByteArray identifier = "R",
                  const intake::Scope &scope = source.scope) {
    auto input = item(key, "12");
    input.identifier = identifier;
    input.activity.reset();
    input.disjointness_proof = bytes;
    const auto first = std::ranges::find_if(f.history.issued, [&](const auto &cut) {
        return cut.request.purpose == intake::CutPurpose::first_connect &&
               cut.request.source.scope == scope;
    });
    require(first != f.history.issued.end() && first->cut.position &&
                *marker(input.position) > *marker(*first->cut.position),
            "The live item lies on the new side of the qualified first cut");
    return input;
}

qint64 contributions(Fixture &f) {
    return f.store.db.rows("SELECT count(*) FROM main.subathon_contributions")[0][0].toLongLong();
}

// C1002-2 revision seam: the registered profile's revision moves, which switches the
// validator it supplies. The registry binding, Selection, fence and cut stay unchanged, so
// no startup transition decides the outcome.
void move_to(Fixture &f, const QByteArray &revision) {
    const auto before = live_source(f);
    const auto cuts = f.history.issued.size();
    f.disjointness_revision = revision;
    const auto after = live_source(f);
    require(after.fence == before.fence && after.profile == before.profile &&
                f.history.issued.size() == cuts,
            "The revision seam keeps the fence, the selection and the cut");
}

// D7 and D8: the Review-mode catch-up recovery of the frozen policy suite
// (policy_tests.cpp gap()), returning the catch-up page rebound from the authorized O.
intake::Page catch_up(Fixture &f, intake::CatchUpMode mode = intake::CatchUpMode::review) {
    f.history.upper = "11";
    configure(f, false, mode);
    f.checkpoint();
    f.history.upper = "14";
    f.gap_observed = 7000;
    expect(f.submit(intake::OpenGap{"G", 7000}, live_source(f)), S::committed,
           "Gap commits at last contiguous live point");
    expect(f.submit(intake::BeginHistory{"O", intake::HistoryPurpose::catch_up, QByteArray("G"),
                                         {}, {}, {}},
                    live_source(f)),
           S::committed, "Separately qualified history recovers the open gap");
    return f.catch_up_page();
}

// A history item with membership proof (Membership::member) and no activity, whose proof
// bytes are not among the live validator's declared bytes.
intake::Item history_item() {
    auto input = item("H");
    input.activity.reset();
    input.disjointness_proof = "history-partition";
    return input;
}

// The retained intake entry of a key: its attempt locator, settlement phase and contribution.
struct Retained {
    intake::AttemptLocator attempt;
    qint64 phase;
    std::optional<core::ContributionId> contribution;
};
Retained retained(Fixture &f, const QByteArray &key) {
    const auto rows = f.store.db.rows("SELECT receipt_id,attempt_ordinal,phase,contribution_id "
                                      "FROM main.subathon_intake_entries WHERE intake_ref=?",
                                      {key});
    require(rows.size() == 1 && !rows.front()[0].isNull(),
            "The item has exactly one retained intake entry with its attempt");
    const auto be64 = [](const QVariant &value) {
        return qFromBigEndian<quint64>(value.toByteArray().constData());
    };
    const auto &row = rows.front();
    return {{{be64(row[0])}, row[1].toLongLong()},
            row[2].toLongLong(),
            row[3].isNull() ? std::nullopt : std::optional{core::ContributionId{be64(row[3])}}};
}

// V1085-2: an observed-only (audit) settlement is a finished entry without a contribution.
// Phase 2 with no CID is the reviewed STORAGE-026 encoding of that terminal disposition
// (frozen precedent phase_tests.cpp:262-268); an unfinished entry (phase below 2) fails.
void settled_observed_only(Fixture &f, const QByteArray &key, const char *message) {
    const auto entry = retained(f, key);
    require(entry.phase == 2 && !entry.contribution, message);
}

qint64 arrival_of(Fixture &f, const intake::AttemptLocator &attempt) {
    const auto rows = f.store.db.rows(
        "SELECT server_timestamp_utc_ms FROM main.subathon_receipt_attempts "
        "WHERE receipt_id=? AND ordinal=?",
        {blob8(attempt.receipt.value), attempt.ordinal});
    require(rows.size() == 1, "The retained attempt exists");
    return rows.front().front().toLongLong();
}

// #1079: the full receipt identity of item "H" in this source, spelled by hand from r3 l.97-101:
// stream "S", role "delivery" and the provider namespace, each after its BE32 length. The
// item's own namespace is "N" (4e); "M" (4d) names another receipt with the same identifier.
core::ReceiptIdentity receipt_of_h(const QByteArray &provider_namespace = "4e") {
    return {{"P", "A"},
            QByteArray::fromHex("00000001530000000864656c697665727900000001" + provider_namespace)
                .toStdString(),
            "H"};
}

// #1079: an authorized explicit import (r3 l.48) of the positions before 11, rebound from its
// retained intent as in policy_tests.cpp firstConnectAndExplicitImport.
intake::Page import_page(Fixture &f) {
    configure(f);
    f.history.upper = "11";
    const auto begin = history_import({2026, 11, 21});
    const auto opened = f.submit(begin, live_source(f));
    require(opened.status == S::committed && opened.resolved_utc_start, "The import opens");
    auto request = page();
    request.request.source = live_source(f);
    request.request.operation = begin.key;
    request.request.resolved_start_ms = opened.resolved_utc_start;
    request.request.interval = {intake::Endpoint::inclusive, intake::Endpoint::exclusive,
                                "date-membership", "position-order"};
    f.rebind_import(request.request);
    return request;
}

qint64 count(Fixture &f, const char *table) {
    return f.store.db.rows(QString("SELECT count(*) FROM main.") + table)[0][0].toLongLong();
}
} // namespace

class Api006DisjointnessTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // D1 (body l.43): frozen live setup, current selection, NewSide. Bytes the registered
    // validator refuses hold the item (body l.24; header connector_intake.hpp:189-190).
    void refusedProofHolds() {
        check([] {
            Fixture f;
            configure(f);
            expect(f.submit(live(f, "L", "undeclared-partition"), live_source(f)), S::held,
                   "D1: an unproved live proof holds the item as audit only");
            require(contributions(f) == 0, "D1: a held item creates no contribution");
            f.no_award();
        });
    }

    // D2 (body l.44): frozen live setup, current selection, NewSide. A profile without a
    // validator proves nothing (body l.24; AGENTS.md unknown-provider rule).
    void missingValidatorHolds() {
        check([] {
            Fixture f;
            f.inputs.disjointness = nullptr;
            configure(f);
            expect(f.submit(live(f, "L", "proved-partition"), live_source(f)), S::held,
                   "D2: no registered validator holds non-empty bytes as audit only");
            require(contributions(f) == 0, "D2: a held item creates no contribution");
            f.no_award();
        });
    }

    // D3 (body l.45): frozen live setup, current selection, NewSide at both revisions. The
    // validator of the currently registered revision decides a new observation (body l.23).
    void laterRevisionDecidesNewObservation() {
        check([] {
            Fixture f;
            f.declared_proofs = {{"r1", {"proved-partition"}}, {"r2", {}}};
            configure(f);
            expect(f.submit(live(f, "L1", "proved-partition", "R1"), live_source(f)),
                   S::committed, "D3: revision r1 accepts the bytes X");
            move_to(f, "r2");
            expect(f.submit(live(f, "L2", "proved-partition", "R2"), live_source(f)), S::held,
                   "D3: a new observation under r2, which refuses X, is held");
            require(contributions(f) == 1, "D3: the r2 observation adds no contribution");
        });
    }

    // D4 (body l.46): frozen live setup outside gap recovery, no pending review, no award
    // application, current selection, NewSide. Only `proved` admits (body l.24), and only the
    // registered validator gives a verdict, so the admission consulted it.
    void provedProofCommits() {
        check([] {
            Fixture f;
            configure(f);
            expect(f.submit(live(f, "L", "proved-partition"), live_source(f)), S::committed,
                   "D4: a proved disjoint partition commits");
            require(contributions(f) == 1, "D4: exactly one contribution");
            require(f.disjointness_calls >= 1, "D4: the registered validator gave the verdict");
        });
    }

    // D5 (body l.47): frozen live setup, current selection, NewSide. Empty bytes hold, and
    // the hook is consulted only for non-empty bytes (body l.20).
    void emptyProofHolds() {
        check([] {
            Fixture f;
            configure(f);
            expect(f.submit(live(f, "L", QByteArray{}), live_source(f)), S::held,
                   "D5: empty proof bytes hold the item as audit only");
            require(contributions(f) == 0 && f.disjointness_calls == 0,
                    "D5: no contribution, and the hook is not consulted");
        });
    }

    // D6 (body l.48): frozen live setup, current selection of the mirror, NewSide. A
    // non-primary lane is audit only before any hook call; equal fields confer no proof.
    void mirrorHoldsWithoutHook() {
        check([] {
            Fixture f;
            configure(f, true);
            auto mirror = source.scope;
            mirror.account = "B";
            auto input = live(f, "M", "proved-partition", "R", mirror);
            input.facts.actor_display_name = "Same name";
            input.facts.payment_reference = core::ReceiptLinkReference{"payments", "p"};
            expect(f.submit(input, live_source(f, mirror)), S::held,
                   "D6: a configured mirror stays audit only with validated bytes");
            require(contributions(f) == 0 && f.disjointness_calls == 0,
                    "D6: no contribution, and the hook is not consulted");
        });
    }

    // D7 (body l.49): a member history slot whose #780 evidence reports Overlap::unresolved
    // (the slot_overlap seam) with non-empty bytes stays audit only (body l.29).
    void unresolvedHistorySlotStaysAuditOnly() {
        check([] {
            Fixture f;
            auto page = catch_up(f);
            f.slot_overlap = intake::Overlap::unresolved;
            page.items = {history_item()};
            (void)f.submit(page, live_source(f)); // the page status stays unconstrained
            settled_observed_only(f, "H", "D7: the unresolved slot settles audit only");
            require(contributions(f) == 0, "D7: no contribution");
            require(f.disjointness_calls == 0, "D7: the live hook is not consulted");
        });
    }

    // D8 (body l.50): a history slot with Membership::member and Overlap::disjoint (the
    // fixture derives both from non-empty membership and proof bytes) is admitted on #780's
    // qualified evidence, even with bytes the live validator does not declare (body l.29).
    void disjointHistorySlotAdmitsWithoutHook() {
        check([] {
            Fixture f;
            auto page = catch_up(f);
            page.items = {history_item()};
            expect(f.submit(page, live_source(f)), S::committed,
                   "D8: the qualified disjoint member slot is admitted");
            require(retained(f, "H").contribution && contributions(f) == 1,
                    "D8: the admitted slot creates its contribution");
            require(f.disjointness_calls == 0, "D8: the live hook is not consulted");
        });
    }

    // D9 (body l.51): frozen live setup, NewSide. After the C1002-2 seam moves r1 -> r2, the
    // current selection equals the r1 one (connector_intake_live.cpp:955-961 passes). Retry
    // and recovery return the retained disposition without the validator (body l.25-26);
    // Phase::reconcile is connector_intake_live.cpp:656-658.
    void retainedAdmissionReplaysAcrossRevision() {
        check([] {
            Fixture f;
            f.declared_proofs = {{"r1", {"proved-partition"}}, {"r2", {}}};
            configure(f);
            const auto input = live(f, "L", "proved-partition");
            expect(f.submit(input, live_source(f)), S::committed, "D9: D4 admits under r1");
            // V1085-1: the original locator and contribution, captured under r1.
            const auto original = retained(f, input.key);
            require(original.contribution.has_value(), "D9: the r1 admission has a contribution");
            move_to(f, "r2");
            const auto calls = f.disjointness_calls;
            const auto retry = f.submit(input, live_source(f));
            expect(retry, S::exact_replay,
                   "D9: the exact retry under r2 replays the retained admission");
            require(retry.attempt == original.attempt &&
                        retry.contribution == original.contribution,
                    "D9: the retry returns the original locator and contribution");
            const auto closure = Fixture::result(
                f.phase(input.key, intake::Phase::reconcile, {}, {}, {}, live_source(f)),
                S::exact_replay, "D9: reconcile replays the key under the current fence");
            require(closure.attempt == original.attempt &&
                        closure.contribution == original.contribution,
                    "D9: reconcile returns the original locator and contribution");
            require(contributions(f) == 1 && f.disjointness_calls == calls,
                    "D9: still one contribution, and the validator is not called again");
        });
    }

    // D9b (body l.52): frozen live setup, NewSide, the C1002-2 seam r1 -> r2 with the
    // current selection. The retained hold replays; the verdict is not compared (body l.26).
    void retainedHoldReplaysAcrossRevision() {
        check([] {
            Fixture f;
            f.declared_proofs = {{"r1", {}}, {"r2", {"proved-partition"}}};
            configure(f);
            const auto input = live(f, "L", "proved-partition");
            expect(f.submit(input, live_source(f)), S::held, "D9b: r1 refuses and holds");
            move_to(f, "r2");
            const auto calls = f.disjointness_calls;
            expect(f.submit(input, live_source(f)), S::exact_replay,
                   "D9b: the exact retry under r2 replays the retained hold");
            require(contributions(f) == 0 && f.disjointness_calls == calls,
                    "D9b: no contribution, and the validator is not called again");
        });
    }

    // D10 (body l.53): frozen live setup, current selections, NewSide at both revisions,
    // ordinary storage; the C1002-2 seam r1 -> r2. Receipt-identity dedup decides a new key
    // (body l.27; connector_intake_live.cpp:489-501; precedent policy_tests.cpp:414-420).
    void newKeyForAdmittedReceiptReplays() {
        check([] {
            Fixture f;
            f.declared_proofs = {{"r1", {"proved-partition"}}, {"r2", {}}};
            configure(f);
            auto input = live(f, "L", "proved-partition");
            expect(f.submit(input, live_source(f)), S::committed, "D10: D4 admits under r1");
            // V1085-3: the original attempt, identified by its retained locator.
            const auto original = retained(f, input.key).attempt;
            const auto arrival = arrival_of(f, original);
            move_to(f, "r2");
            input.key = "repeat";
            f.arrival = 9000;
            expect(f.submit(input, live_source(f)), S::exact_replay,
                   "D10: the same receipt under a new key replays");
            settled_observed_only(f, "repeat", "D10: the new attempt settles observed only");
            require(contributions(f) == 1, "D10: still exactly one contribution");
            require(retained(f, "L").attempt == original &&
                        arrival_of(f, original) == arrival &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_receipt_attempts") ==
                            SqlRows{{2}} &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_receipts") ==
                            SqlRows{{1}},
                    "D10: one receipt keeps its original attempt and arrival beside the new one");
        });
    }

    // D11 (body l.54): frozen live setup, current selections, NewSide at both revisions,
    // ordinary storage; the C1002-2 seam r1 -> r2. A held first observation cannot create
    // another candidate under a new key (body l.27; r3 l.73-74).
    void newKeyForHeldReceiptCreatesNoCandidate() {
        check([] {
            Fixture f;
            f.declared_proofs = {{"r1", {}}, {"r2", {"proved-partition"}}};
            configure(f);
            auto input = live(f, "L", "proved-partition");
            expect(f.submit(input, live_source(f)), S::held, "D11: r1 refuses and holds");
            move_to(f, "r2");
            input.key = "repeat";
            f.arrival = 9000;
            expect(f.submit(input, live_source(f)), S::exact_replay,
                   "D11: the same receipt under a new key replays");
            settled_observed_only(f, "repeat", "D11: the new attempt settles observed only");
            require(contributions(f) == 0 &&
                        f.store.db.rows("SELECT count(*) FROM main.subathon_receipts") ==
                            SqlRows{{1}},
                    "D11: no candidate exists");
        });
    }

    // #1079 rows (advisor decisions 1079.1 and 1079.2): one primary individual member slot per
    // row, on a Review catch-up page or an import page. Pending is one contribution that waits
    // for ordinary Review (r3 l.48-49, l.138); audit is no contribution at all (r3 l.71-74).
    void historyEvidenceDecidesAdmission_data() {
        using O = intake::Overlap;
        QTest::addColumn<int>("overlap");
        QTest::addColumn<bool>("bytes");         // Item::disjointness_proof is non-empty
        QTest::addColumn<QByteArray>("witness"); // namespace of the canonical witness, or none
        QTest::addColumn<bool>("importing");
        QTest::addColumn<bool>("pending");
        const auto row = [](const char *name, O overlap, bool bytes, const char *witness,
                            bool importing, bool pending) {
            QTest::newRow(name) << int(overlap) << bytes << QByteArray(witness) << importing
                                << pending;
        };
        row("U0", O::unresolved, false, "", false, false);
        row("C0", O::canonical_identity, false, "4e", false, true);
        row("C1", O::canonical_identity, true, "4e", false, true);
        row("V0", O::verified_activity, false, "", false, true);
        row("V1", O::verified_activity, true, "", false, true);
        row("D0", O::disjoint, false, "", false, false);
        row("M0", O::canonical_identity, false, "", false, false);
        row("M1", O::canonical_identity, true, "", false, false);
        row("X0", O::canonical_identity, false, "4d", false, false);
        row("X1", O::canonical_identity, true, "4d", false, false);
        // A shared identity does not place a legacy award outside the import (r3 l.90-93).
        row("I0", O::canonical_identity, false, "4e", true, false);
        row("I1", O::canonical_identity, true, "4e", true, false);
    }
    void historyEvidenceDecidesAdmission() {
        QFETCH(int, overlap);
        QFETCH(bool, bytes);
        QFETCH(QByteArray, witness);
        QFETCH(bool, importing);
        QFETCH(bool, pending);
        check([&] {
            Fixture f;
            auto page = importing ? import_page(f) : catch_up(f);
            auto input = item("H", importing ? "9" : "12");
            if (importing)
                input.facts.source_timestamp_utc_ms = page.request.resolved_start_ms;
            f.slot_overlap = intake::Overlap(overlap);
            if (f.slot_overlap != intake::Overlap::verified_activity)
                input.activity.reset();
            input.disjointness_proof = bytes ? "history-partition" : "";
            if (!witness.isEmpty())
                f.canonical_witness.emplace("H", receipt_of_h(witness));
            page.items = {input};
            if (f.slot_overlap == intake::Overlap::unresolved) {
                // Another receipt with equal amount, time and name is no proof (r3 l.103-105).
                auto alike = input;
                alike.key = "alike";
                alike.identifier = alike.key;
                page.items.append(alike);
            }
            expect(f.submit(page, live_source(f)), S::committed,
                   "The page commits its durable dispositions");
            const auto &slot = f.qualified_pages.last().evidence.slot_evidence.front();
            require(
                slot.membership == intake::Membership::member && slot.overlap == f.slot_overlap &&
                    slot.activity == input.activity && slot.disjointness.isEmpty() != bytes &&
                    slot.receipt_identity == receipt_of_h() &&
                    slot.canonical_identity ==
                        (witness.isEmpty() ? std::nullopt : std::optional{receipt_of_h(witness)}),
                "The declared evidence reached the slot of H");
            f.no_award();
            require(f.disjointness_calls == 0, "The live hook is not consulted");
            if (!pending) {
                for (const auto &held : page.items)
                    settled_observed_only(f, held.key, "The slot settles audit only");
                require(contributions(f) == 0 && count(f, "subathon_plan_headers") == 0,
                        "An audit-only slot creates no contribution and no plan");
                return;
            }
            const auto entry = retained(f, "H");
            require(entry.contribution && contributions(f) == 1,
                    "The proved slot creates its one contribution");
            require(f.store.db.rows("SELECT original_receipt_id,review,application "
                                    "FROM main.subathon_contributions") ==
                            SqlRows{{blob8(entry.attempt.receipt.value), 0, 0}} &&
                        entry.attempt.ordinal == 1 && arrival_of(f, entry.attempt) == 8000 &&
                        count(f, "subathon_plan_headers") == 1,
                    "It keeps its original receipt and arrival, one plan and pending Review");
        });
    }

    // #1079 row R: a second delivery of the same receipt under another key gives no second
    // credit. r3 l.289-290 (S3, S4): 60 s doubled at arrival asks 120 s; Main 80 s under the cap
    // of 100 s credits 20 s and cuts 100 s.
    void sharedReceiptCreditsOnce() {
        check([] {
            Fixture f;
            auto page = catch_up(f, intake::CatchUpMode::automatic);
            f.slot_overlap = intake::Overlap::canonical_identity;
            f.canonical_witness = {{"H", receipt_of_h()}, {"repeat", receipt_of_h()}};
            f.requested_ms = 120000;
            auto first = item("H", "12");
            first.activity.reset();
            auto second = first; // the same identifier and facts under its own key
            second.key = "repeat";
            second.position = "13";
            page.items = {first, second};
            f.arm_award(first, 120000);
            expect(f.submit(page, live_source(f)), S::committed, "R: the page commits");
            const auto original = retained(f, "H");
            require(original.contribution && contributions(f) == 1,
                    "R: the first delivery creates the only contribution");
            settled_observed_only(f, "repeat", "R: the second delivery settles observed only");
            const auto receipt = blob8(original.attempt.receipt.value);
            require(count(f, "subathon_receipts") == 1 &&
                        f.attempts() == SqlRows{{receipt, 1, 8000, QByteArray("arrival-H")},
                                                {receipt, 2, 8000, QByteArray("arrival-L")}} &&
                        original.attempt.ordinal == 1,
                    "R: one receipt keeps its original attempt and arrival beside the retry");
            // Kind 0 is the actual Main credit, kind 5 the cap reduction (policy_tests.cpp).
            const auto award = [&] {
                return f.store.db.rows("SELECT component_kind,units FROM "
                                       "main.subathon_app_components WHERE component_kind IN(0,5) "
                                       "ORDER BY component_kind");
            };
            require(count(f, "subathon_plan_headers") == 1 &&
                        count(f, "subathon_app_claims") == 1 &&
                        f.store.db.rows("SELECT requested_units,maximum_main_ms FROM "
                                        "main.subathon_app_effects WHERE unit=0") ==
                            SqlRows{{120000, 100000}} &&
                        award() == SqlRows{{0, 20000}, {5, 100000}},
                    "R: one plan and one claim credit 20 s once and cut 100 s");
            const auto before = storage::protected_data(f.store.db);
            f.store.db.reopen(work_profile);
            expect(f.submit(page, live_source(f)), S::exact_replay,
                   "R: the exact page replays after the writer reopens");
            require(storage::protected_data(f.store.db) == before &&
                        count(f, "subathon_app_claims") == 1 &&
                        award() == SqlRows{{0, 20000}, {5, 100000}},
                    "R: the replay adds no attempt, contribution, plan or credit");
        });
    }
};

QTEST_GUILESS_MAIN(Api006DisjointnessTests)
#include "disjointness_tests.moc"
