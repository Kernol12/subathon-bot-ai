// SPDX-License-Identifier: GPL-3.0-or-later
#include "v23_negative_fixture.hpp"

#include <QSqlDatabase>
#include <QSqlQuery>
#include <stdexcept>

namespace subathon::server::detail::testing {
namespace {

// SqliteWriter drains on its owning Qt thread. Each run arms one disposable path.
thread_local V23NegativeSpecimen *active_specimen{};
constexpr auto history_insert = "INSERT INTO main.subathon_migration_history(";
constexpr auto copy_insert = "INSERT INTO main.subathon_plan_revisions_rebuild(";
constexpr auto first_staged = "(SELECT min(rowid) FROM main.subathon_plan_revisions_rebuild)";
using Phase = V23NegativeSpecimen::Phase;

} // namespace

V23NegativeSpecimen::V23NegativeSpecimen(QString file, Phase injection)
    : path(std::move(file)), phase(injection) {
    Q_ASSERT(!active_specimen);
    active_specimen = this;
}

V23NegativeSpecimen::~V23NegativeSpecimen() { active_specimen = nullptr; }

V23NegativeOwner::V23NegativeOwner(V23OwnerConnection &owner)
    : owner_(owner),
      specimen_(active_specimen && owner.path() == active_specimen->path ? active_specimen
                                                                         : nullptr) {}

ReadResult V23NegativeOwner::read(const QString &sql) {
    if (specimen_)
        specimen_->attempts.append(sql);
    if (specimen_ && specimen_->thrown_at < 0 &&
        ((specimen_->phase == Phase::throw_rebuild &&
          sql.startsWith(QLatin1StringView(copy_insert))) ||
         (specimen_->phase == Phase::throw_restore && sql == "PRAGMA foreign_keys=ON" &&
          specimen_->attempts.contains("COMMIT")))) {
        // An unclassified exception in place of the statement, never executed.
        specimen_->thrown_at = specimen_->attempts.size() - 1;
        throw std::runtime_error("storage-021 fixture exception");
    }
    auto result = owner_.read(sql);
    if (!specimen_ || result.error != StorageError::none)
        return result;

    const auto phase = specimen_->phase;
    if (phase == Phase::after_history && sql.startsWith(QLatin1StringView(history_insert)))
        inject_orphan();
    if ((phase == Phase::mutate_copy || phase == Phase::omit_copy || phase == Phase::extra_copy) &&
        sql.startsWith(QLatin1StringView(copy_insert)))
        inject_copy_fault();
    if (phase == Phase::rolled_back_restore && sql.startsWith(QLatin1StringView(copy_insert)))
        inject_copy_fault(); // STORAGE-047 row 38: the mutate_copy fault
    if (sql == "PRAGMA foreign_keys")
        fault_readback(result);

    const auto &attempts = specimen_->attempts;
    if (sql == "PRAGMA foreign_keys" && attempts.size() >= 2 &&
        attempts[attempts.size() - 2] == "PRAGMA foreign_keys=ON" && result.rows.size() == 1 &&
        result.rows.front().size() == 1) {
        const auto &value = result.rows.front().front();
        specimen_->foreign_keys_restored = (value.metaType().id() == QMetaType::LongLong ||
                                            value.metaType().id() == QMetaType::Int) &&
                                           value.toLongLong() == 1;
    }
    return result;
}

V23OwnerConnection::Control
V23NegativeOwner::transaction(V23OwnerConnection::Transaction operation) {
    using Transaction = V23OwnerConnection::Transaction;
    // STORAGE-047 (#1170, R1170TR2-1): a reader on its own connection holds SHARED through the
    // owner COMMIT (journal DELETE inside the rebuild, busy_timeout 0), so the COMMIT is busy.
    if (specimen_ && operation == Transaction::commit && specimen_->phase == Phase::busy_commit) {
        const auto name = QStringLiteral("storage-047-busy-commit-reader");
        V23OwnerConnection::Control control{};
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(specimen_->path);
            QSqlQuery query(db);
            specimen_->contender_locked = db.open() && query.exec("BEGIN") &&
                                          query.exec("SELECT count(*) FROM sqlite_master") &&
                                          query.next();
            specimen_->attempts.append("COMMIT");
            control = owner_.transaction(operation);
            query.finish();
            query.exec("ROLLBACK");
            query.finish();
            db.close();
        }
        QSqlDatabase::removeDatabase(name);
        return control;
    }
    if (!specimen_ || operation != Transaction::begin ||
        specimen_->phase != Phase::busy_contender) {
        if (specimen_)
            specimen_->attempts.append(operation == Transaction::begin    ? "BEGIN IMMEDIATE"
                                       : operation == Transaction::commit ? "COMMIT"
                                                                          : "ROLLBACK");
        return owner_.transaction(operation);
    }
    // The approved contender: its own QSQLITE connection on the writer thread
    // takes RESERVED without writing, holds it through the owner BEGIN and is
    // released before the owner restores any setting.
    const auto name = QStringLiteral("storage-021-busy-contender");
    V23OwnerConnection::Control control{};
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(specimen_->path);
        QSqlQuery query(db);
        specimen_->contender_locked = db.open() && query.exec("BEGIN IMMEDIATE");
        specimen_->attempts.append("contender BEGIN IMMEDIATE");
        specimen_->attempts.append("BEGIN IMMEDIATE");
        control = owner_.transaction(operation);
        query.exec("ROLLBACK");
        query.finish();
        db.close();
        specimen_->attempts.append("contender released");
    }
    QSqlDatabase::removeDatabase(name);
    return control;
}

// Runs after the real FK readback and swaps in the same value as TEXT, once
// per armed exit: after OFF, and after the first ON (post-COMMIT if so armed).
void V23NegativeOwner::fault_readback(ReadResult &result) {
    const auto &attempts = specimen_->attempts;
    const auto previous = attempts.size() >= 2 ? attempts[attempts.size() - 2] : QString();
    const auto phase = specimen_->phase;
    const auto faults = specimen_->readback_faults;
    const bool off = previous == "PRAGMA foreign_keys=OFF" && faults == 0 &&
                     (phase == Phase::off_readback || phase == Phase::off_and_on_readback);
    const bool on =
        previous == "PRAGMA foreign_keys=ON" &&
        ((phase == Phase::off_and_on_readback && faults == 1) ||
         (phase == Phase::committed_restore && faults == 0 && attempts.contains("COMMIT")));
    // STORAGE-047 row 38: the first FK ON readback after a ROLLBACK.
    const bool rolled_back_on = previous == "PRAGMA foreign_keys=ON" &&
                                phase == Phase::rolled_back_restore && faults == 0 &&
                                attempts.contains("ROLLBACK");
    if ((!off && !on && !rolled_back_on) || result.rows.size() != 1 ||
        result.rows.front().size() != 1)
        return;
    result.rows = {{QString::number(result.rows.front().front().toLongLong())}};
    if (specimen_->readback_faults++ == 0)
        specimen_->fault_at = attempts.size() - 1;
}

// One keyed data fault between the copy and the product's comparison, proved
// by an unlimited rowid-keyed count on the same transaction.
void V23NegativeOwner::inject_copy_fault() {
    if (specimen_->injection_after != 0)
        return;
    specimen_->injection_after = specimen_->attempts.size();
    const QString first = QLatin1StringView(first_staged);
    ReadResult fault;
    if (specimen_->phase == Phase::mutate_copy || specimen_->phase == Phase::rolled_back_restore) {
        fault = owner_.read(
            "UPDATE main.subathon_plan_revisions_rebuild SET "
            "policy_ref=CASE policy_ref WHEN X'01' THEN X'02' ELSE X'01' END WHERE rowid=" +
            first + " RETURNING rowid");
    } else if (specimen_->phase == Phase::omit_copy) {
        fault =
            owner_.read("DELETE FROM main.subathon_plan_revisions_rebuild WHERE rowid=" + first +
                        " RETURNING rowid");
    } else {
        // The first staged row again under a new rowid and an unused plan_ref.
        const auto columns = owner_.read(
            "SELECT group_concat(name,',') FROM (SELECT name FROM "
            "pragma_table_info('subathon_plan_revisions_rebuild') WHERE name<>'plan_ref' "
            "ORDER BY cid)");
        if (columns.error != StorageError::none || columns.rows.size() != 1)
            return;
        fault = owner_.read(QString("INSERT INTO main.subathon_plan_revisions_rebuild"
                                    "(rowid,plan_ref,%1) SELECT (SELECT max(rowid)+1 FROM "
                                    "main.subathon_plan_revisions_rebuild),X'FEFEFEFEFEFEFEFE',%1 "
                                    "FROM main.subathon_plan_revisions_rebuild WHERE rowid=%2 "
                                    "RETURNING rowid")
                                .arg(columns.rows.front().front().toString(), first));
    }
    if (fault.error != StorageError::none || fault.rows.size() != 1)
        return;
    const auto keyed = owner_.read(
        "SELECT (SELECT count(*) FROM main.subathon_plan_revisions AS o LEFT JOIN "
        "main.subathon_plan_revisions_rebuild AS n ON n.rowid=o.rowid WHERE n.rowid IS NULL),"
        "(SELECT count(*) FROM main.subathon_plan_revisions_rebuild AS n LEFT JOIN "
        "main.subathon_plan_revisions AS o ON o.rowid=n.rowid WHERE o.rowid IS NULL),"
        "(SELECT count(*) FROM main.subathon_plan_revisions AS o JOIN "
        "main.subathon_plan_revisions_rebuild AS n ON n.rowid=o.rowid WHERE "
        "typeof(n.policy_ref)<>typeof(o.policy_ref) OR n.policy_ref IS NOT o.policy_ref)");
    if (keyed.error == StorageError::none && keyed.rows.size() == 1)
        for (const auto &count : keyed.rows.front())
            specimen_->keyed.append(count.toLongLong());
}

void V23NegativeOwner::before_history() {
    if (specimen_ && specimen_->phase == Phase::before_history)
        inject_orphan();
}

void V23NegativeOwner::inject_orphan() {
    if (specimen_->injection_after != 0)
        return;
    specimen_->injection_after = specimen_->attempts.size();

    // A well-formed receipt ID absent from the donor. UPDATE preserves the
    // rebuilt projection and all non-FK constraints. Prove the orphan on this
    // transaction with a separate, table-scoped SQLite query.
    const auto update =
        owner_.read("UPDATE main.subathon_plan_headers SET receipt_id=X'FFFFFFFFFFFFFFFE' "
                    "WHERE rowid=(SELECT min(rowid) FROM main.subathon_plan_headers) "
                    "AND NOT EXISTS (SELECT 1 FROM main.subathon_receipts "
                    "WHERE receipt_id=X'FFFFFFFFFFFFFFFE') RETURNING rowid");
    if (update.error != StorageError::none || update.rows.size() != 1 ||
        update.rows.front().size() != 1)
        return;
    const auto orphan = owner_.read("PRAGMA main.foreign_key_check('subathon_plan_headers')");
    specimen_->orphan_verified =
        orphan.error == StorageError::none && orphan.rows.size() == 1 &&
        orphan.rows.front().size() == 4 &&
        orphan.rows.front()[0].toString() == "subathon_plan_headers" &&
        orphan.rows.front()[1].toLongLong() == update.rows.front().front().toLongLong() &&
        orphan.rows.front()[2].toString() == "subathon_receipts";
}

} // namespace subathon::server::detail::testing
