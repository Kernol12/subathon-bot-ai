// SPDX-License-Identifier: GPL-3.0-or-later
#include "release_store.hpp"

namespace {
using namespace storage_003_fixture;

enum class Admission { batch, work, advance };

// What one open reads of a store {attempts, SQL bytes, rows, cells, value bytes}. The digest stops
// after the history: two calls of 94 bytes, one row, one cell and 10 bytes less. The index adds one
// row of 12 cells and 352 bytes.
using Reading = std::array<qsizetype, 5>;
constexpr Reading clean{6, 661, 412, 4912, 470'676}, digest_stop{4, 567, 411, 4911, 470'666},
    index_stop{4, 567, 412, 4923, 471'018};

// Opens the store and asks the guard on this writer why it refuses the store.
void open_drifted(SqliteWriter &owner, const DisposableFile &file, bool index_drift,
                  const std::function<void()> &called) {
    namespace s35 = storage_035_fixture;
    require(owner.open(file.path(), setup_profile) == StorageError::none,
            "The drifted release opens for diagnosis");
    require(s35::Fixture::recognition_charge(owner) == (index_drift ? index_stop : digest_stop),
            "The exact reading up to the drift");
    const auto hook = [called](const auto &...) {
        called();
        return false;
    };
    s35::refuse(file.path(),
                {StorageError::invalid_options, index_drift ? MigrationReason::schema_mismatch
                                                            : MigrationReason::catalog_mismatch},
                [&](auto done) {
                    const auto delivered = [done, called](MigrationResult result) {
                        called();
                        done(std::move(result));
                    };
                    return s35::Fixture::enqueue(owner, hook, delivered, hook, called);
                });
}

struct Attempt {
    bool body{false};
    bool completion{false};
    bool drained{false};
};
} // namespace

class Storage003W1OpenAdmissionTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void inspectionOnlyAdmission_data() {
        QTest::addColumn<bool>("index_drift");
        QTest::addColumn<int>("entry");
        QTest::newRow("index-batch") << true << int(Admission::batch);
        QTest::newRow("digest-batch") << false << int(Admission::batch);
        QTest::newRow("index-work") << true << int(Admission::work);
        QTest::newRow("digest-work") << false << int(Admission::work);
        QTest::newRow("index-advance") << true << int(Admission::advance);
        QTest::newRow("digest-advance") << false << int(Admission::advance);
    }

    void inspectionOnlyAdmission() {
        QFETCH(bool, index_drift);
        QFETCH(int, entry);
        check([=] {
            DisposableFile file;
            create_release(file);
            {
                SqliteWriter owner;
                require(owner.open(file.path(), setup_profile) == StorageError::none &&
                            storage_035_fixture::Fixture::recognition_charge(owner) == clean,
                        "The exact reading of the intact release");
            }
            drift_release(file, index_drift);
            const auto seal = file.seal();

            const auto reason =
                index_drift ? MigrationReason::schema_mismatch : MigrationReason::catalog_mismatch;
            const auto attempt = std::make_shared<Attempt>();
            MigrationAdmission admission{StorageError::none, MigrationReason::none};
            StorageError expected = StorageError::none;
            {
                SqliteWriter owner;
                open_drifted(owner, file, index_drift, [attempt] { attempt->completion = true; });

                switch (static_cast<Admission>(entry)) {
                case Admission::batch:
                    expected = StorageError::invalid_batch;
                    admission.error = owner.enqueue(
                        {{"SELECT 1", {}}}, [attempt](auto) { attempt->completion = true; });
                    break;
                case Admission::work:
                    expected = StorageError::invalid_work;
                    admission.error = owner.enqueue_work(
                        [attempt](auto context) {
                            attempt->body = true;
                            const auto session = context.begin();
                            session.rollback();
                            return 0;
                        },
                        [attempt](auto) { attempt->completion = true; });
                    break;
                case Admission::advance:
                    expected = StorageError::invalid_options;
                    auto command = request(MigrationMode::advance, compiled_successor());
                    command.cancel = [attempt](auto) { return attempt->body = true; };
                    admission = SqliteMigrationRunner::enqueue(
                        owner, std::move(command), [attempt](auto) { attempt->completion = true; });
                    break;
                }

                require(owner.shutdown([attempt] { attempt->drained = true; }) ==
                                StorageError::none &&
                            QTest::qWaitFor([attempt] { return attempt->drained; }, 10000),
                        "Shutdown drains the writer before checking admission and callbacks");
            }
            require(file.seal() == seal && !QFileInfo::exists(file.path() + "-journal"),
                    "Before-open and after-shutdown database seals match");
            require(admission.error == expected,
                    QString("Inspection-only synchronous admission: expected %1, got %2")
                        .arg(static_cast<int>(expected))
                        .arg(static_cast<int>(admission.error)));
            if (static_cast<Admission>(entry) == Admission::advance)
                require(admission.reason == reason, "Advance returns the precise drift reason");
            require(!attempt->body && !attempt->completion,
                    "Rejected admission invokes neither work body nor completion");
        });
    }

    void inspectionOnlyRefusesIdleOwnerWork() {
        check([] {
            DisposableFile file;
            create_release(file);
            drift_release(file, false);
            const auto seal = file.seal();

            bool ran = false;
            SqliteWorkResult result{};
            {
                SqliteWriter owner;
                open_drifted(owner, file, false, [&ran] { ran = true; });
                result = owner.run_idle_owner_work([&](auto context) {
                    ran = true;
                    const auto session = context.begin();
                    // An ordinary store write makes accidental admission observable.
                    (void)session.execute(
                        {"UPDATE main.subathon_contribution_allocator "
                         "SET last_allocated=X'000000000000002A' WHERE singleton=1",
                         {}});
                    session.commit();
                    return 1;
                });
                const auto drained = std::make_shared<bool>(false);
                require(owner.shutdown([drained] { *drained = true; }) == StorageError::none &&
                            QTest::qWaitFor([drained] { return *drained; }, 10000),
                        "Shutdown closes the inspection-only writer");
            }
            require(result.transaction == TransactionOutcome::not_started &&
                        result.error == WorkError::protocol_error && !result.value,
                    QString("Idle owner admission: expected not_started/protocol_error, "
                            "got transaction %1, error %2, body ran %3")
                        .arg(static_cast<int>(result.transaction))
                        .arg(static_cast<int>(result.error))
                        .arg(ran));
            require(!ran, "Inspection-only admission never invokes the idle work body");
            require(file.seal() == seal && !QFileInfo::exists(file.path() + "-journal"),
                    "Inspection-only idle work leaves the store unchanged");
        });
    }
};

QTEST_GUILESS_MAIN(Storage003W1OpenAdmissionTests)
#include "w1_open_admission_tests.moc"
