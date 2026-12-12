// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-047 (#1170) tests stage: the plain-writer rows of case table v6 (rows 1-5, 7-9,
// 13-16, 22-25, 28, 29, 31-33, 35, 39), the unarmed check of the batch seam and the route rows
// of the 1170.21 mutation run (keyed, idle-owner, batch BEGIN). Expected
// tokens come from docs/contracts/sqlite-writer-v1-corrections.md (C1-C10) and the frozen
// writer contracts, never from a run.
#include "latch_fixture.hpp"
#include "sqlite_guard_observation.hpp"

#include <QTest>
#include <stdexcept>
#include <thread>

using namespace storage_047;
namespace d = subathon::server::detail;

namespace {
template <class Body> void row(Body body) {
    try {
        body();
    } catch (const std::exception &failure) {
        QFAIL(failure.what());
    }
}

void add_latches(bool batch) {
    QTest::addColumn<int>("how");
    QTest::newRow("L1 commit ack") << int(Latch::commit_ack);
    QTest::newRow("L2 rollback ack") << int(Latch::rollback_ack);
    if (batch)
        QTest::newRow("batch rollback") << int(Latch::batch_rollback);
}
} // namespace

class Storage047LatchTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void cleanup() { d::SqliteFloorAccess::set(std::nullopt); }

    // Row 1: S1 x A1/A2, A3 (i, ii), A4: every first open of a fresh store is `none`.
    void s1_first_open_every_path_form_data() {
        QTest::addColumn<int>("form");
        QTest::newRow("A1/A2 same path") << 0;
        QTest::newRow("A3 (i) symbolic link") << 1;
        QTest::newRow("A3 (ii) relative") << 2;
        QTest::newRow("A4 other file") << 3;
    }
    void s1_first_open_every_path_form() {
        QFETCH(int, form);
        row([form] {
            const Store store;
            const QString path = form == 0   ? store.path
                                 : form == 1 ? symlink_to(store.path)
                                 : form == 2 ? relative_to(store.path)
                                             : store.other();
            QCOMPARE(attempt(path), StorageError::none);
        });
    }

    // Rows 2-5: S2, the owner stays open.
    void s2_same_object_reopen() {
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        QCOMPARE(owner.open(store.path), StorageError::writer_already_open);
    }
    void s2_second_writer() {
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        QCOMPARE(attempt(store.path), StorageError::writer_already_open);
    }
    void s2_alias() {
        row([] {
            const Store store;
            SqliteWriter owner;
            QCOMPARE(owner.open(store.path), StorageError::none);
            expect_each(aliases(store.path), StorageError::writer_already_open);
        });
    }
    void s2_other_file() {
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        QCOMPARE(attempt(store.other()), StorageError::none);
    }

    // Rows 7-9: S3a shutdown completed (object alive) and S3b destroyed.
    void s3a_same_object_after_shutdown() {
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        stop(owner);
        QCOMPARE(owner.open(store.path), StorageError::shutting_down);
    }
    void s3a_new_writer_every_path_form() {
        row([] {
            const Store store;
            SqliteWriter owner;
            QCOMPARE(owner.open(store.path), StorageError::none);
            stop(owner);
            expect_each(same_file(store.path), StorageError::none);
            QCOMPARE(attempt(store.other()), StorageError::none);
        });
    }
    void s3b_new_writer_after_destruction() {
        row([] {
            const Store store;
            {
                SqliteWriter owner;
                QCOMPARE(owner.open(store.path), StorageError::none);
            }
            expect_each(same_file(store.path), StorageError::none);
            QCOMPARE(attempt(store.other()), StorageError::none);
        });
    }

    // Row 13 (L1, L2) and row 22 (batch): the fail-closed object keeps `shutting_down` (P1).
    void latched_same_object_shutting_down_data() { add_latches(true); }
    void latched_same_object_shutting_down() {
        QFETCH(int, how);
        row([how] {
            const Store store;
            SqliteWriter owner;
            QCOMPARE(owner.open(store.path), StorageError::none);
            latch(owner, Latch(how));
            QCOMPARE(owner.open(store.path), StorageError::shutting_down);
        });
    }

    // Row 14: S4 x A2 with the fail-closed object (x) alive, (y) shut down, (z) destroyed.
    void s4_new_writer_restart_required_data() {
        QTest::addColumn<int>("how");
        QTest::addColumn<char>("owner");
        for (const auto &[name, how] :
             {std::pair{"L1", Latch::commit_ack}, std::pair{"L2", Latch::rollback_ack}})
            for (const char owner : {'x', 'y', 'z'})
                QTest::addRow("%s %c", name, owner) << int(how) << owner;
    }
    void s4_new_writer_restart_required() {
        QFETCH(int, how);
        QFETCH(char, owner);
        row([how, owner] {
            const Store store;
            auto writer = std::make_unique<SqliteWriter>();
            QCOMPARE(writer->open(store.path), StorageError::none);
            latch(*writer, Latch(how));
            if (owner == 'y')
                stop(*writer);
            if (owner == 'z')
                writer.reset();
            QCOMPARE(attempt(store.path), StorageError::restart_required);
        });
    }

    // Row 15 (L1, L2) and row 24 (batch, after shutdown and destruction): A3 forms.
    void latched_alias_restart_required_data() { add_latches(true); }
    void latched_alias_restart_required() {
        QFETCH(int, how);
        row([how] {
            const Store store;
            {
                SqliteWriter owner;
                QCOMPARE(owner.open(store.path), StorageError::none);
                latch(owner, Latch(how));
                if (Latch(how) == Latch::batch_rollback)
                    stop(owner);
            }
            expect_each(aliases(store.path), StorageError::restart_required);
        });
    }

    // Row 16 (L1, L2) and row 25 (batch): a different canonical file is unaffected, and its
    // own normal close and reopen are unchanged.
    void latched_other_file_unaffected_data() { add_latches(true); }
    void latched_other_file_unaffected() {
        QFETCH(int, how);
        row([how] {
            const Store store;
            SqliteWriter owner;
            QCOMPARE(owner.open(store.path), StorageError::none);
            latch(owner, Latch(how));
            SqliteWriter other;
            QCOMPARE(other.open(store.other()), StorageError::none);
            stop(other);
            QCOMPARE(attempt(store.other()), StorageError::none);
        });
    }

    // Row 23: S6 x A2 after the object's shutdown and destruction.
    void s6_new_writer_restart_required() {
        row([] {
            const Store store;
            {
                SqliteWriter owner;
                QCOMPARE(owner.open(store.path), StorageError::none);
                latch_batch(owner);
                stop(owner);
            }
            QCOMPARE(attempt(store.path), StorageError::restart_required);
        });
    }

    // Rows 28-29: S8, a failed open keeps no lease (sw l.25).
    void s8_failed_open_same_object_retry() {
        row([] {
            const Store store;
            SqliteWriter writer;
            const auto path = not_a_database(store);
            QCOMPARE(writer.open(path), StorageError::open_failed);
            make_valid(path);
            QCOMPARE(writer.open(path), StorageError::none);
        });
    }
    void s8_failed_open_new_writer() {
        row([] {
            const Store store;
            SqliteWriter writer;
            const auto path = not_a_database(store);
            QCOMPARE(writer.open(path), StorageError::open_failed);
            make_valid(path);
            expect_each(same_file(path), StorageError::none);
            QCOMPARE(attempt(store.other()), StorageError::none);
        });
    }

    // Rows 31-33, 35 and 39: refusals that keep their place before the lease check (P2-P6).
    // Each attempt changes exactly one input against the latched path.
    void p_wrong_thread_before_latch() {
        row([] {
            const Store store;
            latched(store);
            SqliteWriter foreign;
            StorageError got = StorageError::none;
            std::thread([&] { got = foreign.open(store.path); }).join();
            QCOMPARE(got, StorageError::wrong_thread);
        });
    }
    void p_invalid_options_before_latch() {
        row([] {
            const Store store;
            latched(store);
            StorageLimits limits;
            limits.pending_batches = 0;
            QCOMPARE(attempt(store.path, limits), StorageError::invalid_options);
        });
    }
    void p_unresolvable_path_open_failed_latch_kept() {
        row([] {
            const Store store("parent");
            latched(store);
            const QDir parent = QFileInfo(store.path).dir();
            QVERIFY(QDir(parent).removeRecursively());
            QCOMPARE(attempt(store.path), StorageError::open_failed);
            QVERIFY(QDir().mkpath(parent.path()));
            create_store(store.path);
            QCOMPARE(attempt(store.path), StorageError::restart_required);
        });
    }
    void p_already_open_object_before_latch() {
        row([] {
            const Store store;
            latched(store);
            SqliteWriter holder;
            QCOMPARE(holder.open(store.other()), StorageError::none);
            QCOMPARE(holder.open(store.path), StorageError::writer_already_open);
            QCOMPARE(attempt(store.other()), StorageError::writer_already_open);
        });
    }
    void p_sqlite_floor_before_latch() {
        row([] {
            const Store store;
            latched(store);
            d::SqliteFloorAccess::set(d::SqliteVersion{999, 0, 0});
            QCOMPARE(attempt(store.path), StorageError::open_failed);
            d::SqliteFloorAccess::set(std::nullopt);
            QCOMPARE(attempt(store.path), StorageError::restart_required);
        });
    }

    // Seam check (1170.3 Q-H): unarmed, a failed batch rolls back and the writer stays usable.
    void seam_unarmed_failed_batch_keeps_writer() {
        const Store store;
        SqliteWriter writer;
        QCOMPARE(writer.open(store.path), StorageError::none);
        std::optional<WriteResult> failed, next;
        QCOMPARE(writer.enqueue({put(1, 10), put(1, 20)}, [&](WriteResult r) { failed = r; }),
                 StorageError::none);
        QCOMPARE(writer.enqueue({put(2, 20)}, [&](WriteResult r) { next = r; }),
                 StorageError::none);
        QTRY_VERIFY(failed && next);
        QCOMPARE(failed->error, StorageError::sql_failure);
        QCOMPARE(next->error, StorageError::none);
        QCOMPARE(writer.open(store.path), StorageError::writer_already_open);
    }

    // R1170T3-1 (anti-over-latching control): a known rollback does not latch. C2 "A normal
    // close is any close that ends without one of the latching outcomes"; C3 "After known
    // rollback, later admitted work can continue"; sw l.127, C5. Data: an old batch whose
    // ROLLBACK is established, and work that ends rolled_back with its acknowledgement
    // received (writer-transactions-v1 l.173-175). After stop(), A2 gets `none`.
    void known_rollback_does_not_latch_data() {
        QTest::addColumn<int>("route");
        QTest::addColumn<int>("expected");
        QTest::newRow("batch rollback established") << 0 << int(WorkError::none);
        QTest::newRow("work explicit rollback") << 1 << int(WorkError::not_committed);
        QTest::newRow("work statement error") << 2 << int(WorkError::sql_failure);
        QTest::newRow("work body exception") << 3 << int(WorkError::work_exception);
        QTest::newRow("work returns uncommitted") << 4 << int(WorkError::uncommitted);
    }
    void known_rollback_does_not_latch() {
        QFETCH(int, route);
        QFETCH(int, expected);
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        if (route == 0) {
            std::optional<WriteResult> failed;
            QCOMPARE(owner.enqueue({put(1, 10), put(1, 20)}, [&](WriteResult r) { failed = r; }),
                     StorageError::none);
            QTRY_VERIFY(failed);
            QCOMPARE(failed->error, StorageError::sql_failure);
        } else {
            const auto result = qt_test_support::run_work(
                owner,
                [route](SqliteWorkContext context) {
                    auto session = context.begin();
                    (void)session.execute(put(1, 10));
                    if (route == 1)
                        session.rollback();
                    if (route == 2) {
                        try {
                            (void)session.execute(put(1, 20));
                        } catch (const SqliteWorkFailure &) {
                        }
                    }
                    if (route == 3)
                        throw std::runtime_error("synthetic body failure");
                    return QVariant();
                },
                10000);
            QCOMPARE(result.transaction, TransactionOutcome::rolled_back);
            QCOMPARE(result.error, WorkError(expected));
        }
        stop(owner);
        QCOMPARE(attempt(store.path), StorageError::none);
    }

    // R1170TR1-1 (control): work that ends not_started does not latch (C2 normal close; C5).
    // Tokens: writer-transactions-v1 l.170-172. "begin busy": a raw connection holds the write
    // lock, so the writer's BEGIN IMMEDIATE is busy. After stop(), A2 gets `none`.
    void not_started_does_not_latch_data() {
        QTest::addColumn<int>("route");
        QTest::addColumn<int>("expected");
        QTest::newRow("work never begins") << 0 << int(WorkError::missing_transaction);
        QTest::newRow("work throws before begin") << 1 << int(WorkError::work_exception);
        QTest::newRow("work begin busy") << 2 << int(WorkError::busy);
    }
    void not_started_does_not_latch() {
        QFETCH(int, route);
        QFETCH(int, expected);
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        const auto name = QUuid::createUuid().toString();
        bool held = false;
        SqliteWorkResult result;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(store.path);
            QSqlQuery hold(db);
            if (route == 2)
                held = db.open() && hold.exec("BEGIN IMMEDIATE");
            result = qt_test_support::run_work(
                owner,
                [route](SqliteWorkContext context) {
                    if (route == 1)
                        throw std::runtime_error("synthetic failure before begin");
                    if (route == 2) {
                        try {
                            (void)context.begin();
                        } catch (const SqliteWorkFailure &) {
                        }
                    }
                    return QVariant();
                },
                10000);
            if (held)
                hold.exec("ROLLBACK");
            hold.finish();
            db.close();
        }
        QSqlDatabase::removeDatabase(name);
        QCOMPARE(held, route == 2);
        QCOMPARE(result.transaction, TransactionOutcome::not_started);
        QCOMPARE(result.error, WorkError(expected));
        stop(owner);
        QCOMPARE(attempt(store.path), StorageError::none);
    }

    // R1170TR1-2 (control): a COMMIT that fails on a deferred foreign key, with its rollback
    // established, ends rolled_back with the commit error (writer-transactions-v1 l.176) and does
    // not latch (C2, C3, C5). After stop(), A2 gets `none`.
    void failed_commit_does_not_latch() {
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        const auto result = qt_test_support::run_work(
            owner,
            [](SqliteWorkContext context) {
                auto session = context.begin();
                (void)session.execute({"CREATE TABLE parents(id INTEGER PRIMARY KEY)", {}});
                (void)session.execute({"CREATE TABLE children(id INTEGER PRIMARY KEY, parent_id "
                                       "INTEGER REFERENCES parents(id) DEFERRABLE INITIALLY "
                                       "DEFERRED)",
                                       {}});
                (void)session.execute({"INSERT INTO children VALUES (1, 404)", {}});
                try {
                    session.commit();
                } catch (const SqliteWorkFailure &) {
                }
                return QVariant();
            },
            10000);
        QCOMPARE(result.transaction, TransactionOutcome::rolled_back);
        QCOMPARE(result.error, WorkError::sql_failure);
        stop(owner);
        QCOMPARE(attempt(store.path), StorageError::none);
    }

    // Sweep (fix round 3): an old batch whose COMMIT fails on a deferred foreign key, with its
    // ROLLBACK established (sqlite_writer.cpp batch COMMIT branch), does not latch (C2, C3, C5).
    // After stop(), A2 gets `none`.
    void failed_batch_commit_does_not_latch() {
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        std::optional<WriteResult> failed;
        QCOMPARE(owner.enqueue({{"CREATE TABLE parents(id INTEGER PRIMARY KEY)", {}},
                                {"CREATE TABLE children(id INTEGER PRIMARY KEY, parent_id INTEGER "
                                 "REFERENCES parents(id) DEFERRABLE INITIALLY DEFERRED)",
                                 {}},
                                {"INSERT INTO children VALUES (1, 404)", {}}},
                               [&](WriteResult r) { failed = r; }),
                 StorageError::none);
        QTRY_VERIFY(failed);
        QCOMPARE(failed->error, StorageError::sql_failure);
        stop(owner);
        QCOMPARE(attempt(store.path), StorageError::none);
    }

    // V1170I-4 route rows (advisor 1170.21): S4 through the keyed recovery admission and
    // run_idle_owner_work, as row 14 does for ordinary work; ordinary work too for the
    // connection check (R1170TF-2). The uncertain outcome closes admission (enqueue gets
    // shutting_down) and the owner's connection (writer-transactions-v1 l.186, correction 6)
    // and latches the path (C2 (a)): the object keeps shutting_down (C2) and a new writer gets
    // restart_required with the fail-closed object (x) alive, (y) shut down (C4) or (z)
    // destroyed.
    void route_latch_restart_required_data() {
        QTest::addColumn<int>("route");
        QTest::addColumn<int>("how");
        QTest::addColumn<char>("owner");
        for (const auto &[route_name, route] :
             {std::pair{"ordinary", Route::ordinary}, std::pair{"keyed", Route::keyed},
              std::pair{"idle-owner", Route::idle_owner}})
            for (const auto &[name, how] :
                 {std::pair{"L1", Latch::commit_ack}, std::pair{"L2", Latch::rollback_ack}})
                for (const char owner : {'x', 'y', 'z'})
                    QTest::addRow("%s %s %c", route_name, name, owner)
                        << int(route) << int(how) << owner;
    }
    void route_latch_restart_required() {
        QFETCH(int, route);
        QFETCH(int, how);
        QFETCH(char, owner);
        row([route, how, owner] {
            const Store store;
            auto writer = std::make_unique<SqliteWriter>();
            QCOMPARE(writer->open(store.path), StorageError::none);
            const auto open = writer_connections();
            latch_work(*writer,
                       Latch(how) == Latch::commit_ack ? WorkControlFault::lose_next_commit_ack
                                                       : WorkControlFault::lose_next_rollback_ack,
                       Route(route));
            QCOMPARE(writer->open(store.path), StorageError::shutting_down);
            QCOMPARE(writer->enqueue({put(2, 20)}, [](WriteResult) {}),
                     StorageError::shutting_down);
            QCOMPARE(writer_connections(), open - 1);
            if (owner == 'y')
                stop(*writer);
            if (owner == 'z')
                writer.reset();
            QCOMPARE(attempt(store.path), StorageError::restart_required);
        });
    }

    // Control on the same routes: work that rolls back with its acknowledgement received ends
    // rolled_back / not_committed (writer-transactions-v1 l.173) and does not latch (C2 normal
    // close; keyed: keyed_recovery_writer_access.hpp "After a confirmed rollback the outcome is
    // rolled_back"). After stop(), A2 gets `none` (C4, C5).
    void route_known_rollback_does_not_latch_data() {
        QTest::addColumn<int>("route");
        QTest::newRow("keyed") << int(Route::keyed);
        QTest::newRow("idle-owner") << int(Route::idle_owner);
    }
    void route_known_rollback_does_not_latch() {
        QFETCH(int, route);
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        const auto result = run_route(owner, Route(route), [](SqliteWorkContext context) {
            auto session = context.begin();
            (void)session.execute(put(1, 10));
            session.rollback();
            return QVariant();
        });
        QCOMPARE(result.transaction, TransactionOutcome::rolled_back);
        QCOMPARE(result.error, WorkError::not_committed);
        stop(owner);
        QCOMPARE(attempt(store.path), StorageError::none);
    }

    // Control: run_idle_owner_work refusals run no work and close nothing, so they do not
    // latch (C2: only the latching outcomes latch). After the shutdown completes, A2 gets
    // `none` (C4, C5). "stopping": shutdown() has started, writer_unavailable as the reviewed
    // milestone_006_slice2/owner_tests.cpp:361 pins it; "busy": ordinary work is queued, busy
    // as owner_tests.cpp:335 pins it. R1170TF-1: no contract or reviewed test names the
    // refusal of an empty Work here, so that case has no row.
    void idle_owner_refusal_does_not_latch_data() {
        QTest::addColumn<int>("gate");
        QTest::addColumn<int>("expected");
        QTest::newRow("stopping") << 0 << int(WorkError::writer_unavailable);
        QTest::newRow("busy") << 1 << int(WorkError::busy);
    }
    void idle_owner_refusal_does_not_latch() {
        QFETCH(int, gate);
        QFETCH(int, expected);
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        const auto stopped = std::make_shared<bool>(false);
        const auto queued = std::make_shared<bool>(false);
        if (gate == 0)
            QCOMPARE(owner.shutdown([stopped] { *stopped = true; }), StorageError::none);
        if (gate == 1)
            QCOMPARE(owner.enqueue_work([](SqliteWorkContext) { return QVariant(); },
                                        [queued](SqliteWorkResult) { *queued = true; }),
                     StorageError::none);
        const auto refused =
            owner.run_idle_owner_work([](SqliteWorkContext) { return QVariant(); });
        QCOMPARE(refused.transaction, TransactionOutcome::not_started);
        QCOMPARE(refused.error, WorkError(expected));
        if (gate == 0)
            QTRY_VERIFY(*stopped);
        else {
            if (gate == 1)
                QTRY_VERIFY(*queued);
            stop(owner);
        }
        QCOMPARE(attempt(store.path), StorageError::none);
    }

    // Control: an old batch whose BEGIN IMMEDIATE is busy, because a raw connection holds the
    // write lock, reports busy (sqlite-writer-v1 l.102) with no transaction to roll back, and
    // does not latch (C2 normal close). After stop(), A2 gets `none` (C4, C5).
    void batch_begin_busy_does_not_latch() {
        const Store store;
        SqliteWriter owner;
        QCOMPARE(owner.open(store.path), StorageError::none);
        const auto name = QUuid::createUuid().toString();
        bool held = false;
        std::optional<WriteResult> busy;
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(store.path);
            QSqlQuery hold(db);
            held = db.open() && hold.exec("BEGIN IMMEDIATE");
            if (held && owner.enqueue({put(1, 10)}, [&busy](WriteResult r) { busy = r; }) ==
                            StorageError::none)
                (void)QTest::qWaitFor([&busy] { return busy.has_value(); }, 10000);
            if (held)
                hold.exec("ROLLBACK");
            hold.finish();
            db.close();
        }
        QSqlDatabase::removeDatabase(name);
        QVERIFY(held);
        QVERIFY(busy);
        QCOMPARE(busy->error, StorageError::busy);
        QVERIFY(busy->rows.isEmpty());
        stop(owner);
        QCOMPARE(attempt(store.path), StorageError::none);
    }

  private:
    // S4 by L1 on a writer that is then destroyed: the latch outlives the object.
    static void latched(const Store &store) {
        SqliteWriter owner;
        require(owner.open(store.path) == StorageError::none, "Open the owner");
        latch(owner, Latch::commit_ack);
    }
    // S8: a file that is not a SQLite database, at a new path next to the store.
    static QString not_a_database(const Store &store) {
        const auto path = QDir(store.directory()).filePath("broken.sqlite");
        QFile file(path);
        require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly) &&
                    file.write(QByteArray(4096, 'x')) == 4096,
                "Write a file that is not a database");
        return path;
    }
    // Replaces the content in place with an empty file and a valid store.
    static void make_valid(const QString &path) {
        QFile file(path);
        require(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "Empty the broken file");
        file.close();
        create_store(path);
    }
};

QTEST_GUILESS_MAIN(Storage047LatchTests)
#include "latch_tests.moc"
