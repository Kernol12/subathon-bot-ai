// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-047 (#1170) tests stage: a small plain store and the three ways a plain writer
// latches its path in case table v6: L1 a lost work COMMIT acknowledgement, L2 a lost work
// ROLLBACK acknowledgement (S4), and an old batch whose ROLLBACK is not established (S6).
// S4 runs on three work routes (Route): ordinary, keyed recovery (#1252) and idle-owner.
#include "../support/keyed_recovery_writer_fixture.hpp"
#include "../support/writer_connections.hpp"
#include "path_forms.hpp"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace storage_047 {
using namespace subathon::server;
using namespace storage_047_forms;
using subathon::server::testing::SqliteWriterWorkAccess;
using subathon::server::testing::WorkControlFault;

// Creates `path` with one plain table through a raw connection outside any writer.
inline void create_store(const QString &path) {
    const auto name = QUuid::createUuid().toString();
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        QSqlQuery query(db);
        require(db.open() && query.exec("CREATE TABLE counters(id INTEGER PRIMARY KEY, amount "
                                        "INTEGER)"),
                "Create the disposable store");
        query.finish();
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
}

// A store in its own temporary directory, plus a different file (A4) in the same directory.
class Store final {
  public:
    explicit Store(const QString &subdirectory = {}) {
        require(directory_.isValid(), "Own a disposable directory");
        const QString parent =
            subdirectory.isEmpty() ? directory_.path() : directory_.filePath(subdirectory);
        require(QDir().mkpath(parent), "Create the store directory");
        path = QDir(parent).filePath("store.sqlite");
        create_store(path);
    }
    QString path;
    QString directory() const { return directory_.path(); }
    // A4: a different canonical file, created on first use.
    QString other() const {
        const auto other = directory_.filePath("other.sqlite");
        if (!QFileInfo::exists(other))
            create_store(other);
        return other;
    }

  private:
    QTemporaryDir directory_;
};

inline SqlStatement put(qint64 id, qint64 amount) {
    return {"INSERT INTO counters(id, amount) VALUES (?, ?)", {id, amount}};
}

using qt_test_support::writer_connections;

// The three work routes Route covers: SqliteWriter::enqueue_work, the keyed recovery admission
// (#1252, at its caps) and SqliteWriter::run_idle_owner_work. Each returns the work's result.
// Work has two more routes: the successor advance (covered by storage_035 e19) and the
// migration runner's admission, CatalogWriterAccess::enqueue (covered by sqlite-migrations).
enum class Route { ordinary, keyed, idle_owner };

inline SqliteWorkResult run_route(SqliteWriter &writer, Route route, SqliteWriter::Work work) {
    if (route == Route::ordinary)
        return qt_test_support::run_work(writer, std::move(work), 10000);
    if (route == Route::idle_owner)
        return writer.run_idle_owner_work(work);
    const auto done = std::make_shared<std::optional<SqliteWorkResult>>();
    require(detail::testing::KeyedRecoveryWriterFixture::enqueue(
                writer, keyed_recovery_fixture::caps, std::move(work),
                [done](SqliteWorkResult result) { *done = std::move(result); }) ==
                    StorageError::none &&
                QTest::qWaitFor([done] { return done->has_value(); }, 10000),
            "The keyed recovery work completes");
    return std::move(**done);
}

// S4: one work item whose COMMIT (L1) or ROLLBACK (L2) acknowledgement is lost. The writer
// fail-closes through its outcome-unknown path (execute_work's fail_close_, sqlite_writer.cpp
// l.1514-1520).
inline void latch_work(SqliteWriter &writer, WorkControlFault fault,
                       Route route = Route::ordinary) {
    require(SqliteWriterWorkAccess::inject_next_control_ack_loss(writer, fault) ==
                StorageError::none,
            "Arm one lost control acknowledgement on the idle writer");
    const bool commit = fault == WorkControlFault::lose_next_commit_ack;
    const auto result = run_route(writer, route, [commit](SqliteWorkContext context) {
        auto session = context.begin();
        (void)session.execute(put(1, 10));
        try {
            commit ? session.commit() : session.rollback();
        } catch (const SqliteWorkFailure &) {
            // The uncertainty reaches the result below.
        }
        return QVariant();
    });
    require(result.transaction == TransactionOutcome::outcome_unknown &&
                result.error == WorkError::uncertain_outcome,
            "The lost acknowledgement gives outcome_unknown / uncertain_outcome");
}

// S6: an old batch with a statement error whose real ROLLBACK is reported as not established
// by the test-only seam (sqlite-writer-v1 l.105-108, correction 3).
inline void latch_batch(SqliteWriter &writer) {
    require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                writer, WorkControlFault::lose_next_batch_rollback_ack) == StorageError::none,
            "Arm the batch ROLLBACK fault on the idle writer");
    const auto open = writer_connections();
    const auto done = std::make_shared<std::optional<WriteResult>>();
    require(writer.enqueue({put(1, 10), put(1, 20)}, [done](WriteResult r) { *done = r; }) ==
                    StorageError::none &&
                QTest::qWaitFor([done] { return done->has_value(); }, 10000),
            "The failing batch completes");
    require((*done)->error == StorageError::sql_failure && (*done)->rows.isEmpty(),
            "The duplicate key fails the batch with sql_failure");
    require(writer.enqueue({put(2, 20)}, [](WriteResult) {}) == StorageError::shutting_down,
            "Admission is closed after the failed rollback");
    // R1170TF-2: the failed rollback also closes the connection (C3 l.100-102,
    // writer-transactions-v1 l.186); the latched lease no longer shows it.
    require(writer_connections() == open - 1, "The failed rollback closed the owner's connection");
}

enum class Latch { commit_ack, rollback_ack, batch_rollback };

inline void latch(SqliteWriter &writer, Latch how) {
    if (how == Latch::batch_rollback)
        latch_batch(writer);
    else
        latch_work(writer, how == Latch::commit_ack ? WorkControlFault::lose_next_commit_ack
                                                    : WorkControlFault::lose_next_rollback_ack);
}

} // namespace storage_047
