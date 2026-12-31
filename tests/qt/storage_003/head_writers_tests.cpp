// SPDX-License-Identifier: GPL-3.0-or-later
// #949 tests stage T1 (advisor 949.1, 949.2): criterion H1, the refund timer resolution
// (server/src/sqlite_financial_refunds.cpp:1549-1693, head write at :1666), through both
// callers, and its replay fence. Examples: build/evidence/949/tests-t1/examples-<commit>.md, the
// copy frozen for each reviewed commit (author working copy: build/949/examples.md).
//
// Sources: 867.1 (a head move without the slot fails at COMMIT with sql_failure), #949's
// 867.3 point 2 (a slotless upgraded store aborts at the statement), the v22 schema
// (sqlite_v22_catalog.cpp:458-461, :1013-1022) and #834's r5 follow and closure fence
// (PR #1003 "Governed stage" and "Closure fence").
//
// Intended red on main: H1-a1, H1-a2, H1-d23, H1-d25 (COMMIT sql_failure: the resolution does
// not follow the slot), FN-1..3 (they replay after H1-a2) and RF-1..3 (main reaches COMMIT
// instead of refusing inside the unit). H1-b, H1-c1 and H1-c2 are controls that pass on main.
//
// H2-r (V949T2-1, advisor 949.3) is the readback witness, intended red on main (the stub records
// nothing). It reads an acceptance-only observation that the T2 tests stage declares in the
// private sqlite_clock_follow_p.hpp behind SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS and stubs in
// the fixture owner variant, after #834's V834-3b/K834-2 (ClockFixtureArmReceipt::readback,
// w3SameSessionReadback).
//
// T2 (criterion H2, the refund acceptance through Access::stage(bundle, true)): H2-a1, H2-a2,
// H2-d23 and H2-d25 are intended red on main (COMMIT sql_failure); H2-c1 and H2-c2 are controls.
// Scope source S6, PR #1003 body: "The financial stage (`sqlite_financial_refunds.cpp:1405` and
// the timer resolution at `:1556`) stays with #949." No H2-b: the acceptance's head statement
// (sqlite_application_bundle_access.cpp:1920) has the same text H1-b already pins.
//
// IN-a, IN-b and IN-c (R949I-1, advisor 949.4): intended red until the typed-installation check;
// a consistent rewrite of the slot and root installation to Z refuses the H1 replay, the fresh H1
// and the fresh H2 (#834 correction 03).
//
// #1139 (STORAGE-043, advisor 949.5, finding R949I-6): the H2 replay (the `existing` path of
// accept_refund) runs the same fence, in FN-3's and IN-a's shapes, through both callers.
// RP-e (own root does not echo) and RP-i (installation Z) are intended red on main, which
// replays H2 without the fence; RP-c (matching replay) is the control and passes on main.
// RP-d (C1139T-1) is RP-e with disclosure denied: the fence refuses before disclosure.
// RP-h (C1139I-1) replays after a second refund moved the head: the fence gets the retained
// after-state, not the current head.
//
// Correction T1-1: examples rows H1-b1/b2 ("pre-fix control") are one durable row here. The
// pre-fix behaviour of both callers is the recorded red of H1-a1/a2; H1-b pins the schema
// mechanism the fix relies on with the writer's own unfollowed head statement, so it holds
// before and after the fix.
//
// #1005 (STORAGE-032 follow-up) tests stage T1, against contract C1
// (docs/contracts/sqlite-application-bundle-v1-corrections.md at 02bc0e1e). Examples and refusal
// sweep: build/evidence/1005/t1/ in the primary checkout. Rows G-i..G-iv: the unadapted
// retain_initial_state on every governing head throws SqliteWorkFailure(invalid_statement) and
// writes no rows, read back inside the same unit (C1005C-1). G-cur: the refusal comes before
// current() (832.40 Note A). G-val: validate_initial keeps its place first. G-int: the intake's
// work.error is work_exception with a confirmed rollback (1005.5, 1005.6 Q1). Row (v) is in
// tests/qt/sqlite_application_bundle_tests.cpp.
//
// #738: the same source is two programs. storage-003-head-writers has the plain list and every row
// on v22 and v23. storage-003-head-writers-domain has the domain list and the rows of the later
// heads with their old names: "v24" now stands on version 2 and "v25" on version 3, and each
// "FromOverlay" row takes the advance from version 2.
#include "../support/reference_intake_fixture.hpp"
#include "../support/session_installation_epoch_fixture.hpp"
#include "head_writers_fixture.hpp"

using namespace head_writers;

namespace {
namespace epoch = installation_epoch_fixture;
namespace intake = reference_intake_fixture;

// The head, state and balance tables as one unit sees them.
struct InitialTables {
    SqlRows head;
    qint64 states{-1}, balances{-1};
    bool operator==(const InitialTables &) const = default;
};
InitialTables initial_tables(const SqliteWorkSession &s) {
    const auto count = [&s](const QString &table) {
        return s.execute({"SELECT count(*) FROM main." + table, {}})[0][0].toLongLong();
    };
    return {s.execute({"SELECT singleton,token FROM main.subathon_app_head", {}}),
            count("subathon_app_states"), count("subathon_app_balances")};
}

// What one retain_initial_state call did: its return or the one typed failure it threw, and the
// tables read in the same unit before and after it.
struct InitialCall {
    std::optional<SqliteBundleInitialDisposition> returned;
    std::optional<WorkError> work;
    std::optional<SqliteBundleInputError> input;
    std::optional<SqliteBundleStorageReason> storage;
    QString other;
    InitialTables before, after;
    bool read_after{false};

    QString text() const {
        const auto opt = [](const auto &v) { return v ? QString::number(int(*v)) : QString("-"); };
        return QString(" (returned %1, work %2, input %3, storage %4, other '%5', read_after %6)")
            .arg(opt(returned), opt(work), opt(input), opt(storage), other)
            .arg(int(read_after));
    }
};

// One unit: read the tables, call the entry once and catch what it throws, read the tables
// again inside the unit, then roll back. A readback after the unit cannot tell "wrote nothing"
// from "wrote, then rolled back" (C1005C-1).
InitialCall call_initial(const s3::DisposableFile &store, const ApplicationStateSnapshot &c) {
    InitialCall out;
    SqliteWriter writer;
    require(writer.open(store.path(), finance::limits()) == StorageError::none,
            "#1005: open the governing store");
    (void)qt_test_support::run_work(
        writer,
        [&](SqliteWorkContext context) -> QVariant {
            const auto s = context.begin();
            out.before = initial_tables(s);
            try {
                out.returned = SqliteApplicationBundleStore(s).retain_initial_state(c);
            } catch (const SqliteWorkFailure &e) {
                out.work = e.error();
            } catch (const SqliteBundleInputFailure &e) {
                out.input = e.error();
            } catch (const SqliteBundleStorageFailure &e) {
                out.storage = e.reason();
            } catch (const std::exception &e) {
                out.other = QString::fromUtf8(e.what());
            }
            out.after = initial_tables(s);
            out.read_after = true;
            s.rollback();
            return 1;
        },
        10000);
    s3::shutdown_writer(writer);
    return out;
}

// The store's current snapshot, read by the shipped reader in its own committed unit.
ApplicationStateSnapshot stored_state(const s3::DisposableFile &store) {
    std::optional<ApplicationStateSnapshot> state;
    SqliteWriter writer;
    require(writer.open(store.path(), finance::limits()) == StorageError::none,
            "#1005: open the occupied store");
    s35::in_session(writer,
                    [&](const auto &s) { state = SqliteApplicationBundleStore(s).read_state(); });
    s3::shutdown_writer(writer);
    require(state.has_value(), "#1005: the occupied store has a current snapshot");
    return *state;
}

// A blank file advanced to v22 by the shipped W1 path (as storage_033 create_v22), or version 1 of
// the domain list with its four seeds. Then one unit retains configuration K, so a candidate on K
// fails nothing but the head check.
Owned empty_store() {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    auto file = release_store(nullptr);
    expect_domain_head(*file, 1);
    SqliteWriter writer;
    require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
            "#1005: open the empty version 1");
#else
    auto file = std::make_unique<s3::DisposableFile>();
    file->create_blank();
    const auto witness = s3::candidate(*file, {0, sd::ClockPredecessor::blank, {}, {}});
    SqliteWriter writer;
    require(writer.open(file->path(), s3::profile(s3::blank_advance)) == StorageError::none,
            "#1005: open the blank store");
    s3::expect_guarded_v22_advance(writer, s3::compiled_successor(), witness);
#endif
    s35::in_session(writer, [](const auto &s) {
        require(SqliteRetainedContextStore(s).retain(
                    {{RetainedKind::configuration, "K"}, "configuration", {}}) ==
                    RetainDisposition::inserted,
                "#1005: configuration K is retained on the empty store");
    });
    s3::shutdown_writer(writer);
    return file;
}

// The candidate for an empty head: valid, on the retained configuration K.
const ApplicationStateSnapshot fresh_candidate{
    "N", {"E", QByteArray("new")},
    "K", {core::TimerLifecycle::Ready, core::CountdownPhase::Main, 0, 0, false},
    0,   {}};

// Governing head states of the examples table: e = empty head, u = occupied (Family) head.
enum GoverningStore { e22, u22, e23, u23, u24, e25, u25 };
bool occupied(int store) { return store == u22 || store == u23 || store == u24 || store == u25; }

// One call, compared as whole tokens: exactly the expected WorkError or input error, no other
// failure and no disposition. Inside the unit the tables after the call equal those before it
// (one head row on an occupied store, none on an empty one); the stopped store is unchanged.
void expect_initial(const s3::DisposableFile &store, const ApplicationStateSnapshot &c, int kind,
                    const QString &row, std::optional<WorkError> work,
                    std::optional<SqliteBundleInputError> input) {
    const auto old = cut(store);
    const auto call = call_initial(store, c);
    require(call.work == work && call.input == input && !call.storage && !call.returned &&
                call.other.isEmpty(),
            row + ": exactly the expected typed failure" + call.text());
    require(call.read_after && call.after == call.before &&
                call.before.head.size() == (occupied(kind) ? 1 : 0) &&
                (occupied(kind) || (call.before.states == 0 && call.before.balances == 0)),
            row + ": the head, state and balance tables are unchanged inside the unit");
    require(cut(store) == old, row + ": the stopped store is unchanged");
}
} // namespace

class Storage003HeadWritersTests final : public QObject {
    Q_OBJECT

    Family family_;
    RefundFamily refunds_;
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    MigrationResult empty_report_;
    Owned e25_;
#else
    Owned e22_, e23_;
#endif

    Owned governing_copy(int store) const {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
        return copy_of(store == u24 ? *family_.u24 : store == e25 ? *e25_ : *family_.u25);
#else
        const Owned *bases[] = {&e22_, &family_.u22, &e23_, &family_.u23};
        return copy_of(**bases[store]);
#endif
    }

    // H1-a and H1-d: the head move commits, the slot follows to S(2,2) and one root is
    // appended at revision 2, all read back by an independent reader on the stopped store.
    // Coverage limit (949.2): the timer is Finished, so the resolution's outcome is
    // `finished` with its time effect unapplied; the head and the slot still move. At v22
    // the 867.5 probe refuses Active stores, so the applied-time outcome belongs to #1134.
    void follows(const Owned &base, bool live, const QString &row) {
        const auto store = family_.store(base);
        const auto before = head_of(*store);
        const auto old = cut(*store);
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                row + ": open the slotted store");
        const auto o = attempt(writer, [&](const auto &s) {
            return live ? family_.resolve_live(s) : family_.resolve_port(s);
        });
        s3::shutdown_writer(writer);
        require(o.result.transaction == TransactionOutcome::committed &&
                    o.result.error == WorkError::none,
                row + ": the head move commits" + describe(o));
        const auto *resolution = std::get_if<FinancialTimerResolution>(&o.reply->record);
        require(o.reply->disposition == finance::D::resolved && resolution &&
                    resolution->timer.disposition == finance::TD::finished,
                row + ": resolved with the finished outcome");
        const auto after = head_of(*store);
        require(after.token != before.token &&
                    after.token == QByteArray::fromStdString(resolution->after.token),
                row + ": the head is the resolution's after-state");
        // r5: slot S(g,r) -> S(g+1,r+1), base and configuration from the after-state, Main/Grace
        // from the typed after-state; cadence, ledger, pending pair and document kept. The
        // fixture implies Main = Grace = 0 independently: the timer was moved to
        // {Finished, Main, 0, 0} and the finished outcome leaves the time effect unapplied.
        require(after.main == 0 && after.grace == 0,
                row + ": the after-state keeps the fixture's Main 0 and Grace 0");
        s3::expect_rows(s3::read_stopped(*store, "SELECT * FROM subathon_clock_checkpoint", 2),
                        {slot_row(after.token, after.configuration, 2, 2, 0, 0)},
                        row + ": the slot follows");
        // r5: one root at revision r+1, ordinal 0, keyed by the operation that moved the
        // head, its document over (before, after) with counters g, r, g+1, r+1.
        const auto scope = QByteArray::fromStdString(family_.closure->operation.operation_scope);
        const auto ref = QByteArray::fromStdString(family_.closure->operation.operation_ref);
        auto evidence = old.evidence;
        evidence.append(root_row(2, after.token, after.configuration, scope, ref,
                                 root_document(scope, ref, before.token, after.token,
                                               {1, 1, 2, 2})));
        s3::expect_rows(s3::read_stopped(
                            *store,
                            "SELECT * FROM subathon_clock_evidence ORDER BY revision,ordinal", 8),
                        evidence, row + ": one root is appended");
    }

#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // H1-c: on a slotless upgraded store the head statement aborts through
    // subathon_clock_head_update (867.3 point 2); nothing changes; the writer is reusable.
    void aborts(bool live, const QString &row) {
        const auto store = family_.store(family_.u22, std::nullopt);
        const auto old = cut(*store);
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                row + ": open the slotless store");
        const auto o = attempt(writer, [&](const auto &s) {
            return live ? family_.resolve_live(s) : family_.resolve_port(s);
        });
        require(!o.returned && o.result.transaction == TransactionOutcome::rolled_back &&
                    o.result.error == WorkError::sql_failure,
                row + ": the statement aborts with sql_failure" + describe(o));
        expect_reusable(writer);
        s3::shutdown_writer(writer);
        require(cut(*store) == old, row + ": nothing changes");
    }

    // RF rows: r5 refuses before any write. These rows observe that the unit is refused inside
    // the stage (it never returns to COMMIT), rolled back with nothing changed; the ordering
    // inside the unit is left to the implementation's code review (R949T-3).
    void refuses(Seed seed, WorkError error, const QString &row) {
        const auto store = family_.store(family_.u22, seed);
        const auto old = cut(*store);
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                row + ": open the edited store");
        const auto o = attempt(writer, [&](const auto &s) { return family_.resolve_live(s); });
        require(!o.returned && o.result.transaction == TransactionOutcome::rolled_back &&
                    o.result.error == error,
                row + ": refused inside the unit, not at COMMIT" + describe(o));
        expect_reusable(writer);
        s3::shutdown_writer(writer);
        require(cut(*store) == old, row + ": nothing changes");
    }

    // A slotted store after a committed live resolution (H1-a2), for the replay rows, with the
    // head tokens before and after it.
    struct Resolved {
        Owned store;
        QByteArray before, after;
    };
    Resolved resolved_store() {
        auto store = family_.store(family_.u22);
        const auto before = head_of(*store).token;
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                "FN/IN-a: open the slotted store");
        const auto o = attempt(writer, [&](const auto &s) { return family_.resolve_live(s); });
        s3::shutdown_writer(writer);
        require(o.result.transaction == TransactionOutcome::committed,
                "FN/IN-a precondition: H1-a2 commits" + describe(o));
        const auto after = head_of(*store).token;
        return {std::move(store), before, after};
    }

    // The replay on an edited stopped store refuses before disclosure: {rolled_back,
    // sql_failure}, nothing changes and the writer is reusable.
    void replay_refused(const s3::DisposableFile &store, const QString &row) {
        const auto old = cut(store);
        SqliteWriter writer;
        require(writer.open(store.path(), finance::limits()) == StorageError::none,
                row + ": reopen");
        const auto o = attempt(writer, [&](const auto &s) { return family_.resolve_live(s); });
        require(!o.returned && o.result.transaction == TransactionOutcome::rolled_back &&
                    o.result.error == WorkError::sql_failure,
                row + ": the fence refuses the replay" + describe(o));
        expect_reusable(writer);
        s3::shutdown_writer(writer);
        require(cut(store) == old, row + ": nothing changes");
    }
#endif

    // H2-a and H2-d: the refund acceptance commits, the slot follows to S(2,2) with Main =
    // Grace = 0 (the fixture's {Finished, Main, 0, 0}; the finished outcome leaves the time
    // effect unapplied) and one root keyed by the refund operation is appended at revision 2.
    // Coverage limit (949.2): as H1-a, the applied-time outcome belongs to #1134.
    void accepts(const Owned &base, bool live, const QString &row) {
        const auto store = refunds_.store(base);
        const auto before = head_of(*store);
        const auto old = cut(*store);
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                row + ": open the slotted store");
        const auto o = attempt(writer, [&](const auto &s) {
            return live ? refunds_.accept_live(s) : refunds_.accept_port(s);
        });
        s3::shutdown_writer(writer);
        require(o.result.transaction == TransactionOutcome::committed &&
                    o.result.error == WorkError::none,
                row + ": the refund acceptance commits" + describe(o));
        const auto *record = std::get_if<FinancialRefundRecord>(&o.reply->record);
        require(o.reply->disposition == finance::D::applied && record && record->timer &&
                    record->timer->disposition == finance::TD::finished,
                row + ": applied with the finished time outcome");
        const auto after = head_of(*store);
        require(after.token != before.token &&
                    after.token == QByteArray::fromStdString(record->application.after.token),
                row + ": the head is the refund's after-state");
        require(after.main == 0 && after.grace == 0,
                row + ": the after-state keeps the fixture's Main 0 and Grace 0");
        s3::expect_rows(s3::read_stopped(*store, "SELECT * FROM subathon_clock_checkpoint", 2),
                        {slot_row(after.token, after.configuration, 2, 2, 0, 0)},
                        row + ": the slot follows");
        const auto scope = QByteArray::fromStdString(refunds_.refund->operation.operation_scope);
        const auto ref = QByteArray::fromStdString(refunds_.refund->operation.operation_ref);
        auto evidence = old.evidence;
        evidence.append(root_row(2, after.token, after.configuration, scope, ref,
                                 root_document(scope, ref, before.token, after.token,
                                               {1, 1, 2, 2})));
        s3::expect_rows(s3::read_stopped(
                            *store,
                            "SELECT * FROM subathon_clock_evidence ORDER BY revision,ordinal", 8),
                        evidence, row + ": one root is appended");
    }

#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // H2-c: on a slotless upgraded store the acceptance's head statement aborts through
    // subathon_clock_head_update (867.3 point 2): rolled back, nothing changes, writer reusable.
    void refund_aborts(bool live, const QString &row) {
        const auto store = refunds_.store(refunds_.u22, std::nullopt);
        const auto old = refund_cut(*store);
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                row + ": open the slotless store");
        const auto o = attempt(writer, [&](const auto &s) {
            return live ? refunds_.accept_live(s) : refunds_.accept_port(s);
        });
        require(!o.returned && o.result.transaction == TransactionOutcome::rolled_back &&
                    o.result.error == WorkError::sql_failure,
                row + ": the statement aborts with sql_failure" + describe(o));
        expect_reusable(writer);
        s3::shutdown_writer(writer);
        require(refund_cut(*store) == old, row + ": nothing changes");
    }

    // H2-r: exactly one same-session readback of the refund's follow, before COMMIT, observed
    // through the acceptance path. The durable slot and root cannot tell a follow with a readback
    // from one without (R949T2-1), so the observation itself is the witness. Its joined row is
    // the r5 after-cut (sqlite_clock_follow.cpp:15-30 column order; H2-a's expected slot and root
    // through s3::joined_row, structural_fixture.hpp:106-111); its closure is the refund's typed
    // #312 record: the refund operation, the head it moved from and to, Main = Grace = 0, and the
    // two reversal occurrences of RefundFamily::quote (score: ordinal 2, cumulative 40,
    // increment -40; whole count: ordinal 3, cumulative 0, increment 0). T2 correction 2: the sign
    // comes from sqlite-application-bundle-v1.md:210, "each link.requested_increment equals
    // `-(new cumulative - previous)`" (live::link's prior - cumulative is consistent).
    void readback_witness() {
        const auto store = refunds_.store(refunds_.u22);
        const auto before = head_of(*store);
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                "H2-r: open the slotted store");
        (void)sd::take_clock_financial_readbacks();
        const auto o = attempt(writer, [&](const auto &s) { return refunds_.accept_live(s); });
        s3::shutdown_writer(writer);
        const auto seen = sd::take_clock_financial_readbacks();
        require(seen.size() == 1,
                QString("H2-r: exactly one same-session readback, got %1").arg(seen.size()) +
                    describe(o));
        require(o.result.transaction == TransactionOutcome::committed &&
                    o.result.error == WorkError::none,
                "H2-r: the refund acceptance commits" + describe(o));
        const auto &r = seen.front();
        const auto &op = refunds_.refund->operation;
        const auto same = [](const ApplicationOperationKey &a, const ApplicationOperationKey &b) {
            return a.operation_scope == b.operation_scope && a.operation_ref == b.operation_ref;
        };
        require(same(r.operation, op) && same(r.closure.intent.operation, op),
                "H2-r: the readback follows the refund operation");
        const auto after = head_of(*store);
        const auto scope = QByteArray::fromStdString(op.operation_scope);
        const auto ref = QByteArray::fromStdString(op.operation_ref);
        const auto slot = slot_row(after.token, after.configuration, 2, 2, 0, 0);
        const auto root = root_row(2, after.token, after.configuration, scope, ref,
                                   root_document(scope, ref, before.token, after.token,
                                                 {1, 1, 2, 2}));
        s3::expect_row(r.joined, s3::joined_row(after.token, slot, root),
                       "H2-r: the joined row is the followed cut");
        const auto &c = r.closure;
        require(QByteArray::fromStdString(c.persisted_head.token) == before.token &&
                    QByteArray::fromStdString(c.after.token) == after.token &&
                    c.after.timer.main_remaining_ms == 0 && c.after.timer.grace_remaining_ms == 0,
                "H2-r: the closure moves the checked head to the committed after-state");
        require(c.reversals.size() == 2 && c.reversals[0].request_ordinal == 2 &&
                    c.reversals[0].cumulative == 40 && c.reversals[0].requested_increment == -40 &&
                    c.reversals[1].request_ordinal == 3 && c.reversals[1].cumulative == 0 &&
                    c.reversals[1].requested_increment == 0,
                "H2-r: the closure carries the quote's two reversal occurrences");
    }

    // IN probes (R949I-1, advisor 949.4), #834's P3 shape (w2_w4_probe_tests.cpp:255-272): a
    // consistent offline rewrite of the slot document's installation and of the root at
    // `revision` to "Z". The slot and root still agree, so only the typed check refuses:
    // #834 correction 03 (PR #1003 "Installation": checked against the typed bound installation
    // wherever the bound operation scope carries it in typed form). The commands carry
    // principal.installation_ref "install". Precedents: the retained-result fence with the
    // typed installation (application_service.cpp:1170, historical()), the fresh applied record
    // (:1623) and Review after staging (contribution_review_operation.hpp:371).
    static void rewrite_installation(const s3::DisposableFile &store, qint64 revision) {
        const auto z = QByteArray::fromHex("00" "00000001" "5a") + slot_document.sliced(12);
        detached(store.path(), [&](QSqlQuery &q) {
            require(q.prepare("UPDATE subathon_clock_checkpoint SET document=? WHERE singleton=1") &&
                        (q.addBindValue(z), q.exec()) && q.numRowsAffected() == 1,
                    "IN: rewrite the slot document's installation to Z");
            require(q.prepare("UPDATE subathon_clock_evidence SET installation_ref=X'5A' "
                              "WHERE revision=? AND ordinal=0") &&
                        (q.addBindValue(revision), q.exec()) && q.numRowsAffected() == 1,
                    "IN: rewrite the root's installation to Z");
        });
    }

    // IN-b/IN-c: the fresh writer follows and then refuses inside the unit: {rolled_back,
    // sql_failure}, not returned, nothing changes, the writer is reusable.
    template <class Stage, class Read>
    void refused_installation(const s3::DisposableFile &store, Stage stage, Read read,
                              const QString &row) {
        const auto old = read(store);
        SqliteWriter writer;
        require(writer.open(store.path(), finance::limits()) == StorageError::none,
                row + ": open the rewritten store");
        const auto o = attempt(writer, stage);
        require(!o.returned && o.result.transaction == TransactionOutcome::rolled_back &&
                    o.result.error == WorkError::sql_failure,
                row + ": the typed installation refuses the unit" + describe(o));
        expect_reusable(writer);
        s3::shutdown_writer(writer);
        require(read(store) == old, row + ": nothing changes");
    }

    // #1139: a slotted store after a committed H2 acceptance through `live` or the port caller
    // (H2-a2 / H2-a1), with the head tokens before and after it. The replay rows use the same
    // caller, so each replay differs from the retained command in nothing.
    Resolved accepted_store(bool live, const QString &row) {
        auto store = refunds_.store(refunds_.u22);
        const auto before = head_of(*store).token;
        SqliteWriter writer;
        require(writer.open(store->path(), finance::limits()) == StorageError::none,
                row + ": open the slotted store");
        const auto o = attempt(writer, [&](const auto &s) {
            return live ? refunds_.accept_live(s) : refunds_.accept_port(s);
        });
        s3::shutdown_writer(writer);
        require(o.result.transaction == TransactionOutcome::committed && o.reply &&
                    o.reply->disposition == finance::D::applied,
                row + " precondition: the first acceptance commits" + describe(o));
        const auto after = head_of(*store).token;
        return {std::move(store), before, after};
    }

    // One replay of the same refund command through the same caller, on a stopped store.
    Outcome replay_refund(const s3::DisposableFile &store, bool live, const QString &row) {
        SqliteWriter writer;
        require(writer.open(store.path(), finance::limits()) == StorageError::none,
                row + ": reopen");
        const auto o = attempt(writer, [&](const auto &s) {
            return live ? refunds_.accept_live(s) : refunds_.accept_port(s);
        });
        expect_reusable(writer);
        s3::shutdown_writer(writer);
        return o;
    }

    // RP-c (FN-1's shape): the replay over its own matching root is `existing`, returns the
    // retained refund (its operation, the head it moved from and the after-state it moved to,
    // read on the stopped store before the replay) and writes nothing.
    void refund_replays(bool live, const QString &row) {
        const auto accepted = accepted_store(live, row);
        const auto old = refund_cut(*accepted.store);
        const auto o = replay_refund(*accepted.store, live, row);
        require(o.result.transaction == TransactionOutcome::committed &&
                    o.result.error == WorkError::none && o.reply &&
                    o.reply->disposition == finance::D::existing,
                row + ": the replay is existing" + describe(o));
        const auto *record = std::get_if<FinancialRefundRecord>(&o.reply->record);
        require(record != nullptr, row + ": the replay carries the retained refund");
        const auto &op = refunds_.refund->operation;
        const auto &app = record->application;
        require(app.intent.operation.operation_scope == op.operation_scope &&
                    app.intent.operation.operation_ref == op.operation_ref &&
                    QByteArray::fromStdString(app.persisted_head.token) == accepted.before &&
                    QByteArray::fromStdString(app.after.token) == accepted.after,
                row + ": the retained refund's operation, before and after tokens");
        require(refund_cut(*accepted.store) == old, row + ": the replay writes nothing");
    }

    // RP-e and RP-i: the replay on an edited stopped store refuses before disclosure with the
    // fence's own refusal (PR #1003 "Closure fence": "known rollback, {rolled_back,
    // sql_failure}, no failure detail"; FN-3/IN-a's replay_refused above): not returned,
    // nothing changes, the writer is reusable.
    void refund_replay_refused(const s3::DisposableFile &store, bool live, const QString &row) {
        const auto old = refund_cut(store);
        const auto o = replay_refund(store, live, row);
        require(!o.returned && o.result.transaction == TransactionOutcome::rolled_back &&
                    o.result.error == WorkError::sql_failure,
                row + ": the fence refuses the replay" + describe(o));
        require(refund_cut(store) == old, row + ": nothing changes");
    }

    // RP-e (FN-3's shape): the refund's own root (revision 2, keyed by the refund operation) is
    // still found by its key, but its document's BEFORE ref is the after token, so it no longer
    // echoes the retained refund's before-state. Everything else stays coherent as in FN-3: the
    // after ref, scope, ref and counters (1,1,2,2) still match the slot and the row, and the
    // installation stays "install", so only the echo comparison can refuse.
    void refund_non_echoing(bool live, const QString &row) {
        const auto accepted = accepted_store(live, row);
        const auto scope = QByteArray::fromStdString(refunds_.refund->operation.operation_scope);
        const auto ref = QByteArray::fromStdString(refunds_.refund->operation.operation_ref);
        const auto wrong = root_document(scope, ref, accepted.after, accepted.after, {1, 1, 2, 2});
        require(wrong != root_document(scope, ref, accepted.before, accepted.after, {1, 1, 2, 2}),
                row + ": the edited document differs from the echoing one");
        detached(accepted.store->path(), [&](QSqlQuery &q) {
            require(q.prepare("UPDATE subathon_clock_evidence SET document=? "
                              "WHERE revision=2 AND ordinal=0") &&
                        (q.addBindValue(wrong), q.exec()) && q.numRowsAffected() == 1,
                    row + ": replace the own root's document");
        });
        refund_replay_refused(*accepted.store, live, row);
    }

    // RP-i (IN-a's shape): the refund's own root and the slot rewritten consistently to
    // installation Z; the replay's typed principal.installation_ref stays "install". Root and
    // slot still agree and the document still echoes, so only the typed check refuses
    // (#834 correction 03, PR #1003 "Installation"; precedent historical(),
    // application_service.cpp:1170). The command's own installation cannot carry the mismatch:
    // refund_identity binds the principal (sqlite_financial_refunds.cpp:189-194, :296), so an
    // edited command is an identity_conflict before any fence.
    void refund_untyped_installation(bool live, const QString &row) {
        const auto accepted = accepted_store(live, row);
        rewrite_installation(*accepted.store, 2);
        refund_replay_refused(*accepted.store, live, row);
    }

    // RP-d (C1139T-1): RP-e's store, but the fixture authority denies disclosure for the
    // replay. PR #1003 "Closure fence" (PR body l.64) runs the fence "after the successful
    // lookup and before disclosure", so the replay is the fence's refusal, {rolled_back,
    // sql_failure} with no reply, not denied_disclosure. Single fault relative to RP-e: only
    // `disclosure` changes, and only around the replay; both callers read the same flag
    // (accept_port passes fin->file.authority, accept_live wraps it in ScopedAuthority).
    void refund_non_echoing_undisclosed(bool live, const QString &row) {
        const auto accepted = accepted_store(live, row);
        const auto scope = QByteArray::fromStdString(refunds_.refund->operation.operation_scope);
        const auto ref = QByteArray::fromStdString(refunds_.refund->operation.operation_ref);
        const auto wrong = root_document(scope, ref, accepted.after, accepted.after, {1, 1, 2, 2});
        require(wrong != root_document(scope, ref, accepted.before, accepted.after, {1, 1, 2, 2}),
                row + ": the edited document differs from the echoing one");
        detached(accepted.store->path(), [&](QSqlQuery &q) {
            require(q.prepare("UPDATE subathon_clock_evidence SET document=? "
                              "WHERE revision=2 AND ordinal=0") &&
                        (q.addBindValue(wrong), q.exec()) && q.numRowsAffected() == 1,
                    row + ": replace the own root's document");
        });
        auto &authority = refunds_.fin->file.authority;
        require(authority.disclosure, row + " precondition: the fixture discloses by default");
        // Restores the shared fixture flag on every exit, including a failed require.
        struct Undisclosed {
            bool &flag;
            ~Undisclosed() { flag = true; }
        } undisclosed{authority.disclosure};
        authority.disclosure = false;
        refund_replay_refused(*accepted.store, live, row);
    }

    // RP-h (C1139I-1): a later refund on the same payment moves the head, then the first refund
    // replays. PR #1003 "Closure fence": the own root "must echo it exactly", the retained
    // record, so the fence is given the retained before- and after-state, not the current
    // head. Oracle as RP-c: existing, the retained operation, before and after tokens, and no
    // writes by the replay.
    void refund_replays_after_head_move(bool live, const QString &row) {
        const auto accepted = accepted_store(live, row);
        {
            SqliteWriter writer;
            require(writer.open(accepted.store->path(), finance::limits()) == StorageError::none,
                    row + ": reopen for the second refund");
            const auto o =
                attempt(writer, [&](const auto &s) { return refunds_.accept_second(s, live); });
            s3::shutdown_writer(writer);
            require(o.result.transaction == TransactionOutcome::committed && o.reply &&
                        o.reply->disposition == finance::D::applied,
                    row + " precondition: the second refund commits" + describe(o));
        }
        require(head_of(*accepted.store).token != accepted.after,
                row + " precondition: the head moved past the first refund's after-state");
        const auto old = refund_cut(*accepted.store);
        const auto o = replay_refund(*accepted.store, live, row);
        require(o.result.transaction == TransactionOutcome::committed &&
                    o.result.error == WorkError::none && o.reply &&
                    o.reply->disposition == finance::D::existing,
                row + ": the replay is existing" + describe(o));
        const auto *record = std::get_if<FinancialRefundRecord>(&o.reply->record);
        require(record != nullptr, row + ": the replay carries the retained refund");
        const auto &op = refunds_.refund->operation;
        const auto &app = record->application;
        require(app.intent.operation.operation_scope == op.operation_scope &&
                    app.intent.operation.operation_ref == op.operation_ref &&
                    QByteArray::fromStdString(app.persisted_head.token) == accepted.before &&
                    QByteArray::fromStdString(app.after.token) == accepted.after,
                row + ": the retained refund's operation, before and after tokens");
        require(refund_cut(*accepted.store) == old, row + ": the replay writes nothing");
    }
#endif

  private slots:
    void initTestCase() {
        s3::check([this] {
            // The root encoder reproduces the reviewed literals (structural_fixture.hpp:61-67).
            require(root_document("S", "J", "A", "A", {0, 0, 1, 1}) == s3::seed_root &&
                        root_document("S", "Q", "A", "B", {1, 1, 2, 2}) == s3::applied_root,
                    "The independent root encoder matches the reviewed literals");
            // 949.4: only the installation field differs from the reviewed slot bytes.
            require(slot_document.first(12) == QByteArray::fromHex("0000000007696e7374616c6c") &&
                        s3::slot_document.first(6) == QByteArray::fromHex("000000000149") &&
                        slot_document.sliced(12) == s3::slot_document.sliced(6),
                    "The revised slot document changes only the installation field");
            family_.build();
            refunds_.build();
            // #1005: the empty heads at v22 and v23 by the shipped advances, or at version 3.
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
            e25_ = empty_store();
            empty_report_ = advance_domain(*e25_);
#else
            e22_ = empty_store();
            e23_ = copy_of(*e22_);
            advance_v23(*e23_);
#endif
        });
    }

    void governingHeads() {
        s3::check([this] {
            // Each #1005 store is governing at its head (storage_035 head(): 22 and 23 by their
            // witnesses, the domain list's by the history, with DDL refused before any SQL).
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
            s3::expect_current(family_.advance_report, 3, 2);
            s3::expect_current(refunds_.advance_report, 3, 2);
            s3::expect_current(empty_report_, 3, 2);
            const std::pair<int, qint32> heads[] = {{u24, 2}, {e25, 3}, {u25, 3}};
#else
            const std::pair<int, qint32> heads[] = {{e22, 22}, {u22, 22}, {e23, 23}, {u23, 23}};
#endif
            for (const auto &[store, head] : heads) {
                const auto copy = governing_copy(store);
                SqliteWriter governed;
                require(governed.open(copy->path(), s3::setup_profile) == StorageError::none &&
                            s35::head(governed) == head,
                        QString("#1005: store %1 is governing at head %2").arg(store).arg(head));
                s3::shutdown_writer(governed);
            }
        });
    }

    void init() { qt_test_support::fail_on_sql_warnings(); }

#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    void h1a1PortCallerFollowsAtV22() {
        s3::check([this] { follows(family_.u22, false, "H1-a1"); });
    }
    void h1a2LiveCallerFollowsAtV22() {
        s3::check([this] { follows(family_.u22, true, "H1-a2"); });
    }
    void h1d23LiveCallerFollowsAtV23() {
        s3::check([this] { follows(family_.u23, true, "H1-d23"); });
    }
#else
    void h1FromOverlay() {
        s3::check([this] {
            auto store = copy_of(*family_.u24);
            s3::expect_current(advance_domain(*store), 3, 1);
            follows(store, true, "H1 from v37");
        });
    }
    void h1d25LiveCallerFollowsAtV25() {
        s3::check([this] { follows(family_.u25, true, "H1-d25"); });
    }
#endif

#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // H1-b (867.1, v22 schema): the writer's own head statement
    // (sqlite_financial_refunds.cpp:1666) without the slot CAS passes the head trigger but
    // fails the deferred slot FK at COMMIT: sql_failure, nothing changes, the writer is reusable.
    void h1bUnfollowedHeadMoveFailsAtCommit() {
        s3::check([this] {
            const auto store = family_.store(family_.u22);
            const auto old = cut(*store);
            const auto token = head_of(*store).token;
            const auto other = s3::read_stopped(*store, "SELECT token FROM subathon_app_states", 64);
            require(other.size() > 1, "H1-b: the store holds an earlier state");
            const auto target = other[0][0] == token ? other[1][0] : other[0][0];
            SqliteWriter writer;
            require(writer.open(store->path(), finance::limits()) == StorageError::none,
                    "H1-b: open the slotted store");
            const auto o = attempt(writer, [&](const auto &s) {
                (void)s.execute(
                    {"UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?",
                     {target, blob(token)}});
                return FinancialWorkReply{};
            });
            require(o.returned && o.result.transaction == TransactionOutcome::rolled_back &&
                        o.result.error == WorkError::sql_failure,
                    "H1-b: COMMIT fails with sql_failure" + describe(o));
            expect_reusable(writer);
            s3::shutdown_writer(writer);
            require(cut(*store) == old, "H1-b: nothing changes");
        });
    }

    void h1c1PortCallerAbortsWithoutSlot() {
        s3::check([this] { aborts(false, "H1-c1"); });
    }
    void h1c2LiveCallerAbortsWithoutSlot() {
        s3::check([this] { aborts(true, "H1-c2"); });
    }

    // FN-1 (r5 closure fence, 949.1 Q5): the same command replays as `existing` over its own
    // matching root and writes nothing.
    void fn1MatchingRootReplays() {
        s3::check([this] {
            const auto resolved = resolved_store();
            const auto &store = resolved.store;
            const auto old = cut(*store);
            SqliteWriter writer;
            require(writer.open(store->path(), finance::limits()) == StorageError::none,
                    "FN-1: reopen");
            const auto o = attempt(writer, [&](const auto &s) { return family_.resolve_live(s); });
            s3::shutdown_writer(writer);
            require(o.result.transaction == TransactionOutcome::committed && o.reply &&
                        o.reply->disposition == finance::D::existing,
                    "FN-1: the replay is existing" + describe(o));
            require(cut(*store) == old, "FN-1: the replay writes nothing");
        });
    }

    // FN-2: the own root relabelled (another operation ref) can no longer be found by its key;
    // the replay refuses before disclosure.
    void fn2RelabelledRootRefusesReplay() {
        s3::check([this] {
            const auto resolved = resolved_store();
            alter(*resolved.store,
                  "UPDATE subathon_clock_evidence SET operation_ref=X'72656c6162656c' "
                  "WHERE revision=2 AND ordinal=0");
            replay_refused(*resolved.store, "FN-2");
        });
    }

    // FN-3 (R949T-1, V949T-1): the own root is still found by its key but does not echo the
    // retained resolution. #949's criterion: the `existing` replay checks that the resolution's
    // own root echoes the retained result; r5's closure fence (PR #1003 "Closure fence"): the
    // record's own root "must echo it exactly". Only the document's BEFORE ref changes (to the
    // after token; independent encoder). The current cut stays coherent: the head is still the
    // resolution's after-state, the document's after ref, scope, ref and counters (1,1,2,2,
    // revision 2) still match the slot and the row (sqlite_clock_follow.cpp:300-314), and the
    // row keeps its key, base and configuration, so every FK stays valid. Only the comparison
    // with the retained resolution's before-state (:496) can refuse it.
    void fn3NonEchoingRootRefusesReplay() {
        s3::check([this] {
            const auto resolved = resolved_store();
            const auto scope = QByteArray::fromStdString(family_.closure->operation.operation_scope);
            const auto ref = QByteArray::fromStdString(family_.closure->operation.operation_ref);
            const auto wrong =
                root_document(scope, ref, resolved.after, resolved.after, {1, 1, 2, 2});
            require(wrong != root_document(scope, ref, resolved.before, resolved.after,
                                           {1, 1, 2, 2}),
                    "FN-3: the edited document differs from the echoing one");
            detached(resolved.store->path(), [&](QSqlQuery &q) {
                require(q.prepare("UPDATE subathon_clock_evidence SET document=? "
                                  "WHERE revision=2 AND ordinal=0") &&
                            (q.addBindValue(wrong), q.exec()) && q.numRowsAffected() == 1,
                        "FN-3: replace the own root's document");
            });
            replay_refused(*resolved.store, "FN-3");
        });
    }

    // RF-1..3 (r5): drift and a missing root fail the unit as sql_failure, counter exhaustion
    // as the writer's own resource_limit, each before any write (observed: inside the unit). RF-2 (correction 4): with
    // valid FKs the join (sqlite_clock_follow.cpp:24-28) cannot come back empty, so r5's "a slot
    // without its root refuses" is reached by the coherence check (:296-317): the joined root
    // is not the head's (its base is another state).
    void rf1DriftRefusesInsideUnit() {
        s3::check([this] { refuses({.main_drift = 1}, WorkError::sql_failure, "RF-1"); });
    }
    void rf2MissingRootRefusesInsideUnit() {
        s3::check([this] { refuses({.foreign_root = true}, WorkError::sql_failure, "RF-2"); });
    }
    void rf3ExhaustedCountersRefuseInsideUnit() {
        s3::check([this] { refuses({.exhausted = true}, WorkError::resource_limit, "RF-3"); });
    }

    void h2a1PortCallerFollowsAtV22() {
        s3::check([this] { accepts(refunds_.u22, false, "H2-a1"); });
    }
    void h2a2LiveCallerFollowsAtV22() {
        s3::check([this] { accepts(refunds_.u22, true, "H2-a2"); });
    }
    void h2d23LiveCallerFollowsAtV23() {
        s3::check([this] { accepts(refunds_.u23, true, "H2-d23"); });
    }
#else
    void h2FromOverlay() {
        s3::check([this] {
            auto store = copy_of(*refunds_.u24);
            s3::expect_current(advance_domain(*store), 3, 1);
            accepts(store, true, "H2 from v37");
        });
    }
    void h2d25LiveCallerFollowsAtV25() {
        s3::check([this] { accepts(refunds_.u25, true, "H2-d25"); });
    }
#endif
#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    void h2rLiveCallerReadsBackBeforeCommit() {
        s3::check([this] { readback_witness(); });
    }
    void h2c1PortCallerAbortsWithoutSlot() {
        s3::check([this] { refund_aborts(false, "H2-c1"); });
    }
    void h2c2LiveCallerAbortsWithoutSlot() {
        s3::check([this] { refund_aborts(true, "H2-c2"); });
    }

    // IN-a: the H1 replay over its own root, rewritten with the slot to installation Z after
    // H1-a2 committed, refuses before disclosure (the historical() precedent).
    void inaReplayRefusesUntypedInstallation() {
        s3::check([this] {
            const auto resolved = resolved_store();
            rewrite_installation(*resolved.store, 2);
            replay_refused(*resolved.store, "IN-a");
        });
    }
    // IN-b: the fresh H1 (live caller) on a slot and seed root rewritten to Z.
    void inbFreshResolutionRefusesUntypedInstallation() {
        s3::check([this] {
            const auto store = family_.store(family_.u22);
            rewrite_installation(*store, 1);
            refused_installation(
                *store, [&](const auto &s) { return family_.resolve_live(s); },
                [](const auto &f) { return cut(f); }, "IN-b");
        });
    }
    // IN-c: the fresh H2 (live caller) on a slot and seed root rewritten to Z.
    void incFreshAcceptanceRefusesUntypedInstallation() {
        s3::check([this] {
            const auto store = refunds_.store(refunds_.u22);
            rewrite_installation(*store, 1);
            refused_installation(
                *store, [&](const auto &s) { return refunds_.accept_live(s); },
                [](const auto &f) { return refund_cut(f); }, "IN-c");
        });
    }

    // #1139 H2 replay rows, each through both callers (the call's EffectSource alternatives).
    void rpcPortReplayReplaysRetainedRefund() {
        s3::check([this] { refund_replays(false, "RP-c1"); });
    }
    void rpcLiveReplayReplaysRetainedRefund() {
        s3::check([this] { refund_replays(true, "RP-c2"); });
    }
    void rpePortReplayRefusesNonEchoingRoot() {
        s3::check([this] { refund_non_echoing(false, "RP-e1"); });
    }
    void rpeLiveReplayRefusesNonEchoingRoot() {
        s3::check([this] { refund_non_echoing(true, "RP-e2"); });
    }
    void rpiPortReplayRefusesUntypedInstallation() {
        s3::check([this] { refund_untyped_installation(false, "RP-i1"); });
    }
    void rpiLiveReplayRefusesUntypedInstallation() {
        s3::check([this] { refund_untyped_installation(true, "RP-i2"); });
    }
    void rpdPortReplayFencesBeforeDisclosure() {
        s3::check([this] { refund_non_echoing_undisclosed(false, "RP-d1"); });
    }
    void rpdLiveReplayFencesBeforeDisclosure() {
        s3::check([this] { refund_non_echoing_undisclosed(true, "RP-d2"); });
    }
    void rphPortReplayAfterHeadMove() {
        s3::check([this] { refund_replays_after_head_move(false, "RP-h1"); });
    }
    void rphLiveReplayAfterHeadMove() {
        s3::check([this] { refund_replays_after_head_move(true, "RP-h2"); });
    }
#endif

    // #1005 G-i..G-iv (C1 l.47, rows (i)-(iv)): on every governing head the entry throws
    // exactly SqliteWorkFailure(invalid_statement), in place of inserted, already_present and
    // conflict, and writes no rows. Each row's single invalid input is the governing head; the
    // candidate passes validate_initial and its configuration is retained.
    void r1005GoverningHeadRefusesBeforeAnyWrite_data() {
        QTest::addColumn<int>("store");
        QTest::addColumn<bool>("different");
#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
        QTest::newRow("G-i v22 empty") << int(e22) << false;
        QTest::newRow("G-ii v22 occupied, equal") << int(u22) << false;
        QTest::newRow("G-ii v22 occupied, different") << int(u22) << true;
        QTest::newRow("G-iii v23 empty") << int(e23) << false;
        QTest::newRow("G-iii v23 occupied, equal") << int(u23) << false;
#else
        QTest::newRow("G-iv v24 occupied, equal") << int(u24) << false;
        QTest::newRow("G-iv v25 empty") << int(e25) << false;
        QTest::newRow("G-iv v25 occupied, equal") << int(u25) << false;
#endif
    }
    void r1005GoverningHeadRefusesBeforeAnyWrite() {
        QFETCH(int, store);
        QFETCH(bool, different);
        s3::check([&] {
            const auto copy = governing_copy(store);
            auto candidate = occupied(store) ? stored_state(*copy) : fresh_candidate;
            if (different)
                candidate.envelope.document.append('x');
            expect_initial(*copy, candidate, store, QTest::currentDataTag(),
                           WorkError::invalid_statement, std::nullopt);
        });
    }

#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // #1005 G-cur (C1 l.47 "before current()"; 832.40 Note A): the occupied v22 head's stored
    // state declares one balance more than it has, so Access::state fails it (bundle-v1 l.451,
    // group shape -> invalid_stored_data; the precondition shows read_state trips on it). The
    // entry still throws invalid_statement: the head check comes before current().
    void r1005RefusalPrecedesCurrent() {
        s3::check([this] {
            const auto copy = governing_copy(u22);
            const auto candidate = stored_state(*copy);
            alter(*copy, "UPDATE subathon_app_states SET balance_count=balance_count+1 "
                         "WHERE token=(SELECT token FROM subathon_app_head)");
            std::optional<SqliteBundleStorageReason> read;
            SqliteWriter writer;
            require(writer.open(copy->path(), finance::limits()) == StorageError::none,
                    "G-cur: open the edited store");
            (void)qt_test_support::run_work(
                writer,
                [&read](SqliteWorkContext context) -> QVariant {
                    const auto s = context.begin();
                    try {
                        (void)SqliteApplicationBundleStore(s).read_state();
                    } catch (const SqliteBundleStorageFailure &e) {
                        read = e.reason();
                    }
                    return 1;
                },
                10000);
            s3::shutdown_writer(writer);
            require(read == SqliteBundleStorageReason::invalid_stored_data,
                    "G-cur precondition: current() fails on the stored state");
            expect_initial(*copy, candidate, u22, "G-cur", WorkError::invalid_statement,
                           std::nullopt);
        });
    }
#endif

    // #1005 G-val (C1 l.47, l.135-136): validate_initial keeps its place first. A candidate
    // whose only fault is time_debt_ms -1 fails with its existing input failure, invalid_state
    // (state scalar shape, bundle-v1 l.396-403; validate_initial, sqlite_application_bundle.cpp
    // l.200), not invalid_statement, on every governing head state.
    void r1005ValidateInitialPrecedesHeadCheck_data() {
        QTest::addColumn<int>("store");
#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
        QTest::newRow("G-val v22 empty") << int(e22);
        QTest::newRow("G-val v22 occupied") << int(u22);
        QTest::newRow("G-val v23 empty") << int(e23);
        QTest::newRow("G-val v23 occupied") << int(u23);
#else
        QTest::newRow("G-val v24 occupied") << int(u24);
        QTest::newRow("G-val v25 empty") << int(e25);
        QTest::newRow("G-val v25 occupied") << int(u25);
#endif
    }
    void r1005ValidateInitialPrecedesHeadCheck() {
        QFETCH(int, store);
        s3::check([&] {
            const auto copy = governing_copy(store);
            auto candidate = occupied(store) ? stored_state(*copy) : fresh_candidate;
            candidate.time_debt_ms = -1;
            expect_initial(*copy, candidate, store, QTest::currentDataTag(), std::nullopt,
                           SqliteBundleInputError::invalid_state);
        });
    }

#ifndef SUBATHON_SUCCESSOR_DOMAIN_LIST
    // #1005 G-int (C1 l.82-96; 1005.5, 1005.6 Q1): the only caller, the reference intake's
    // initial work, on a governing head without state: the empty v22 store with the owner's
    // identity and permission graph, seeded as session_installation_epoch_tests.cpp's
    // startup_case seeds them. With the rollback confirmed, the completion carries work.error
    // work_exception and outcome rolled_back, no value, anchor or refusal, and nothing stays.
    void r1005IntakeOnGoverningEmptyHeadRollsBack() {
        s3::check([this] {
            const auto copy = governing_copy(e22);
            {
                SqliteWriter writer;
                require(writer.open(copy->path(), account_sessions_fixture::limits()) ==
                            StorageError::none,
                        "G-int: open the empty v22 store");
                QString failure;
                const auto seeded = qt_test_support::run_work(
                    writer,
                    [&failure](SqliteWorkContext context) -> QVariant {
                        const auto s = context.begin();
                        try {
                            epoch::seed_identity(s, "AEO");
                            reference_authority_fixture::seed_graph(s);
                        } catch (const std::exception &e) {
                            failure = QString::fromUtf8(e.what());
                            throw;
                        }
                        s.commit();
                        return 1;
                    },
                    10000);
                s3::shutdown_writer(writer);
                require(seeded.transaction == TransactionOutcome::committed && failure.isEmpty(),
                        "G-int: the owner's identity and graph commit " + failure);
            }
            const auto old = cut(*copy);
            const auto configurations = [&copy] {
                return s3::read_stopped(*copy,
                                        "SELECT reference,document FROM "
                                        "subathon_retained_configurations ORDER BY reference",
                                        8);
            };
            const auto kept = configurations();
            ReferenceConfigurationArchive archive{intake::versions()};
            intake::Sampler sampler;
            sampler.next = ReferenceClockSample{100, 3000};
            intake::Entropy entropy;
            epoch::Clock clock;
            ReferenceIntake unit(archive, sampler, entropy, clock, intake::connector());
            std::optional<ReferenceInitialCompletion> out;
            auto work = unit.make_initial_work(
                {epoch::lookup(epoch::record('O')),
                 "C",
                 "a",
                 "L",
                 "O",
                 {core::TimerLifecycle::Active, core::CountdownPhase::Main, 120000, 120000, false}},
                [&out](ReferenceInitialCompletion c) { out = std::move(c); });
            SqliteWriter writer;
            require(writer.open(copy->path(), account_sessions_fixture::limits()) ==
                            StorageError::none &&
                        writer.enqueue_work(std::move(work.body), std::move(work.completion)) ==
                            StorageError::none,
                    "G-int: the writer admits the intake's initial work");
            require(QTest::qWaitFor([&out] { return out.has_value(); }, 10000),
                    "G-int: the intake completes");
            s3::shutdown_writer(writer);
            require(sampler.calls == 1, "G-int precondition: the intake passed the empty head "
                                        "and sampled the clock before the entry");
            require(out->work.error == WorkError::work_exception &&
                        out->work.transaction == TransactionOutcome::rolled_back &&
                        !out->work.value && !out->anchor && !out->refusal,
                    QString("G-int: work_exception and rolled_back, nothing else (error %1, "
                            "transaction %2)")
                        .arg(int(out->work.error))
                        .arg(int(out->work.transaction)));
            require(
                cut(*copy) == old && configurations() == kept &&
                    s3::read_stopped(*copy, "SELECT token FROM subathon_app_states", 2).isEmpty(),
                "G-int: no head, state or configuration stays");
        });
    }
#endif
};

QTEST_GUILESS_MAIN(Storage003HeadWritersTests)
#include "head_writers_tests.moc"
