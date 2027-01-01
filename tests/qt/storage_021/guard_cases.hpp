// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #738: the cases of server_storage_021_guard. The guarded advance stands where the private v23
// rebuild stands in control_tests.cpp, negative_tests.cpp and the v23 rows of storage_047, from
// version 1 in two steps and from version 2 in one. The originals beside them keep what the guard
// answers differently: it stops its writer after an uncertain outcome and names a foreign thread.
#include "../storage_047/path_forms.hpp"
#include "../support/writer_connections.hpp"
#include "guard_stores.hpp"

namespace {
using At = MigrationCheckpoint;
using Outcome = TransactionOutcome;
using Reason = MigrationReason;
using Guard = s35::Fixture;
constexpr MigrationAdmission busy{StorageError::busy, Reason::busy};
const WriteBatch select_one{{"SELECT 1", {}}};

// A caller gives a writer, a cancellation and a completion, and no witness, hold or lease.
template <class... More>
constexpr bool callable =
    std::is_invocable_v<decltype(&enqueue_successor_advance), SqliteWriter &, V23Cancellation,
                        SqliteMigrationRunner::Completion, More...>;
template <class Access>
concept open_to_callers = requires(SqliteWriter &w) { Access::enqueue(w, {}, {}); };
static_assert(callable<> && !callable<V22PreOpenWitness> && !callable<Ops02UpdateHold> &&
              !callable<V23StoppedWriterLease> && !open_to_callers<SuccessorAdvanceAccess>);

using Probe = std::tuple<At, int, int>;
constexpr Probe begin{At::before_begin, 0, 0}, commit{At::before_commit, 3, 0};
// Every probe of an advance from `version`: one statement in version 2 and nine in version 3.
QList<Probe> whole_trace(int version) {
    QList<Probe> all{begin};
    for (const auto &[next, statements] : {std::pair{2, 1}, {3, 9}}) {
        for (int i = 1; next > version && i <= statements; ++i)
            all.append({At::before_statement, next, i});
        if (next > version)
            all.append({At::before_history, next, statements});
    }
    return all << commit;
}

struct Hooks {
    bool cancel = false; // at the last probe
    std::function<void(SuccessorMeterReading)> inside{};
    std::function<void()> after_commit{};
};
// Runs the guarded advance with its literal trace up to `last`, its outcome and its one delivery.
MigrationResult run_guard(Store &s, const Probe &last, Outcome outcome, Reason reason,
                          Hooks hooks = {}) {
    QList<Probe> trace;
    int deliveries = 0;
    const auto probe = [&](const MigrationProgress &p) {
        trace.append({p.checkpoint, p.version, int(p.statement)});
        const bool stop = hooks.cancel && trace.last() == last;
        require(!stop || domain::contents(s.path()) == s.before.tables,
                "No other connection sees a step before the commit");
        return stop;
    };
    auto r = s35::advance(s.writer, hooks.inside,
                          {probe, [&](const auto &) { ++deliveries; }, hooks.after_commit});
    QCoreApplication::processEvents();
    const auto all = whole_trace(s.version);
    require(all.contains(last) && trace == all.first(all.indexOf(last) + 1) && deliveries == 1,
            "Every probe in order up to the last one, and one delivery");
    require(r.work.transaction == outcome && r.reason == reason &&
                (reason == Reason::none || (!r.report && !r.work.value)),
            QString("Outcome %1 and reason %2").arg(int(r.work.transaction)).arg(int(r.reason)));
    return r;
}
// The stopped store is version 3: every earlier row, and the three new tables empty.
void expect_third(const QString &path, domain::Tables tables) {
    for (const auto *table : {"fixture_domain_a", "fixture_domain_b", "fixture_domain_c"})
        tables[table] = {};
    require(domain::contents(path) == tables, "Every earlier row and three new empty tables");
    domain::require_version(path, 3);
}
void fresh_open(const QString &path, StorageError expected) {
    SqliteWriter writer;
    open(writer, path, expected);
    shutdown_writer(writer);
}
void expect_forms(const QString &path, StorageError same) {
    storage_047_forms::expect_each(storage_047_forms::same_file(path), same, setup_profile);
    const QTemporaryDir other;
    fresh_open(other.filePath("other.sqlite"), StorageError::none);
}
void expect_w1_refusal(SqliteWriter &writer) {
    require(attempt_w1(writer) == decltype(attempt_w1(writer)){WorkError::invalid_statement},
            "W1 refuses a store that already has rows");
}

void require_frameless_wal(const QString &path) {
    const auto wal = wal_bytes(path);
    require(wal.isEmpty() || wal.size() == 32, "WAL is empty or contains only its header");
}
void cancelled(int from, const Probe &at) {
    Store s(from);
    run_guard(s, at, Outcome::rolled_back, Reason::cancelled, {true});
    require_frameless_wal(s.path());
    s.unchanged();
    {
        const auto lease = V23RebuildAccess::acquire(s.writer);
        require(s.writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                        StorageError::busy &&
                    !ContributionReviewWriterAccess::acquire(s.writer),
                "The idle owner gives its reservation, which excludes work and Review");
    }
    require_restored_owner(s.writer, s.settings);
    s.stop();
    domain::require_version(s.path(), from);
}

// The real COMMIT or ROLLBACK loses its acknowledgement, and the guard stops its writer.
void lose_answer(Store &s, bool lost_commit, Hooks hooks = {}) {
    using subathon::server::testing::SqliteWriterWorkAccess,
        subathon::server::testing::WorkControlFault;
    const auto connections = qt_test_support::writer_connections();
    require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                s.writer, lost_commit
                              ? WorkControlFault::lose_next_commit_ack
                              : WorkControlFault::lose_next_rollback_ack) == StorageError::none,
            "Arm one lost acknowledgement");
    run_guard(s, commit, Outcome::outcome_unknown, Reason::uncertain_outcome, std::move(hooks));
    require(qt_test_support::writer_connections() == connections - 1 &&
                s.writer.enqueue(select_one, [](auto) {}) == StorageError::shutting_down,
            "The connection is closed and the writer stops");
}
void uncertain(int from, bool lost_commit) {
    Store s(from);
    lose_answer(s, lost_commit, {!lost_commit});
    shutdown_writer(s.writer);
    s.file.restart(); // with its sidecars, as a new process finds it
    SqliteWriter reopened;
    open(reopened, s.path());
    require_restored_owner(reopened, s.settings);
    shutdown_writer(reopened);
    if (lost_commit)
        return expect_third(s.path(), s.before.tables);
    require(domain::contents(s.path()) == s.before.tables, "The rollback left every row");
    domain::require_version(s.path(), from);
}

// Neither a foreign thread nor a request without a completion is admitted. The same request then
// runs on the unchanged store.
void not_admitted(int from, bool foreign) {
    Store s(from);
    int calls = 0;
    const auto count = [&calls](const auto &...) { return ++calls > 0; };
    MigrationAdmission admission;
    const auto admit = [&] {
        admission = Guard::enqueue(s.writer, count,
                                   foreign ? SqliteMigrationRunner::Completion(count)
                                           : SqliteMigrationRunner::Completion{},
                                   count, count);
    };
    foreign ? std::thread(admit).join() : admit();
    expect_admission(admission, {foreign ? StorageError::wrong_thread : StorageError::invalid_work,
                                 Reason::none});
    QCoreApplication::processEvents();
    require(calls == 0, "No probe, no hook and no completion");
    s.unchanged();
    domain::advance(s.writer, s.path(), from);
}

// The open of a changed store refuses it before any work of the guard, the runner or a caller.
void refuse_changed(const DisposableFile &file, Reason reason) {
    const auto before = image(file.path());
    SqliteWriter writer;
    open(writer, file.path());
    int calls = 0;
    const auto body = [&calls](auto) { return QVariant(++calls); };
    const auto done = [&calls](const auto &...) { return ++calls > 0; };
    expect_admission(Guard::enqueue(writer, done, done), {StorageError::invalid_options, reason});
    expect_admission(SqliteMigrationRunner::enqueue(
                         writer, request(MigrationMode::advance, compiled_successor()), done),
                     {StorageError::invalid_options, reason});
    const auto idle = writer.run_idle_owner_work(body);
    require(idle.transaction == Outcome::not_started && idle.error == WorkError::protocol_error &&
                !idle.value && writer.enqueue_work(body, done) == StorageError::invalid_work &&
                writer.enqueue(select_one, done) == StorageError::invalid_batch,
            "Neither idle work, work nor a batch runs");
    QCoreApplication::processEvents();
    require(calls == 0, "No call");
    shutdown_writer(writer);
    require(image(file.path()) == before, "The stopped store is unchanged");
}
// One change of the stopped store: the last ordinal, one byte of its digest, a row past the list,
// the next row with one wrong byte or one more object.
enum class Change { ordinal, digest, past, forged, object };
void changed(int version, Change change) {
    DisposableFile file;
    master(Kind::bare, version).copy_to(file);
    auto expected = image(file.path());
    if (change == Change::past)
        expected.history.append({integer(version + 1), "unknown-future-head", QByteArray(32, 0)});
    if (change == Change::forged)
        expected.history = domain::history(version + 1);
    auto &last = expected.history.last();
    if (change == Change::ordinal)
        last[0] = integer(version + 1);
    if (change == Change::digest || change == Change::forged) {
        auto digest = last[2].toByteArray();
        digest[0] = char(digest.at(0) ^ 1);
        last[2] = digest;
    }
    {
        Observer db(file.path());
        if (change == Change::object)
            (void)db.rows("CREATE INDEX guard_extra ON subathon_receipts(event_type)");
        if (change == Change::ordinal || change == Change::digest)
            (void)db.rows(
                QString("DELETE FROM subathon_migration_history WHERE version=%1").arg(version));
        if (change != Change::object)
            (void)db.rows(QString("INSERT INTO subathon_migration_history VALUES(%1,'%2',X'%3')")
                              .arg(last[0].toInt())
                              .arg(last[1].toString(), last[2].toByteArray().toHex()));
    }
    auto actual = image(file.path());
    require(actual.schema.removeIf([](const auto &o) { return o[1] == "guard_extra"; }) ==
                    (change == Change::object) &&
                actual.schema == expected.schema && actual.history == expected.history &&
                actual.header == expected.header && actual.tables == expected.tables,
            "Exactly the one change");
    refuse_changed(file, change == Change::object ? Reason::schema_mismatch
                         : change == Change::past ? Reason::unsupported_version
                                                  : Reason::catalog_mismatch);
}

// Version 3 is current: a guarded advance verifies it, applies nothing and leaves it open. The
// public entry refuses before it looks at a writer.
void exact_advance() {
    Store s(3);
    expect_current(run_guard(s, commit, Outcome::committed, Reason::none), 3, 0);
    s.unchanged();
    require_restored_owner(s.writer, s.settings);
    SqliteWriter closed;
    for (auto *writer : {&closed, &s.writer})
        s35::refuse(s.path(), {StorageError::invalid_options, Reason::resource_limit},
                    [&](auto done) { return enqueue_successor_advance(*writer, {}, done); });
    s.stop();
}
// Every version governs when it reopens: foreign keys, no DDL, no W1. On the populated stores
// every port and every reader of the v23 controls answers as there.
void exact_reopen(int version) {
    Store s(version);
    require(s35::head(s.writer) == version, "The version governs and refuses DDL");
    committed_work(s.writer, [](const auto &session) {
        expect_rows(session.execute({"PRAGMA foreign_keys", {}}), {{integer(1)}},
                    "The reopen enables foreign keys");
        require(!CatalogWriterAccess::verified_v22(session) &&
                    !CatalogWriterAccess::verified_v23(session),
                "No version of format 1");
    });
    expect_w1_refusal(s.writer);
    s.unchanged();
    s.stop();
    domain::require_store(s.path(), version);
    DisposableFile populated;
    master(Kind::owning, version).copy_to(populated);
    expect_contents(populated.path(), Kind::owning);
    port_controls(populated, exact_rows(version));
}

// What a fence excludes from the admission of an advance until its completion returns, and what
// excludes an advance.
void exclusion(int from) {
    Store s(from);
    auto &w = s.writer;
    int batches = 0, bodies = 0, works = 0, advances = 0;
    const auto batch = [&](WriteResult r) { batches += r.error == StorageError::none ? 1 : 100; };
    const auto body = [&](SqliteWorkContext context) {
        ++bodies;
        context.begin().commit();
        return QVariant{};
    };
    const auto work = [&](auto) { ++works; };
    const auto advance_busy = [&] {
        expect_admission(Guard::enqueue(w, {}, [&](auto) { ++advances; }), busy);
    };
    const auto excluded = [&](WorkError idle) {
        const auto refused = w.run_idle_owner_work(body);
        require(refused.transaction == Outcome::not_started && refused.error == idle,
                QString("Idle work is refused with %1").arg(int(refused.error)));
        require(w.enqueue(select_one, batch) == StorageError::busy &&
                    w.enqueue_work(body, work) == StorageError::busy &&
                    !ContributionReviewWriterAccess::acquire(w),
                "The fence excludes a batch, work and Review");
        advance_busy();
    };
    std::optional<MigrationResult> result;
    std::exception_ptr inside;
    const auto keep = [&inside](auto check) {
        try {
            check();
        } catch (...) {
            inside = std::current_exception();
        }
    };
    expect_admission(Guard::enqueue(
                         w, [](const auto &p) { return p.checkpoint == At::before_commit; },
                         [&](MigrationResult r) {
                             keep([&] { excluded(WorkError::protocol_error); });
                             result = std::move(r);
                         }),
                     {});
    excluded(WorkError::busy);
    require(QTest::qWaitFor([&] { return result.has_value(); }, 10000), "One delivery");
    expect_migration_rollback(*result, Reason::cancelled);
    QCoreApplication::processEvents();
    require(!inside && batches + bodies + works + advances == 0, "Nothing refused ever runs");
    s.unchanged();
    require(w.enqueue(select_one, batch) == StorageError::none, "Queue a batch");
    advance_busy(); // (a)
    require(QTest::qWaitFor([&] { return batches > 0; }), "The batch drains");
    const auto running = [&](auto context) {
        keep(advance_busy); // (c)
        return body(context);
    };
    require(w.enqueue_work(running, work) == StorageError::none, "Queue work");
    advance_busy(); // (b)
    require(QTest::qWaitFor([&] { return works > 0; }), "The work drains");
    require(ContributionReviewWriterAccess::acquire(w), "Review starts after the release");
    advance_busy(); // (d)
    ContributionReviewWriterAccess::release(w);
    QCoreApplication::processEvents();
    require(!inside && batches == 1 && bodies == 1 && works == 1 && advances == 0,
            "The blocked work ran once each, and no refused advance");
    const auto done = w.run_idle_owner_work(body);
    require(done.transaction == Outcome::committed && done.error == WorkError::none && bodies == 2,
            "Idle work runs and commits once after the release");
    s.stop();
}

// STORAGE-047: after a known outcome the path is free, whatever became of the writer. (n) is a
// refusal before BEGIN, (c) a commit with a failed report, (r) a rollback that closes the writer,
// (b) a BEGIN that another connection blocks.
void known(int from, char outcome) {
    Store s(from);
    if (outcome == 'n') {
        run_guard(s, begin, Outcome::not_started, Reason::cancelled, {true});
    } else if (outcome == 'c') {
        const auto r = run_guard(s, commit, Outcome::committed, Reason::sql_failure,
                                 {.after_commit = [] { throw std::runtime_error("report"); }});
        require(r.work.error == WorkError::work_exception, "The commit itself is known");
        open(s.writer, s.path(), StorageError::shutting_down);
        expect_forms(s.path(), StorageError::none);
        return expect_third(s.path(), s.before.tables);
    } else if (outcome == 'r') {
        Observer db(s.path());
        (void)db.rows("UPDATE subathon_plan_headers SET receipt_id=X'FFFFFFFFFFFFFFFE' WHERE "
                      "plan_ref=CAST('plan-001' AS BLOB)");
        expect_rows(db.rows("SELECT \"table\",parent FROM pragma_foreign_key_check()"),
                    {{"subathon_plan_headers", "subathon_receipts"}}, "One real orphan");
        s.before = image(s.path());
        run_guard(s, begin, Outcome::rolled_back, Reason::integrity_failed);
        require(s.writer.enqueue_work({}, {}) == StorageError::not_open, "Closed, not stopped");
        s.unchanged();
        return expect_forms(s.path(), StorageError::none);
    } else {
        Observer contender(s.path());
        (void)contender.rows("BEGIN IMMEDIATE");
        run_guard(s, begin, Outcome::not_started, Reason::busy);
        (void)contender.rows("ROLLBACK");
    }
    require_restored_owner(s.writer, s.settings);
    s.stop();
    SqliteWriter reopened;
    open(reopened, s.path());
    require_restored_owner(reopened, s.settings);
    shutdown_writer(reopened);
    s.unchanged();
    expect_forms(s.path(), StorageError::none);
}

// A row on the versions 1 and 2, or on all three.
auto from_each(auto body, int last = 2) {
    return [=] {
        for (int version = 1; version <= last; ++version)
            body(version);
    };
}
void storage_021_cases(auto run) {
    const auto cut = [](const Probe &at) { return from_each([at](int v) { cancelled(v, at); }); };
    for (int i = 1; i <= 5; ++i)
        run(QString("cancel before statement %1").arg(i), cut({At::before_statement, 3, i}));
    run("cancel before history", cut({At::before_history, 3, 9}));
    run("cancel before commit", cut(commit));
    run("uncertain commit", from_each([](int v) { uncertain(v, true); }));
    run("uncertain rollback", from_each([](int v) { uncertain(v, false); }));
    run("foreign thread", from_each([](int v) { not_admitted(v, true); }));
    run("null completion", from_each([](int v) { not_admitted(v, false); }));
    run("tampered stored version", [] {
        from_each([](int v) { changed(v, Change::ordinal); }, 3)();
        changed(3, Change::past);
    });
    run("tampered stored digest", from_each([](int v) { changed(v, Change::digest); }, 3));
    run("tampered stored schema", from_each([](int v) { changed(v, Change::object); }, 3));
    run("exact version 3 advance", exact_advance);
    run("exact versions reopen", from_each(exact_reopen, 3));
    for (const auto &[name, specimen] :
         {std::pair{"advance", OrdinaryCase::advance},
          {"advance with changed starts", OrdinaryCase::changed_starts},
          {"advance with changed prefix", OrdinaryCase::changed_prefix},
          {"advance with caller-chosen ID", OrdinaryCase::caller_id},
          {"inspect", OrdinaryCase::inspect}}) {
        const auto refused = [specimen](int v) {
            Store s(v);
            ordinary_v23(s, specimen);
        };
        run(QString("ordinary v23 ") + name, from_each(refused, 3));
    }
    run("mutual exclusion", from_each(exclusion));
    run("before history 2", [] { cancelled(1, {At::before_history, 2, 1}); });
    run("busy contender", from_each([](int v) { known(v, 'b'); }));
    run("STORAGE-047 row 30 (n)", from_each([](int v) { known(v, 'n'); }));
    run("STORAGE-047 row 30 (c)", from_each([](int v) { known(v, 'c'); }));
    run("STORAGE-047 row 38", from_each([](int v) { known(v, 'r'); }));
}

// The rows 18 to 21 and 36 of storage_047/v23_latch_tests.cpp. The guard stops its writer, so the
// owner itself opens no file again, and another writer opens the other file of row 36.
void latched(int from, bool lost_commit, int row, char cell) {
    Store s(from);
    lose_answer(s, lost_commit, {!lost_commit});
    const auto path = s.path();
    const QTemporaryDir directory;
    const auto other = directory.filePath("other.sqlite");
    if (row == 18 || row == 36)
        open(s.writer, row == 18 ? path : other, StorageError::shutting_down);
    if (row == 36)
        fresh_open(other, StorageError::none);
    if (row == 18 || row == 21 || cell == 'y')
        shutdown_writer(s.writer);
    if (row == 18)
        open(s.writer, path, StorageError::shutting_down);
    if (cell == 'z')
        s.owner.reset();
    if (row == 20)
        storage_047_forms::expect_each(storage_047_forms::aliases(path),
                                       StorageError::restart_required, setup_profile);
    if (row == 19 || row == 36)
        fresh_open(path, StorageError::restart_required);
    if (row == 21) {
        s.file.restart();
        fresh_open(s.path(), StorageError::none);
    }
}
// The rows 37 and 37u of v23_branch_tests.cpp: an exception inside the transaction, outside the
// cancellation callback. Only an unproved rollback stops the writer and latches the path.
void thrown(int from, bool lost) {
    Store s(from);
    int throws = 0;
    const Hooks hooks{.inside = [&throws](auto) {
        ++throws;
        throw std::runtime_error("inside the transaction");
    }};
    if (lost) {
        lose_answer(s, false, hooks);
    } else {
        run_guard(s, commit, Outcome::rolled_back, Reason::sql_failure, hooks);
        s.unchanged();
        require_restored_owner(s.writer, s.settings);
        s.stop();
    }
    require(throws == 1 && image(s.path()) == s.before, "Thrown once, and no change of the store");
    expect_forms(s.path(), lost ? StorageError::restart_required : StorageError::none);
}
void storage_047_cases(auto run) {
    for (const bool lost_commit : {true, false})
        for (const auto &[row, cells] :
             {std::pair{18, " "}, {19, "wyz"}, {20, " "}, {21, " "}, {36, "yz"}})
            for (const char cell : std::string_view(cells))
                run(QString("row %1 %2 %3")
                        .arg(row)
                        .arg(lost_commit ? "commit" : "rollback")
                        .arg(cell)
                        .trimmed(),
                    from_each([=](int v) { latched(v, lost_commit, row, cell); }));
    run("row 37", from_each([](int v) { thrown(v, false); }));
    run("row 37u", from_each([](int v) { thrown(v, true); }));
}

#ifdef SUBATHON_RATES_015_V24
// Hold 1, then the plan, the bundle and hold 3 of "010".
void mixed_reads(SqliteWriter &writer) {
    committed_work(writer, [](auto s) { hold_port(s, 1, false); });
    for (const auto &p : std::span(owning_ports).first(3))
        committed_work(writer, [&](auto s) { p.read(s, 3, false); });
}
// The removal of O2 made U after R, and only the introduction Q is left.
void expect_rates(SqliteWriter &writer) {
    committed_work(writer, [](const auto &s) {
        const auto head = SqliteRateOverrideUnit(s).head();
        const auto *u = std::get_if<core::EffectiveRateSnapshot>(&head);
        require(u && u->data().snapshot_ref == "U" && u->data().parent_snapshot_ref == "R" &&
                    u->data().overrides.size() == 1 && u->data().overrides[0].override_ref == "Q",
                "The head is U after R, with only Q left");
    });
}
void guard_populated_advance(int from) {
    require(v24::statement.size() == 812 &&
                QCryptographicHash::hash(QByteArray(v24::statement.data(), 812) + ";\n",
                                         QCryptographicHash::Sha256)
                        .toHex() ==
                    "3b80b74c3bc798d0450bdfb0fc7210e41fb85e34882493f334e689d0e393a121",
            "The DDL literal is the contract block");
    DisposableFile file;
    master(Kind::rates, from).copy_to(file);
    install_exact(file, 2, true);
    exact_rows(from)(file, "010");
    const auto stopped = image(file.path());
    SqliteWriter writer;
    open(writer, file.path());
    require(image(file.path()) == stopped, "The open changes nothing, as in Store");
    expect_contents(file.path(), Kind::rates, true);
    expect_rates(writer);
    const auto &schema = stopped.schema;
    const auto table = v24::qtext(v24::table), index = "sqlite_autoindex_" + table;
    SqlRows relation = schema;
    relation.removeIf([&](const auto &object) { return object[2] != table; });
    require(relation == SqlRows{{"index", index + "_1", table, 0, 1},
                                {"index", index + "_2", table, 0, 1},
                                {"table", table, table, v24::qtext(v24::statement), 0}},
            "The table keeps the SQL of its step; its autoindexes have NULL SQL");
    domain::advance(writer, file.path(), from);
    expect_third(file.path(), stopped.tables);
    auto after = image(file.path()).schema;
    const auto added = after.removeIf([&](const auto &o) { return !schema.contains(o); });
    require(schema.size() == (from == 1 ? 408 : 410) && added == (from == 1 ? 16 : 14) &&
                after == schema,
            "Two and then fourteen new objects, and no earlier one changes");
    exact_rows(3)(file, "010");
    open(writer, file.path());
    mixed_reads(writer);
    check_exact_history(writer);
    check_exact_hold(writer);
    expect_rates(writer);
}
void guard_precommit_retry(int from) {
    Store s(from, Kind::rates);
    run_guard(s, commit, Outcome::rolled_back, Reason::cancelled, {true});
    require(s35::head(s.writer) == from, "The writer is open at the same version");
    s.stop();
    open(*(s.owner = std::make_unique<SqliteWriter>()), s.path());
    s.unchanged();
    domain::advance(*s.owner, s.path(), from);
    expect_third(s.path(), s.before.tables);
}
void guard_same_writer(int from) {
    Store s(from, Kind::owning);
    domain::advance(s.writer, s.path(), from);
    expect_third(s.path(), s.before.tables);
    s.before = image(s.path());
    open(s.writer, s.path());
    require(s35::head(s.writer) == 3, "The writer that ran the advance verifies version 3");
    committed_work(s.writer, [](auto session) { plan_port(session, 3, false); });
    expect_w1_refusal(s.writer);
    s.unchanged(); // before the shutdown could remove a journal
    s.stop();
    domain::require_version(s.path(), 3);
}
void guard_recognition() {
    using RecognitionCharge = std::array<qsizetype, 5>;
    constexpr RecognitionCharge caps{12, 1322, 634, 7334, 693'858},
        charges[]{{6, 661, 412, 4912, 470'676},
                  {6, 661, 415, 4943, 471'439},
                  {6, 661, 430, 5118, 477'506}},
        deltas[]{{0, 0, 3, 31, 763}, {0, 0, 15, 175, 6'067}};
    RecognitionCharge previous{};
    for (const int version : {1, 2, 3}) {
        Store s(version);
        require(s35::head(s.writer) == version, "The version governs");
        (void)owner_pragmas(s.writer, {{"PRAGMA foreign_keys", {}}});
        const auto charge = Guard::recognition_charge(s.writer);
        require(charge == charges[version - 1], QString("The charge of version %1").arg(version));
        for (std::size_t i = 0; i < caps.size(); ++i)
            require(charge[i] <= caps[i] &&
                        (version == 1 || charge[i] - previous[i] == deltas[version - 2][i]),
                    "Within the cap, and only the new objects and one history row more");
        previous = charge;
        s.stop();
    }
}
void expect_runner(SqliteWriter &writer, MigrationMode mode, const MigrationManifest &manifest,
                   Reason reason) {
    const auto r = migrate(writer, request(mode, manifest));
    require(r.reason == reason && !r.report && !r.work.value,
            QString("Runner reason %1, not %2").arg(int(r.reason)).arg(int(reason)));
}
// R4 and R14. Past the versions of a list, format 2 is another format and not a later version.
void guard_runner_entries(int version) {
    Store s(version, version == 3 ? Kind::owning : Kind::bare);
    refuse_caller_manifests(s.writer);
    s35::refuse(s.path(), {StorageError::invalid_options, Reason::resource_limit},
                [&](auto done) { return enqueue_successor_advance(s.writer, {}, done); });
    const auto v22 = compiled_successor(), host = reference_authority_repository_manifest();
    for (const auto &manifest : {v22, host})
        expect_runner(s.writer, MigrationMode::inspect, manifest,
                      Reason::unsupported_catalog_format);
    expect_runner(s.writer, MigrationMode::advance, v22, Reason::unsupported_version);
    s.stop();
    // The same manifests on real stores of format 1, one version past each list.
    DisposableFile v23, v11;
    donor(Kind::bare).copy_to(v23);
    SqliteWriter later, writer;
    const auto stopped = image(v23.path());
    open(later, v23.path());
    expect_runner(later, MigrationMode::inspect, v22, Reason::unsupported_version);
    require(image(v23.path()) == stopped, "The v23 store is unchanged while it is open");
    shutdown_writer(later);
    require(image(v23.path()) == stopped && v23.seal() == donor(Kind::bare).seal(),
            "The v23 store is unchanged");
    open(writer, v11.path());
    const auto jobs = delivery_jobs_repository_manifest();
    expect_current(migrate(writer, request(MigrationMode::advance, jobs)), 11, 11);
    const auto before = image(v11.path());
    expect_runner(writer, MigrationMode::inspect, host, Reason::unsupported_version);
    require(image(v11.path()) == before, "The v11 store is unchanged");
}
// R5 and R6, and the same probes on real stores of format 1, one version past their manifest.
void guard_clock(int version) {
    Store s(version, version == 3 ? Kind::owning : Kind::bare);
    const auto guarded = advance(s.writer, request(MigrationMode::advance, compiled_successor()),
                                 {clock_predecessor_version, ClockPredecessor::ready, "A", "K"});
    require(guarded.migration.reason == Reason::unsupported_catalog_format &&
                !guarded.migration.report && guarded.refusal == ClockAdvanceRefusal::none,
            "The guarded clock advance refuses before changed_basis");
    s.stop();
    DisposableFile v22;
    require(QFile::copy(pinned_donor, v22.path()), "Copy the pinned v22 donor");
    using Expected = std::pair<const DisposableFile *, Reason>;
    for (const auto &[file, reason] : {Expected{&s.file, Reason::unsupported_catalog_format},
                                       {&v22, Reason::unsupported_version}}) {
        const auto stopped = image(file->path());
        const auto probe = probe_stopped(*file, setup_profile);
        require(probe.disposition == ClockPreOpenResult::Disposition::unavailable &&
                    probe.reason == reason && !probe.witness && image(file->path()) == stopped,
                "The clock probe gives no witness and changes nothing");
    }
    for (const auto &[file, reason] : {Expected{&s.file, Reason::unsupported_catalog_format},
                                       {&donor(Kind::bare), Reason::unsupported_version}}) {
        const auto seal = file->seal();
        const auto stopped = image(file->path());
        const auto inspected = inspect_v22_pre_open(file->path(), setup_profile);
        require(std::get_if<Reason>(&inspected) && std::get<Reason>(inspected) == reason &&
                    file->seal() == seal && image(file->path()) == stopped,
                "The v22 inspection refuses and changes nothing");
    }
    s.unchanged();
}
void guard_exact_ports(int version) {
    DisposableFile file;
    master(Kind::owning, version).copy_to(file);
    expect_contents(file.path(), Kind::owning);
    exact_port_reads(file);
    expect_contents(file.path(), Kind::owning, true);
    domain::require_store(file.path(), version);
}
void guard_full_find(int from) {
    Store s(from, Kind::owning);
    s.stop();
    full_find_at(s.file, "earlier");
    SqliteWriter writer;
    open(writer, s.path());
    domain::advance(writer, s.path(), from);
    full_find_at(s.file, "advanced");
    domain::require_version(s.path(), 3);
}
void guard_populated_plans() {
    Store s(3, Kind::owning); // 131 revisions
    s.stop();
    full_find_at(s.file, "version 3");
    install_exact(s.file, 2, true);
    exact_rows(3)(s.file, "010");
    s.before = image(s.path());
    SqliteWriter writer;
    open(writer, s.path());
    mixed_reads(writer);
    expect_w1_refusal(writer);
    s.unchanged();
    shutdown_writer(writer);
    s.unchanged();
}
void rates_015_cases(auto run) {
    run("v32 populated plans", guard_populated_plans);
    run("v24 populated advance", from_each(guard_populated_advance));
    run("v24 precommit rollback and retry", from_each(guard_precommit_retry));
    run("v24 same-writer reopen", from_each(guard_same_writer));
    run("v24 recognition", guard_recognition);
    // The table of version 2 is missing too, so only the history refuses first.
    run("v24 forged head", [] { changed(1, Change::forged); });
    run("v24 runner and successor entries", [] { guard_runner_entries(2); });
    run("v32 runner_entries", [] { guard_runner_entries(3); });
    run("v24 clock and private inspections", [] { guard_clock(2); });
    run("v32 clock_and_private", [] { guard_clock(3); });
    run("v24 exact-dependent ports", [] { guard_exact_ports(2); });
    run("v32 exact_ports", [] { guard_exact_ports(3); });
    run("v24 full-find budget", from_each(guard_full_find));
}
#endif
} // namespace
