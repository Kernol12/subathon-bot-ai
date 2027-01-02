// SPDX-License-Identifier: GPL-3.0-or-later
#include "release_store.hpp"

namespace {
using namespace storage_003_fixture;

using Guard = storage_035_fixture::Fixture;

void expect_admission(MigrationAdmission actual, StorageError error, MigrationReason reason,
                      const QString &subject) {
    require(actual.error == error && actual.reason == reason,
            QString("%1: expected storage error %2 and reason %3, got %4 and %5")
                .arg(subject)
                .arg(static_cast<int>(error))
                .arg(static_cast<int>(reason))
                .arg(static_cast<int>(actual.error))
                .arg(static_cast<int>(actual.reason)));
}

struct Observation {
    bool generic_completion{false};
    bool guarded_completion{false};
    bool migration_body{false};
    bool drained{false};
};
} // namespace

class Storage003W1AdmissionSupplementTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void guardedAdvanceAdmission_data() {
        QTest::addColumn<bool>("index_drift");
        QTest::newRow("index") << true;
        QTest::newRow("digest") << false;
    }

    void guardedAdvanceAdmission() {
        QFETCH(bool, index_drift);
        check([=] {
            DisposableFile file;
            create_release(file);
            {
                SqliteWriter intact;
                require(intact.open(file.path(), setup_profile) == StorageError::none,
                        "The intact release opens");
                expect_admission(Guard::enqueue(intact, {}, {}), StorageError::invalid_work,
                                 MigrationReason::none, "Guard without completion, intact");
                shutdown_writer(intact);
                require(file.seal() == release_master().seal(), "The refusal changes nothing");
            }
            drift_release(file, index_drift);
            const auto seal = file.seal();
            const auto reason =
                index_drift ? MigrationReason::schema_mismatch : MigrationReason::catalog_mismatch;
            SqliteWriter owner;
            require(owner.open(file.path(), setup_profile) == StorageError::none,
                    "The drifted release opens for diagnosis");

            const auto observed = std::make_shared<Observation>();
            auto command = request(MigrationMode::advance, compiled_successor());
            command.cancel = [observed](auto) {
                observed->migration_body = true;
                return false;
            };
            auto invalid = command;
            // The shared runner reaches manifest preflight and refuses its one-byte input budget.
            invalid.limits.manifest_utf8_bytes = 1;

            const auto generic_done = [observed](auto) { observed->generic_completion = true; };
            const auto guarded_done = [observed](auto) { observed->guarded_completion = true; };
            const auto generic_invalid =
                SqliteMigrationRunner::enqueue(owner, invalid, generic_done);
            const auto generic_invalid_missing = SqliteMigrationRunner::enqueue(owner, invalid, {});
            const auto generic_missing = SqliteMigrationRunner::enqueue(owner, command, {});
            const auto hook = [observed](auto...) { observed->migration_body = true; };
            const auto guarded_missing = Guard::enqueue(owner, command.cancel, {}, hook, hook);
            const auto guarded = Guard::enqueue(owner, command.cancel, guarded_done, hook, hook);

            require(owner.shutdown([observed] { observed->drained = true; }) ==
                            StorageError::none &&
                        QTest::qWaitFor([observed] { return observed->drained; }, 10000),
                    "Shutdown drains the writer before checking callbacks and the stopped seal");
            require(file.seal() == seal && !QFileInfo::exists(file.path() + "-journal"),
                    "Before-open and after-shutdown database seals match");

            expect_admission(generic_invalid, StorageError::invalid_options,
                             MigrationReason::invalid_manifest, "Generic manifest preflight");
            expect_admission(generic_invalid_missing, StorageError::invalid_options,
                             MigrationReason::invalid_manifest,
                             "Generic preflight precedes missing completion");
            expect_admission(generic_missing, StorageError::invalid_work, MigrationReason::none,
                             "Generic missing completion precedes writer state");
            expect_admission(guarded_missing, StorageError::invalid_options, reason,
                             "The drift precedes a missing completion at the guard");
            expect_admission(guarded, StorageError::invalid_options, reason,
                             "Guarded advance refuses synchronously with the recognition reason");
            require(!observed->migration_body && !observed->generic_completion &&
                        !observed->guarded_completion,
                    "Refused admissions reach no migration checkpoint or completion");
        });
    }
};

QTEST_GUILESS_MAIN(Storage003W1AdmissionSupplementTests)
#include "w1_admission_supplement_tests.moc"
