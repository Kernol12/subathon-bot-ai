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
void configure(Fixture &f, bool with_mirror = false) {
    auto policy = baseline();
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
intake::Page catch_up(Fixture &f) {
    f.history.upper = "11";
    configure(f);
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
};

QTEST_GUILESS_MAIN(Api006DisjointnessTests)
#include "disjointness_tests.moc"
