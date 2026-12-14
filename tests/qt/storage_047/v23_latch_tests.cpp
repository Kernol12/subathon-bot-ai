// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-047 (#1170) tests stage: the v23 rebuild rows of case table v6 (rows 18-21, 36).
// S5: a v23 rebuild on the pinned v22 donor reports outcome_unknown / uncertain_outcome after
// one lost COMMIT or ROLLBACK acknowledgement (storage_021 control_tests.cpp lost_acknowledgement)
// and retires its owner. Expected tokens: corrections C2 (c), C8. A plain main(), like
// storage-021.controls, with the donor as its argument.
#include "../storage_021/fake_ops02_update_hold.hpp"
#include "../storage_021/owner_checks.hpp"
#include "../support/writer_connections.hpp"
#include "path_forms.hpp"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace {
using namespace storage_003_fixture;
using namespace subathon::server::detail;
using subathon::server::detail::testing::FakeOps02UpdateHoldIssuer;
using subathon::server::testing::SqliteWriterWorkAccess;
using subathon::server::testing::WorkControlFault;

void expect(StorageError got, StorageError expected, const QString &what) {
    require(got == expected, QString("%1: StorageError %2, expected %3")
                                 .arg(what)
                                 .arg(static_cast<int>(got))
                                 .arg(static_cast<int>(expected)));
}

// S5 on a disposable copy of the donor. The owner object is held by pointer so that row 19 (z)
// and row 36 (z) can destroy it.
struct Latched {
    Latched(const QString &donor, bool commit) {
        require(QFile::copy(donor, file.path()) &&
                    file.seal().toHex() == storage_021_donor_pin(1024),
                "Copy the independently pinned v22 donor");
        auto inspected = inspect_v22_pre_open(file.path(), setup_profile);
        require(std::holds_alternative<V22PreOpenWitness>(inspected), "Authenticate the donor");
        require(owner->open(file.path(), setup_profile) == StorageError::none, "Open the owner");
        const auto open = qt_test_support::writer_connections();
        require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *owner, commit
                                ? WorkControlFault::lose_next_commit_ack
                                : WorkControlFault::lose_next_rollback_ack) == StorageError::none,
                "Arm one acknowledgement loss on the idle owner");
        auto lease = V23RebuildAccess::acquire(*owner);
        V23Cancellation cancel;
        if (!commit)
            cancel = [](const MigrationProgress &p) {
                return p.checkpoint == MigrationCheckpoint::before_commit;
            };
        const auto result = collect_migration<MigrationResult>([&](auto done) {
            return enqueue_v23_rebuild(std::get<V22PreOpenWitness>(inspected),
                                       FakeOps02UpdateHoldIssuer::issue(), std::move(lease), {},
                                       std::move(cancel), std::move(done));
        });
        require(result.work.transaction == TransactionOutcome::outcome_unknown &&
                    result.reason == MigrationReason::uncertain_outcome,
                "The rebuild reports outcome_unknown / uncertain_outcome");
        // R1170TF-2: the latched retire closes the owner's connection (C2 (c), C8).
        require(qt_test_support::writer_connections() == open - 1,
                "The latched retire closed the owner's connection");
        require_retired(*owner);
    }
    QString path() const { return file.path(); }

    DisposableFile file;
    std::unique_ptr<SqliteWriter> owner = std::make_unique<SqliteWriter>();
};

// Row 18: (x) the retired owner, not shut down, reopens: restart_required; (y) after its
// shutdown(): shutting_down.
void s5_same_owner_reopen(const QString &donor, bool commit) {
    Latched s(donor, commit);
    expect(s.owner->open(s.path(), setup_profile), StorageError::restart_required, "(x)");
    shutdown_writer(*s.owner);
    expect(s.owner->open(s.path(), setup_profile), StorageError::shutting_down, "(y)");
}

// Row 19: A2 with the owner (w) live, (y) shut down, (z) destroyed; no other open in between.
void s5_new_writer_restart_required(const QString &donor, bool commit, char cell) {
    Latched s(donor, commit);
    if (cell == 'y')
        shutdown_writer(*s.owner);
    if (cell == 'z')
        s.owner.reset();
    expect(storage_047_forms::attempt(s.path(), setup_profile), StorageError::restart_required,
           QString("cell %1").arg(cell));
}

// Row 20: A3 (i), (ii).
void s5_alias_restart_required(const QString &donor, bool commit) {
    Latched s(donor, commit);
    storage_047_forms::expect_each(storage_047_forms::aliases(s.path()),
                                   StorageError::restart_required, setup_profile);
}

// Row 21: A4, the complete store copy of #1173 (main, -wal, -shm, -journal) opens.
void s5_restart_copy_opens(const QString &donor, bool commit) {
    Latched s(donor, commit);
    shutdown_writer(*s.owner);
    s.file.restart();
    expect(storage_047_forms::attempt(s.path(), setup_profile), StorageError::none, "copy");
}

// Row 36: the owner opens another file (A4), then (y) shuts down or (z) is destroyed; A2 on
// the latched path still gets restart_required.
void s5_owner_opens_other_file_latch_survives(const QString &donor, bool commit, char cell) {
    Latched s(donor, commit);
    QTemporaryDir other;
    require(other.isValid(), "Own a directory for the other file");
    expect(s.owner->open(other.filePath("other.sqlite"), setup_profile), StorageError::none, "A4");
    if (cell == 'y')
        shutdown_writer(*s.owner);
    else
        s.owner.reset();
    expect(storage_047_forms::attempt(s.path(), setup_profile), StorageError::restart_required,
           QString("A2 after %1").arg(cell));
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 2) {
        qCritical("Usage: server_storage_047_v23_latch pinned-v22-1024.sqlite");
        return 2;
    }
    bool passed = true;
    const auto run = [&](const QString &name, auto check) {
        try {
            check(args[1]);
            qInfo("%s: PASS", qPrintable(name));
        } catch (const std::exception &failure) {
            qCritical("%s: %s", qPrintable(name), failure.what());
            passed = false;
        }
    };
    for (const bool commit : {true, false}) {
        const QString l = commit ? "commit" : "rollback";
        run("row 18 " + l, [&](const QString &d) { s5_same_owner_reopen(d, commit); });
        for (const char cell : {'w', 'y', 'z'})
            run(QString("row 19 %1 %2").arg(l).arg(cell),
                [&](const QString &d) { s5_new_writer_restart_required(d, commit, cell); });
        run("row 20 " + l, [&](const QString &d) { s5_alias_restart_required(d, commit); });
        run("row 21 " + l, [&](const QString &d) { s5_restart_copy_opens(d, commit); });
        for (const char cell : {'y', 'z'})
            run(QString("row 36 %1 %2").arg(l).arg(cell), [&](const QString &d) {
                s5_owner_opens_other_file_latch_survives(d, commit, cell);
            });
    }
    return passed ? 0 : 1;
}
