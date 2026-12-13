// SPDX-License-Identifier: GPL-3.0-or-later
#include "../storage_047/path_forms.hpp"
#include "fake_ops02_update_hold.hpp"
#include "owner_checks.hpp"
#include "v23_negative_fixture.hpp"

#include <QCoreApplication>
#include <QTemporaryDir>

namespace {
using namespace storage_003_fixture;
using namespace subathon::server::detail;
using namespace subathon::server::detail::testing;

void require_rollback(const DisposableFile &file, SqliteWriter &writer,
                      const V23NegativeSpecimen &specimen, const MigrationResult &result) {
    require(result.reason == MigrationReason::integrity_failed &&
                result.work.transaction == TransactionOutcome::rolled_back && !result.report &&
                !result.work.value,
            "Typed integrity refusal with confirmed rollback and no success result");
    const auto &sql = specimen.attempts;
    const auto rollback = sql.indexOf("ROLLBACK");
    const auto restore = sql.indexOf("PRAGMA foreign_keys=ON");
    require(sql.count("ROLLBACK") == 1 && sql.count("COMMIT") == 0 && restore > rollback &&
                sql.value(restore + 1) == "PRAGMA foreign_keys" && specimen.foreign_keys_restored,
            "One rollback precedes FK ON and typed readback on the same connection");

    const auto stopped = std::make_shared<bool>();
    require(writer.shutdown([stopped] { *stopped = true; }) == StorageError::none &&
                QTest::qWaitFor([stopped] { return *stopped; }, 10000),
            "Close writer before the independent reopen");
    {
        SqliteReader reader;
        require(reader.open(file.path()) == StorageError::none,
                "Reopen with an independent reader");
        const auto history = reader.read({select_history, {}}, 23);
        require(history.error == StorageError::none, "Read durable migration history");
        expect_rows(history.rows, expected_history(22), "The durable history is exactly v22");
    }
    const auto v22 = inspect_v22_pre_open(file.path(), setup_profile);
    require(std::holds_alternative<V22PreOpenWitness>(v22),
            "The reopened store has authentic v22 schema and clean integrity and foreign keys");
}

// One fixture-owner rebuild of an authenticated disposable copy of the donor.
struct NegativeRun {
    NegativeRun(const QString &donor, V23NegativeSpecimen::Phase phase)
        : witness(authenticate(donor)), specimen(file.path(), phase) {
        require(writer.open(file.path(), setup_profile) == StorageError::none,
                "Open the real writer");
        settings = owner_settings(writer);
        before = cancelled_main_bytes(file.path());
        auto lease = V23RebuildAccess::acquire(writer);
        result = collect_migration<MigrationResult>([&](auto done) {
            return enqueue_v23_rebuild(witness, FakeOps02UpdateHoldIssuer::issue(),
                                       std::move(lease), {}, {}, std::move(done));
        });
    }

    V22PreOpenWitness authenticate(const QString &donor) {
        require(!QFileInfo::exists(donor + "-wal") && !QFileInfo::exists(donor + "-shm") &&
                    !QFileInfo::exists(donor + "-journal") && QFile::copy(donor, file.path()),
                "Copy the stopped donor without sidecars");
        require(file.seal().toHex() == storage_021_donor_pin(1024),
                "Copied independently pinned v22 donor");
        const auto v22 = inspect_v22_pre_open(file.path(), setup_profile);
        const auto *authentic = std::get_if<V22PreOpenWitness>(&v22);
        require(authentic && authentic->version == 22, "Authenticate clean v22 before injecting");
        return *authentic;
    }

    DisposableFile file;
    V22PreOpenWitness witness;
    V23NegativeSpecimen specimen;
    SqliteWriter writer;
    QByteArray before;
    QList<SqlRows> settings; // owner TEMP and spill values before the run
    MigrationResult result;
};

void run_specimen(const QString &donor, V23NegativeSpecimen::Phase phase) {
    NegativeRun run(donor, phase);
    const auto &file = run.file;
    auto &writer = run.writer;
    const auto &specimen = run.specimen;
    const auto &result = run.result;
    const auto &sql = specimen.attempts;
    const auto rename = sql.indexOf(
        "ALTER TABLE main.subathon_plan_revisions_rebuild RENAME TO subathon_plan_revisions");
    const auto injected = specimen.injection_after;
    require(specimen.orphan_verified && rename >= 0 && injected > rename,
            "Reached the post-rebuild injection and verified the real FK violation");

    QList<qsizetype> history_inserts;
    QList<qsizetype> integrity_checks;
    QList<qsizetype> fk_checks;
    for (qsizetype i = 0; i < sql.size(); ++i) {
        if (sql[i].startsWith("INSERT INTO main.subathon_migration_history("))
            history_inserts.append(i);
        if (sql[i].contains("integrity_check", Qt::CaseInsensitive))
            integrity_checks.append(i);
        if (sql[i].contains("foreign_key_check", Qt::CaseInsensitive))
            fk_checks.append(i);
    }

    // Check the durable outcome even when the pre-history specimen ran too far.
    require_rollback(file, writer, specimen, result);
    const bool before_history = phase == V23NegativeSpecimen::Phase::before_history;
    if (before_history) {
        require(history_inserts.isEmpty(),
                QString("Before-history violation must refuse before any history INSERT attempt "
                        "(observed %1)")
                    .arg(history_inserts.size()));
    } else {
        require(history_inserts.size() == 1 && history_inserts.front() + 1 == injected,
                "The after-history violation follows the one successful history INSERT");
    }

    const auto rollback = sql.indexOf("ROLLBACK");
    require(!integrity_checks.isEmpty() && !fk_checks.isEmpty() &&
                integrity_checks.back() >= injected && integrity_checks.back() < fk_checks.back() &&
                fk_checks.back() < rollback,
            "Integrity then FK checks were attempted after the violation and before rollback");
}

// After the writer stops, normal reopen restores the owner and the store is exact v22.
// `restart` reopens a complete copy, as after an uncertain outcome (restart_store_copy.hpp).
void require_reopened_v22(NegativeRun &run, bool restart = false) {
    shutdown_writer(run.writer);
    if (restart)
        run.file.restart();
    SqliteWriter reopened;
    require(reopened.open(run.file.path(), setup_profile) == StorageError::none,
            "Normal reopen after the refused rebuild");
    require_restored_owner(reopened, run.settings);
    shutdown_writer(reopened);
    expect_rows(read_stopped(run.file, select_history, 24), expected_history(22),
                "The durable history is exactly v22");
    require(std::holds_alternative<V22PreOpenWitness>(
                inspect_v22_pre_open(run.file.path(), setup_profile)),
            "The reopened store authenticates as v22");
}

void require_not_started(const MigrationResult &result, MigrationReason reason) {
    require(result.reason == reason && result.work.transaction == TransactionOutcome::not_started &&
                !result.report && !result.work.value,
            QString("Refusal before a transaction with reason %1 (observed %2), no report or value")
                .arg(static_cast<int>(reason))
                .arg(static_cast<int>(result.reason)));
}

// r8 B7/B8 Before BEGIN: an approved contender holds RESERVED through BEGIN.
void busy_contender(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::busy_contender);
    const auto &sql = run.specimen.attempts;
    require(run.specimen.contender_locked, "The contender held RESERVED before the owner BEGIN");
    require_not_started(run.result, MigrationReason::busy);
    const auto begin = sql.indexOf("BEGIN IMMEDIATE");
    const auto released = sql.indexOf("contender released");
    require(begin > 0 && sql[begin - 1] == "contender BEGIN IMMEDIATE" && released == begin + 1 &&
                sql.indexOf("PRAGMA main.journal_mode=WAL") > released && !sql.contains("COMMIT") &&
                !sql.contains("ROLLBACK"),
            "The contender held the lock through BEGIN and was released before WAL restoration");
    require(cancelled_main_bytes(run.file.path()) == run.before &&
                !QFileInfo::exists(run.file.path() + "-journal"),
            "The refused run wrote nothing to the main file");
    require_restored_owner(run.writer, run.settings);
    require_reopened_v22(run);
}

// r8 B7/B8 OFF readback failure: a typed fault refuses before BEGIN.
void off_readback(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::off_readback);
    const auto &sql = run.specimen.attempts;
    const auto at = run.specimen.fault_at;
    require(run.specimen.readback_faults == 1 && at > 0 && sql[at - 1] == "PRAGMA foreign_keys=OFF",
            "Applied the typed readback fault after FK OFF");
    require_not_started(run.result, MigrationReason::sql_failure);
    require(!sql.contains("BEGIN IMMEDIATE") && sql.value(at + 1) == "PRAGMA foreign_keys=ON" &&
                sql.value(at + 2) == "PRAGMA foreign_keys",
            "Restoration starts with FK ON and its readback, without a transaction");
    // The fixture faults only the OFF readback, so FK ON reads back and the owner restores.
    require(run.specimen.foreign_keys_restored, "FK ON read back after the OFF readback fault");
    require_restored_owner(run.writer, run.settings);
    require_reopened_v22(run);
}

// r8 B7/B8 and BOUNDS B6: one keyed data fault between copy and comparison.
void copy_fault(const QString &donor, V23NegativeSpecimen::Phase phase,
                const QList<qlonglong> &keyed) {
    NegativeRun run(donor, phase);
    const auto &sql = run.specimen.attempts;
    const auto injected = run.specimen.injection_after;
    require(run.specimen.keyed == keyed,
            "The keyed missing/extra/changed counts show exactly the intended mismatch");
    require(injected > 0 &&
                sql[injected - 1].startsWith("INSERT INTO main.subathon_plan_revisions_rebuild("),
            "The fault follows the successful copy statement");
    qsizetype probes = 0;
    bool dropped = false;
    for (auto i = injected; i < sql.size(); ++i) {
        probes += sql[i].startsWith("SELECT 1 FROM main.subathon_plan_revisions") ? 1 : 0;
        dropped = dropped || sql[i].startsWith("DROP TABLE");
    }
    require(probes > 0 && !dropped, "The copy comparison refuses before DROP");
    require_rollback(run.file, run.writer, run.specimen, run.result);
}

// r8 B7/B8 ON restoration failure: the primary reason stays and the owner retires.
void on_restore_failure(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::off_and_on_readback);
    const auto &sql = run.specimen.attempts;
    require(run.specimen.readback_faults == 2, "Applied the typed OFF and FK ON readback faults");
    require_not_started(run.result, MigrationReason::sql_failure);
    require(sql.size() >= 2 && sql.back() == "PRAGMA foreign_keys" &&
                sql[sql.size() - 2] == "PRAGMA foreign_keys=ON" && !sql.contains("BEGIN IMMEDIATE"),
            "Restoration stops at the failed FK ON readback");
    require_retired(run.writer);
    require_reopened_v22(run);
}

// Correction 607.6: restoration fails after a confirmed COMMIT.
void committed_restore_failure(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::committed_restore);
    const auto &sql = run.specimen.attempts;
    const auto &result = run.result;
    const auto commit = sql.indexOf("COMMIT");
    require(run.specimen.readback_faults == 1 && commit >= 0 && run.specimen.fault_at > commit,
            "Applied the typed FK ON readback fault after COMMIT");
    qInfo("committed restore failure: work error %d (observation only, not contracted)",
          static_cast<int>(result.work.error));
    require(result.reason == MigrationReason::committed_restore_failed &&
                result.work.transaction == TransactionOutcome::committed && !result.report &&
                !result.work.value,
            "Confirmed commit with failed restoration reports neither success nor a value");
    require(sql.size() == run.specimen.fault_at + 1,
            "No statement follows the failed readback on the quarantined connection");
    require_retired(run.writer);
    shutdown_writer(run.writer);
    SqliteWriter reopened;
    require(reopened.open(run.file.path(), setup_profile) == StorageError::none,
            "Independent normal reopen");
    require_restored_owner(reopened, run.settings);
    shutdown_writer(reopened);
    authenticate_stopped_v23(run.file);
    expect_v23_inspection(run.file, MigrationReason::none);
}

// I21-I1 (a): an unclassified exception inside BEGIN, before COMMIT.
void rebuild_exception(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::throw_rebuild);
    const auto &sql = run.specimen.attempts;
    const auto &result = run.result;
    const auto at = run.specimen.thrown_at;
    require(at > 0 && sql.lastIndexOf("BEGIN IMMEDIATE", at) >= 0 && !sql.contains("COMMIT"),
            "Threw inside the transaction, before any COMMIT");
    const auto outcome = result.work.transaction;
    require(outcome != TransactionOutcome::not_started && !result.report && !result.work.value,
            QString("A thrown rebuild is never not_started and reports no success "
                    "(observed outcome %1, reason %2)")
                .arg(static_cast<int>(outcome))
                .arg(static_cast<int>(result.reason)));
    // Sibling runner: work_exception maps to sql_failure on a proved rollback.
    require((outcome == TransactionOutcome::rolled_back &&
             result.reason == MigrationReason::sql_failure && sql.indexOf("ROLLBACK", at) > at) ||
                (outcome == TransactionOutcome::outcome_unknown &&
                 result.reason == MigrationReason::uncertain_outcome),
            "Proved rollback reports sql_failure, otherwise uncertain_outcome");
    for (auto i = at + 1; i < sql.size(); ++i)
        require(sql[i] == "ROLLBACK" || sql[i].startsWith("PRAGMA "),
                "Only rollback and setting restoration follow the exception");
    require_retired(run.writer);
    require_reopened_v22(run, outcome == TransactionOutcome::outcome_unknown);
}

// I21-I1 (b): an unclassified exception during restoration after a confirmed COMMIT.
void restore_exception(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::throw_restore);
    const auto &sql = run.specimen.attempts;
    const auto &result = run.result;
    const auto at = run.specimen.thrown_at;
    const auto commit = sql.indexOf("COMMIT");
    require(commit >= 0 && at > commit, "Threw during restoration after COMMIT");
    require(result.reason == MigrationReason::committed_restore_failed &&
                result.work.transaction == TransactionOutcome::committed && !result.report &&
                !result.work.value,
            QString("Confirmed commit with a thrown restoration reports committed_restore_failed "
                    "(observed outcome %1, reason %2)")
                .arg(static_cast<int>(result.work.transaction))
                .arg(static_cast<int>(result.reason)));
    require(sql.size() == at + 1, "No statement follows the exception on the connection");
    require_retired(run.writer);
    shutdown_writer(run.writer);
    SqliteWriter reopened;
    require(reopened.open(run.file.path(), setup_profile) == StorageError::none,
            "Independent normal reopen");
    require_restored_owner(reopened, run.settings);
    shutdown_writer(reopened);
    authenticate_stopped_v23(run.file);
    expect_v23_inspection(run.file, MigrationReason::none);
}

// STORAGE-047 (#1170) rows 30 and 38: a v23 retire after a known outcome does not latch
// (sqlite-writer-v1 correction 8, last sentence). A2, A3 (i, ii) and A4 each open.
void require_forms_open(const DisposableFile &file) {
    storage_047_forms::expect_each(storage_047_forms::same_file(file.path()), StorageError::none,
                                   setup_profile);
    QTemporaryDir other;
    require(other.isValid() && storage_047_forms::attempt(other.filePath("other.sqlite"),
                                                          setup_profile) == StorageError::none,
            "A4: a different canonical file opens");
}

// Row 30: (n) a refusal before BEGIN whose restoration fails (as on_restore_failure); (c) a
// confirmed commit whose restoration fails (as committed_restore_failure).
void known_outcome_retire_does_not_latch(const QString &donor, bool committed) {
    NegativeRun run(donor, committed ? V23NegativeSpecimen::Phase::committed_restore
                                     : V23NegativeSpecimen::Phase::off_and_on_readback);
    const auto &result = run.result;
    if (committed)
        require(result.reason == MigrationReason::committed_restore_failed &&
                    result.work.transaction == TransactionOutcome::committed && !result.report &&
                    !result.work.value,
                "(c) committed / committed_restore_failed");
    else
        require_not_started(result, MigrationReason::sql_failure);
    require_retired(run.writer);
    require_forms_open(run.file);
}

// Row 38: a confirmed rollback whose restoration fails (roll_back(), sqlite_v23_rebuild.cpp
// l.379-385). The run facts come first, so a fault that misses the after-ROLLBACK readback
// fails the row instead of passing it.
void rolled_back_restore_failure_does_not_latch(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::rolled_back_restore);
    const auto &sql = run.specimen.attempts;
    const auto &result = run.result;
    const auto rollback = sql.indexOf("ROLLBACK");
    const auto on = sql.indexOf("PRAGMA foreign_keys=ON", rollback);
    require(result.work.transaction == TransactionOutcome::rolled_back &&
                result.reason == MigrationReason::integrity_failed && !result.report &&
                !result.work.value,
            "rolled_back / integrity_failed without a report or value");
    require(sql.count("ROLLBACK") == 1 && sql.count("COMMIT") == 0, "One ROLLBACK and no COMMIT");
    require(rollback >= 0 && on > rollback && run.specimen.readback_faults == 1 &&
                run.specimen.fault_at == on + 1 && sql.value(on + 1) == "PRAGMA foreign_keys",
            "The fault is at the first FK ON readback after the ROLLBACK");
    require_retired(run.writer);
    require_forms_open(run.file);
}

// R1170TR2-1: a v23 COMMIT refused busy (sqlite_v23_rebuild.cpp l.330-331) with its rollback
// established through roll_back(); restoration succeeds and the owner stays open. A later
// shutdown is a normal close (C2, C8 last sentence), so every form opens.
void busy_commit_rollback_does_not_latch(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::busy_commit);
    const auto &sql = run.specimen.attempts;
    require(run.specimen.contender_locked, "The reader held SHARED through the owner COMMIT");
    require(run.result.work.transaction == TransactionOutcome::rolled_back &&
                run.result.reason == MigrationReason::busy,
            "rolled_back / busy");
    require(sql.count("COMMIT") == 1 && sql.count("ROLLBACK") == 1, "One COMMIT, one ROLLBACK");
    shutdown_writer(run.writer);
    require_forms_open(run.file);
}

// Sweep (fix round 3): a v23 BEGIN refused busy (l.309-310, refuse()) restores and keeps the
// owner open; a later shutdown is a normal close, so every form opens.
void busy_begin_refusal_does_not_latch(const QString &donor) {
    NegativeRun run(donor, V23NegativeSpecimen::Phase::busy_contender);
    require(run.specimen.contender_locked, "The contender held RESERVED through the owner BEGIN");
    require_not_started(run.result, MigrationReason::busy);
    shutdown_writer(run.writer);
    require_forms_open(run.file);
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 2) {
        qCritical("Usage: server_storage_021_stage1_negative pinned-v22-1024.sqlite");
        return 2;
    }

    bool passed = true;
    using Phase = V23NegativeSpecimen::Phase;
    const auto run = [&](const char *name, auto check) {
        try {
            check(args[1]);
            qInfo("%s: PASS", name);
        } catch (const std::exception &failure) {
            qCritical("%s: %s", name, failure.what());
            passed = false;
        }
    };
    run("before history", [](const QString &d) { run_specimen(d, Phase::before_history); });
    run("after history", [](const QString &d) { run_specimen(d, Phase::after_history); });
    run("busy contender", busy_contender);
    run("OFF readback fault", off_readback);
    run("copy fault: mutate",
        [](const QString &d) { copy_fault(d, Phase::mutate_copy, {0, 0, 1}); });
    run("copy fault: omit", [](const QString &d) { copy_fault(d, Phase::omit_copy, {1, 0, 0}); });
    run("copy fault: extra", [](const QString &d) { copy_fault(d, Phase::extra_copy, {0, 1, 0}); });
    run("ON restoration failure", on_restore_failure);
    run("committed restore failure", committed_restore_failure);
    run("rebuild exception", rebuild_exception);
    run("restore exception", restore_exception);
    run("STORAGE-047 row 30 (n): not-started retire does not latch",
        [](const QString &d) { known_outcome_retire_does_not_latch(d, false); });
    run("STORAGE-047 row 30 (c): committed retire does not latch",
        [](const QString &d) { known_outcome_retire_does_not_latch(d, true); });
    run("STORAGE-047 row 38: rolled-back retire does not latch",
        rolled_back_restore_failure_does_not_latch);
    run("STORAGE-047 R1170TR2-1: busy COMMIT rollback does not latch",
        busy_commit_rollback_does_not_latch);
    run("STORAGE-047 sweep: busy BEGIN refusal does not latch", busy_begin_refusal_does_not_latch);
    return passed ? 0 : 1;
}
