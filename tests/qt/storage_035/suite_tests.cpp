// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-035 (#943) tests PR A, contract r5 (docs/contracts/sqlite-successor-catalog-v1.md).
// server_storage_035_suite runs the production-list rows of §10 through the testing
// friend: E00, E01, E06-E09, E14 and E16 (production parts), E20, E26, E27, E33, E34,
// E38 and E40's skipped branch. The fixture rows follow in tests PR B (943.4).
//
// Intended red: every row that reaches the successor seam fails at its tests-stage stub
// (successor_stub.cpp). E16, E26 and the v1-v22 preflight control pass on main; they
// pin shipped behaviour the implementation must keep. Expected figures come from the
// author's derivation script over the shipped literals (B5), never from a run.
#include "fake_ops02_update_hold.hpp"
#include "successor_fixture_digests.hpp"
#include "successor_support.hpp"

#include "contribution_review_writer_access.hpp"

#include <QSet>
#include <thread>

namespace {
using namespace storage_035_fixture;
using sd::testing::FakeOps02UpdateHoldIssuer;

constexpr MigrationAdmission busy{StorageError::busy, MigrationReason::busy};
constexpr MigrationAdmission unsupported{StorageError::invalid_options,
                                         MigrationReason::unsupported_version};
// The v1-v23 merge values of §4 and §5 (E01).
constexpr sd::SealedSuccessorLimits merge_seal{{23, 55, 294, 2'073'591}, {12, 187, 640, 700'312}};

QString text(std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

// The shipped v1-v22 manifest plus the sealed v23 step, as a caller would supply it.
MigrationManifest manifest_v23() {
    auto manifest = s3::compiled_successor();
    const auto &v23 = sd::sqlite_v23_step_data();
    MigrationStep step{v23.version, text(v23.id), {}, {}};
    for (const auto statement : v23.statements)
        step.sql.append(text(statement));
    for (const auto &o : v23.projection)
        step.expected_schema.append({text(o.type), text(o.name), text(o.table_name),
                                     o.sql ? std::optional{text(*o.sql)} : std::nullopt});
    manifest.steps.append(std::move(step));
    manifest.supported_starting_versions.append(v23.version);
    return manifest;
}

// A disposable store and its ordinary writer, closed before the file goes.
struct Store {
    s3::DisposableFile file;
    SqliteWriter writer;
    QString path() const { return file.path(); }
    void open() {
        require(writer.open(path(), s3::setup_profile) == StorageError::none,
                "The ordinary writer opens the disposable store");
    }
};

QString donor() { return qEnvironmentVariable("STORAGE_035_DONOR"); }

// An authentic populated v23 store: the pinned v22 donor through the real private rebuild.
void build_v23(const s3::DisposableFile &file) {
    require(QFile::copy(donor(), file.path()), "Copy the stopped STORAGE-021 v22 donor");
    auto inspected = sd::inspect_v22_pre_open(file.path(), s3::setup_profile);
    require(std::holds_alternative<sd::V22PreOpenWitness>(inspected), "Authenticate the v22 donor");
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
            "Open the v22 donor");
    const auto result = s3::collect_migration<MigrationResult>([&](auto done) {
        return sd::enqueue_v23_rebuild(
            std::get<sd::V22PreOpenWitness>(inspected), FakeOps02UpdateHoldIssuer::issue(),
            sd::V23RebuildAccess::acquire(writer), {}, {}, std::move(done));
    });
    s3::expect_current(result, 23, 1);
    s3::shutdown_writer(writer);
    s3::authenticate_stopped_v23(file);
}

// The E33 entry: the fixture list's v24 table under a reserved and a non-reserved ID.
constexpr std::string_view table_a =
    "CREATE TABLE fixture_successor_a(id INTEGER PRIMARY KEY, label TEXT NOT NULL)";
constexpr sd::SealedSuccessorLimits one_entry_seal{{24, 55, 295, 2'230'570},
                                                   {15, 187, 937, 1'047'655}};
EntrySpec entry_a(std::string_view id, std::string_view digest, std::string_view prefix) {
    return {24,        id,
            {table_a}, {{"table", "fixture_successor_a", "fixture_successor_a", table_a}},
            digest,    prefix};
}

const WriteBatch probe_batch{{"PRAGMA foreign_keys", {}}};

// Admits an advance and requests shutdown in the same owner turn (F3); waits for the
// completion, which has run, and the shutdown completion.
void skip(SqliteWriter &writer, std::function<void(MigrationResult)> completion) {
    const auto done = std::make_shared<int>(0);
    expect_admission(Fixture::enqueue(writer, {},
                                      [=](auto value) {
                                          completion(std::move(value));
                                          ++*done;
                                      }),
                     {});
    require(writer.shutdown([done] { ++*done; }) == StorageError::none,
            "Shutdown is requested before dispatch");
    require(QTest::qWaitFor([done] { return *done == 2; }, 10000),
            "The skipped completion and the shutdown complete");
}
} // namespace

class Storage035SuiteTests final : public QObject {
    Q_OBJECT

    s3::DisposableFile v23_;

    std::unique_ptr<Store> open_v23() {
        auto store = std::make_unique<Store>();
        v23_.copy_to(store->file);
        store->open();
        return store;
    }

  private slots:
    void initTestCase() {
        row([this] {
            require(QFileInfo(donor()).isFile(), "STORAGE_035_DONOR names the v22 donor");
            build_v23(v23_);
        });
    }

    void e00_production_list_is_empty() {
        row([] {
            require_not_stub(production());
            require(production().entries.empty(), "The production successor list is empty");
        });
    }

    void e01_shipped_list_gate() {
        row([] {
            require_not_stub(production());
            // N = 23 leaves recognized heads {22, 23} and admitted heads {23} (L5); E09 and
            // E27 observe both sets on the writer.
            shipped_list_gate(production(), merge_seal);
            const auto &once = sd::compiled_successor_catalog();
            const auto *reason = std::get_if<MigrationReason>(&once);
            require(!reason, QString("compiled_successor_catalog() refused%1")
                                 .arg(reason ? stub_note(*reason) : QString()));
            require(std::get<sd::CompiledSuccessorCatalog>(once).manifest.steps.size() == 23,
                    "The first-use compilation equals the gate's");
        });
    }

    // Real runner preflight on the shipped v1-v22 manifest: each derived limit is exact
    // (accepted; the null completion then gives invalid_work) and one less refuses. The
    // v23 increment of §4 is summed here from the sealed v23 literals.
    void e01_real_preflight_v22_prefix_and_v23_increment() {
        row([] {
            const auto admit = [](MigrationLimits limits) {
                SqliteWriter idle;
                return SqliteMigrationRunner::enqueue(
                    idle, {MigrationMode::inspect, s3::compiled_successor(), limits, {}}, {});
            };
            const MigrationLimits exact{22, 38, 292, 1'748'014 + 161'912};
            expect_admission(admit(exact), {StorageError::invalid_work, MigrationReason::none});
            for (auto field :
                 {&MigrationLimits::versions, &MigrationLimits::id_bytes,
                  &MigrationLimits::schema_objects, &MigrationLimits::manifest_utf8_bytes}) {
                auto lower = exact;
                --(lower.*field);
                expect_admission(admit(lower), {StorageError::invalid_options,
                                                MigrationReason::invalid_manifest});
            }
            const auto &v23 = sd::sqlite_v23_step_data();
            qsizetype bytes = 0;
            for (const auto statement : v23.statements)
                bytes += static_cast<qsizetype>(statement.size());
            for (const auto &o : v23.projection)
                bytes +=
                    static_cast<qsizetype>(o.type.size() + o.name.size() + o.table_name.size() +
                                           o.sql.value_or(std::string_view{}).size());
            require(bytes == 163'665 && exact.manifest_utf8_bytes + bytes == 2'073'591,
                    "v23 adds 163,665 bytes: manifest_utf8_bytes 2,073,591 at merge");
        });
    }

    void e06_production_gate() {
        row([this] {
            SqliteWriter closed;
            expect_admission(sd::enqueue_successor_advance(closed, {}, [](auto) {}),
                             {StorageError::invalid_options, MigrationReason::resource_limit});
            const auto s = open_v23();
            refuse(s->path(), {StorageError::invalid_options, MigrationReason::resource_limit},
                   [&](auto done) { return sd::enqueue_successor_advance(s->writer, {}, done); });
            (void)head(s->writer); // no fence remains
        });
    }

    void e07_off_owner_thread() {
        row([this] {
            const auto s = open_v23();
            refuse(s->path(), {StorageError::wrong_thread, MigrationReason::none}, [&](auto done) {
                MigrationAdmission seen;
                std::thread([&] { seen = Fixture::enqueue(s->writer, {}, done); }).join();
                return seen;
            });
        });
    }

    void e08_busy_writer() {
        row([this] {
            const auto s = open_v23();
            const auto admit = [&](auto done) { return Fixture::enqueue(s->writer, {}, done); };
            // Queued WriteBatch.
            const auto delivered = std::make_shared<bool>(false);
            require(s->writer.enqueue(probe_batch, [delivered](auto) { *delivered = true; }) ==
                        StorageError::none,
                    "A WriteBatch is queued");
            refuse(s->path(), busy, admit);
            require(QTest::qWaitFor([delivered] { return *delivered; }, 10000),
                    "The queued batch still runs");
            // Active work.
            std::optional<MigrationAdmission> inside;
            in_session(s->writer, [&](const auto &) { inside = admit([](auto) {}); });
            require(inside.has_value(), "Admission ran inside active work");
            expect_admission(*inside, busy);
            // Review active.
            require(sd::ContributionReviewWriterAccess::acquire(s->writer), "Review is active");
            refuse(s->path(), busy, admit);
            sd::ContributionReviewWriterAccess::release(s->writer);
            // Live v23 reservation.
            {
                const auto lease = sd::V23RebuildAccess::acquire(s->writer);
                require(s->writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                            StorageError::busy,
                        "The v23 reservation is live");
                refuse(s->path(), busy, admit);
            }
            (void)head(s->writer); // no fence remains
        });
    }

    void e09_unadmitted_heads() {
        row([] {
            Store v22;
            require(QFile::copy(donor(), v22.path()), "Copy the exact v22 donor");
            v22.open();
            refuse(v22.path(), unsupported,
                   [&](auto done) { return Fixture::enqueue(v22.writer, {}, done); });
            // Head 0 with 21 history rows: the shipped v1-v21 prefix.
            Store v21;
            {
                auto manifest = s3::compiled_successor();
                manifest.steps.removeLast();
                manifest.supported_starting_versions.removeLast();
                SqliteWriter writer;
                require(writer.open(v21.path(), s3::setup_profile) == StorageError::none,
                        "Open a fresh store");
                s3::expect_current(
                    s3::migrate(writer, s3::request(MigrationMode::advance, manifest)), 21, 21);
                s3::shutdown_writer(writer);
            }
            v21.open();
            require(head(v21.writer) == 0, "A 21-row store is recognized at head 0");
            refuse(v21.path(), unsupported,
                   [&](auto done) { return Fixture::enqueue(v21.writer, {}, done); });
        });
    }

    void e14_verify_only_production_list() {
        row([this] {
            const auto s = open_v23();
            std::optional<sd::SuccessorMeterReading> reading;
            const auto read = [&reading](auto value) { reading = value; };
            s3::expect_current(advance(s->writer, read), 23, 0);
            require(reading && reading->statement_utf8_bytes == 187,
                    "The reading's width equals the sealed 187");
            require(head(s->writer) == 23, "The writer stays open at its cached v23 head");
            s3::expect_rows(history(s->writer), s3::history23(), "Verify-only appends nothing");
            (void)s3::owner_pragmas(s->writer, probe_batch); // a WriteBatch is admitted and runs
        });
    }

    // Control: the A4 append text stays refused as ordinary work and as a batch.
    void e16_append_text_refused_at_v23() {
        row([this] {
            const auto s = open_v23();
            const auto append =
                QString("INSERT INTO main.subathon_migration_history"
                        "(version,migration_id,content_sha256) VALUES (24,'%1',X'%2')")
                    .arg(QString::fromLatin1(fixture_a_id), QString::fromLatin1(fixture_a_digest));
            std::optional<WorkError> error;
            (void)qt_test_support::run_work(
                s->writer,
                [&](auto context) {
                    const auto session = context.begin();
                    try {
                        (void)session.execute({append, {}});
                    } catch (const SqliteWorkFailure &failure) {
                        error = failure.error();
                    }
                    return QVariant(1); // uncommitted: the session rolls back
                },
                10000);
            require(error == WorkError::invalid_statement, "Ordinary work refuses the append text");
            require(s->writer.enqueue({{append, {}}}, [](auto) {}) == StorageError::invalid_batch,
                    "A batch refuses the append text");
            s3::expect_rows(history(s->writer), s3::history23(), "No history row was written");
        });
    }

    void e20_shutdown_before_dispatch() {
        row([this] {
            const auto s = open_v23();
            std::optional<MigrationResult> r;
            skip(s->writer, [&r](auto value) { r = std::move(value); });
            require(r->work.transaction == TransactionOutcome::not_started &&
                        r->work.error == WorkError::writer_unavailable &&
                        r->reason == MigrationReason::writer_unavailable && !r->report,
                    "Skipped: {not_started, writer_unavailable}, reason writer_unavailable");
        });
    }

    void e26_caller_v23_manifest() {
        row([this] {
            const auto s = open_v23();
            refuse(s->path(), {StorageError::invalid_options, MigrationReason::invalid_manifest},
                   [&](auto done) {
                       return SqliteMigrationRunner::enqueue(
                           s->writer, s3::request(MigrationMode::advance, manifest_v23()), done);
                   });
        });
    }

    void e27_recognition_charge() {
        row([this] {
            const auto s = open_v23();
            require(head(s->writer) == 23, "Production open() recognizes head 23");
            const auto charge = Fixture::recognition_charge(s->writer);
            require(charge == std::array<qsizetype, 5>{10, 1009, 324, 3704, 350'260},
                    "Recognition charge {10, 1,009, 324, 3,704, 350,260}");
            require(charge[0] <= 12 && charge[1] <= 1322 && charge[2] <= 634 && charge[3] <= 7334 &&
                        charge[4] <= 693'858,
                    "Within the recognition caps 12/187/1322 and 634/7334/693858");
        });
    }

    void e33_reserved_prefix_refused_in_production_build() {
        row([] {
            const VariantList reserved({entry_a(fixture_a_id, fixture_a_digest, fixture_a_prefix)},
                                       one_entry_seal);
            const VariantList control(
                {entry_a("successor-control-a-v1",
                         "2b3a2ebd8f4fc541d502265571597a2d1ca58e0ab640096d0426be5af5bedafe",
                         "f5a198bf1d1bd084117993e379373ad3a713a49e0dad839d1c0597bcb858eb66")},
                one_entry_seal);
            require(!sd::check_successor_literals(reserved.catalog),
                    "The production check refuses a fixture- ID");
            const auto refused = sd::compile_successor_catalog(reserved.catalog);
            const auto *reason = std::get_if<MigrationReason>(&refused);
            require(reason && *reason == MigrationReason::invalid_manifest,
                    QString("A fixture- ID compiles to invalid_manifest%1")
                        .arg(reason ? stub_note(*reason) : QString()));
            require(sd::check_successor_literals(control.catalog),
                    "check_successor_literals accepts the re-sealed non-reserved control");
            shipped_list_gate(control.catalog, one_entry_seal);
        });
    }

    void e34_fixture_digests_are_not_real() {
        row([] {
            QSet<QByteArray> real{QByteArray(s3::v23_digest)};
            for (const auto *digest : s3::step_digests)
                real.insert(digest);
            require_not_stub(production());
            for (const auto &entry : production().entries)
                real.insert(literal(entry.step_sha256_hex));
            require(!real.contains(fixture_a_digest) && !real.contains(fixture_b_digest),
                    "No fixture digest equals a v1-v23 or production entry digest");
        });
    }

    void e38_busy_before_dispatch() {
        row([this] {
            const auto s = open_v23();
            const auto result = std::make_shared<std::optional<MigrationResult>>();
            const auto ran = std::make_shared<bool>(false);
            expect_admission(Fixture::enqueue(s->writer, {},
                                              [result](auto value) { *result = std::move(value); }),
                             {});
            require(s->writer.enqueue_work(
                        [ran](auto) {
                            *ran = true;
                            return QVariant{};
                        },
                        [](auto) {}) == StorageError::busy,
                    "Work is busy in the admission turn");
            require(s->writer.enqueue(probe_batch, [ran](auto) { *ran = true; }) ==
                        StorageError::busy,
                    "A WriteBatch is busy in the admission turn");
            require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
                    "The advance completes");
            QCoreApplication::processEvents();
            require(!*ran, "Neither refused submission runs");
            s3::expect_current(result->value(), 23, 0);
        });
    }

    void e40_skipped_completion_refuses_review() {
        row([this] {
            const auto s = open_v23();
            std::optional<bool> inside;
            auto &writer = s->writer;
            skip(writer,
                 [&](auto) { inside = sd::ContributionReviewWriterAccess::acquire(writer); });
            require(inside == false, "Review acquire refuses inside the skipped completion");
            require(writer.enqueue(probe_batch, [](auto) {}) == StorageError::shutting_down,
                    "After the completion, enqueue gets shutting_down");
        });
    }
};

QTEST_GUILESS_MAIN(Storage035SuiteTests)
#include "suite_tests.moc"
