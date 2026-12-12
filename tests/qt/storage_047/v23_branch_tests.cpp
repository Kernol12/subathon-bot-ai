// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-047 (#1170) tests stage, case table v6 row 37 (S10): an unclassified exception inside
// the v23 rebuild's BEGIN (storage_021 phase throw_rebuild), then the attempts on its path.
// The expected tokens depend on the outcome the run reports, compared whole: (r) rolled_back /
// sql_failure (C8 last sentence) gives `none` for every form; (u) outcome_unknown /
// uncertain_outcome (C2 (c), C8) gives restart_required for A2 and A3, `none` for A4. Any
// other pair fails the row. Its own executable, labelled intentional-red, compiled like
// server_storage_021_stage1_negative with SUBATHON_V23_NEGATIVE_FIXTURE.
// Row 37u (1170.21, A4u): the same exception with the writer's next ROLLBACK acknowledgement
// lost (the seam of rows 18-21), so the rebuild cannot prove its rollback and only (u) is
// expected.
#include "../storage_021/fake_ops02_update_hold.hpp"
#include "../storage_021/owner_checks.hpp"
#include "../storage_021/v23_negative_fixture.hpp"
#include "../support/writer_connections.hpp"
#include "path_forms.hpp"

#include <QCoreApplication>
#include <QTemporaryDir>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace {
using namespace storage_003_fixture;
using namespace subathon::server::detail;
using namespace subathon::server::detail::testing;

void rebuild_exception_retire_latch_by_outcome(const QString &donor) {
    DisposableFile file;
    require(QFile::copy(donor, file.path()) && file.seal().toHex() == storage_021_donor_pin(1024),
            "Copy the independently pinned v22 donor");
    const auto v22 = inspect_v22_pre_open(file.path(), setup_profile);
    require(std::holds_alternative<V22PreOpenWitness>(v22), "Authenticate the donor");
    V23NegativeSpecimen specimen(file.path(), V23NegativeSpecimen::Phase::throw_rebuild);
    SqliteWriter owner;
    require(owner.open(file.path(), setup_profile) == StorageError::none, "Open the owner");
    auto lease = V23RebuildAccess::acquire(owner);
    const auto result = collect_migration<MigrationResult>([&](auto done) {
        return enqueue_v23_rebuild(std::get<V22PreOpenWitness>(v22),
                                   FakeOps02UpdateHoldIssuer::issue(), std::move(lease), {}, {},
                                   std::move(done));
    });
    const auto at = specimen.thrown_at;
    require(at > 0 && !specimen.attempts.contains("COMMIT"), "Threw inside BEGIN, before COMMIT");
    const bool rolled_back = result.work.transaction == TransactionOutcome::rolled_back &&
                             result.reason == MigrationReason::sql_failure;
    const bool unknown = result.work.transaction == TransactionOutcome::outcome_unknown &&
                         result.reason == MigrationReason::uncertain_outcome;
    qInfo("row 37 branch: %s (outcome %d, reason %d)",
          rolled_back ? "(r) rolled_back"
          : unknown   ? "(u) outcome_unknown"
                      : "neither",
          static_cast<int>(result.work.transaction), static_cast<int>(result.reason));
    require(rolled_back || unknown, "The run reports (r) or (u)");
    require_retired(owner);

    const auto same = unknown ? StorageError::restart_required : StorageError::none;
    storage_047_forms::expect_each(storage_047_forms::same_file(file.path()), same, setup_profile);
    QTemporaryDir other;
    require(other.isValid(), "Own a directory for the other file");
    require(storage_047_forms::attempt(other.filePath("other.sqlite"), setup_profile) ==
                StorageError::none,
            "A4: a different canonical file opens");
}

// Row 37u: (u) only. The unclassified exception's ROLLBACK is not proved, so the outcome stays
// outcome_unknown / uncertain_outcome (C8) and the path latches (C2 (c)): A2 and A3 get
// restart_required, A4 opens.
void rebuild_exception_unproved_rollback_latches(const QString &donor) {
    DisposableFile file;
    require(QFile::copy(donor, file.path()) && file.seal().toHex() == storage_021_donor_pin(1024),
            "Copy the independently pinned v22 donor");
    const auto v22 = inspect_v22_pre_open(file.path(), setup_profile);
    require(std::holds_alternative<V22PreOpenWitness>(v22), "Authenticate the donor");
    V23NegativeSpecimen specimen(file.path(), V23NegativeSpecimen::Phase::throw_rebuild);
    SqliteWriter owner;
    require(owner.open(file.path(), setup_profile) == StorageError::none, "Open the owner");
    const auto open = qt_test_support::writer_connections();
    require(subathon::server::testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                owner, subathon::server::testing::WorkControlFault::lose_next_rollback_ack) ==
                StorageError::none,
            "Arm one lost rollback acknowledgement on the idle owner");
    auto lease = V23RebuildAccess::acquire(owner);
    const auto result = collect_migration<MigrationResult>([&](auto done) {
        return enqueue_v23_rebuild(std::get<V22PreOpenWitness>(v22),
                                   FakeOps02UpdateHoldIssuer::issue(), std::move(lease), {}, {},
                                   std::move(done));
    });
    require(specimen.thrown_at > 0 && !specimen.attempts.contains("COMMIT") &&
                specimen.attempts.contains("ROLLBACK"),
            "Threw inside BEGIN, before COMMIT; the rebuild attempted its ROLLBACK");
    require(result.work.transaction == TransactionOutcome::outcome_unknown &&
                result.reason == MigrationReason::uncertain_outcome,
            "The rebuild reports (u) outcome_unknown / uncertain_outcome");
    require(qt_test_support::writer_connections() == open - 1,
            "The latched retire closed the owner's connection (R1170TF-2)");
    require_retired(owner);
    storage_047_forms::expect_each(storage_047_forms::same_file(file.path()),
                                   StorageError::restart_required, setup_profile);
    QTemporaryDir other;
    require(other.isValid(), "Own a directory for the other file");
    require(storage_047_forms::attempt(other.filePath("other.sqlite"), setup_profile) ==
                StorageError::none,
            "A4: a different canonical file opens");
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 2) {
        qCritical("Usage: server_storage_047_v23_branch pinned-v22-1024.sqlite");
        return 2;
    }
    bool passed = true;
    try {
        rebuild_exception_retire_latch_by_outcome(args[1]);
        qInfo("row 37: PASS");
    } catch (const std::exception &failure) {
        qCritical("row 37: %s", failure.what());
        passed = false;
    }
    try {
        rebuild_exception_unproved_rollback_latches(args[1]);
        qInfo("row 37u: PASS");
    } catch (const std::exception &failure) {
        qCritical("row 37u: %s", failure.what());
        passed = false;
    }
    return passed ? 0 : 1;
}
