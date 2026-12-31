// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-035 (#943) tests PR A, contract r5 (docs/contracts/sqlite-successor-catalog-v1.md):
// the production-list rows of §10 through the testing friend (E00, E01, E06-E09, E14 and E16
// production parts, E20, E26, E27, E33, E34, E38, E40's skipped branch). Fixture rows: PR B.
// The rows run against the real seam (sqlite_successor_catalog.cpp and the production leaf
// sqlite_successor_entries.cpp); the implementation adds 943.9's direct real-preflight row.
// E16, E26 and the v1-v22 preflight control pin shipped behaviour. Expected figures come
// from the author's script over the shipped literals (B5), never from a run.
// E00, E01, E14 and E38 are the K17 revisions for the production list: 872.18 (#872, v24)
// and 776.95 (#776, RULES-007's v25 at N = 25), then ACCT-012's v26 at N = 26 (1046.14),
// ACCESS-001a's v27 at N = 27 (#1387, 1387.1), API-882's v28 at N = 28 (#882, 882.11) and
// #963's v29 at N = 29 (K17). With #445,
// the production advance runs to 38 (open_v38).
// #738: this file is built twice. The shipped list of catalog format 2 has the release rows, E33
// and E34, the program -old-store has all others unchanged on the list of format 1.
#include "../access_001a/v27_entry.hpp"
#include "../acct_012/v26_entry.hpp"
#include "../api_882/v28_entry.hpp"
#include "../rates_015/v24_entry.hpp"
#include "../rules_007/successor/rule_chain_vn_ddl.hpp"
#include "../rules_007/v25_entry.hpp"
#include "../storage_035/v38_entry.hpp"
#include "fake_ops02_update_hold.hpp"
#include "frozen_v38_compare.hpp"
#include "successor_fixture_digests.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"

#include "contribution_review_writer_access.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <thread>
#ifdef SUBATHON_KEYED_RECOVERY_WRITER_BASELINE
// #1252 rows A17 and A23a, placed here by advisor 1252.14 (production list).
#include "../support/keyed_recovery_writer_fixture.hpp"
namespace krf = keyed_recovery_fixture;
#endif

namespace {
using namespace storage_035_fixture;
using sd::testing::FakeOps02UpdateHoldIssuer;

constexpr MigrationAdmission busy{StorageError::busy, MigrationReason::busy};
constexpr MigrationAdmission unsupported{StorageError::invalid_options,
                                         MigrationReason::unsupported_version};
// 872.18 E01 at N = 24, script-derived from the shipped v23 literals and the contract DDL
// (PR body): limits {24, 55, 297, 2,073,591 + 812 + 157,899} and allowance {6 + 2 + 6,
// max(187, 812, 188), 2 × 324, 2 × 352,879} under K21.
constexpr sd::SealedSuccessorLimits v24_seal{{24, 55, 297, 2'232'302}, {14, 812, 648, 705'758}};
namespace v25 = rules_007_v25;
namespace v26 = acct_012_v26;
namespace v27 = access_001a_v27;
namespace v28 = api_882_v28;
namespace v29 = twitch_963_v29;
namespace v30 = rule_intake_v30;
namespace v31 = overlay_v31;
namespace v32 = scene_v32;
namespace v33 = history_v33;
namespace v34 = rate_state_v34;
namespace v35 = setup_sections_v35;
namespace v36 = restore_review_v36;
namespace v37 = timer_adjustments_v37;
namespace v38 = scene_publications_v38;
// Release 1, derived by a separate script from the frozen objects, the seeds and the ID: 212,349
// bytes of projection and 184,023 of SQL, two inspections of 412 rows and 470,676 bytes.
constexpr sd::SealedSuccessorLimits release_seal{{1, 20, 408, 396'372}, {12, 187, 824, 941'352}};

// The shipped v1-v22 manifest plus the sealed v23 step, as a caller would supply it.
MigrationManifest manifest_v23() {
    auto manifest = s3::compiled_successor();
    manifest.steps.append(to_step(sd::sqlite_v23_step_data()));
    manifest.supported_starting_versions.append(23);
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
                                                   {14, 187, 644, 701'310}};
EntrySpec entry_a(std::string_view id, std::string_view digest, std::string_view prefix) {
    return {24,        id,
            {table_a}, {{"table", "fixture_successor_a", "fixture_successor_a", table_a}},
            digest,    prefix};
}

const WriteBatch probe_batch{{"PRAGMA foreign_keys", {}}};

// Admits an advance and requests shutdown in the same owner turn (F3); waits for the
// completion, which has run, and the shutdown completion.
void skip(SqliteWriter &writer, std::function<void(MigrationResult)> completion) {
    const auto delivered = std::make_shared<int>(0), stopped = std::make_shared<int>(0);
    const auto counted = [=](MigrationResult value) {
        completion(std::move(value));
        ++*delivered;
    };
    expect_admission(Fixture::enqueue(writer, {}, counted), {});
    require(writer.shutdown([stopped] { ++*stopped; }) == StorageError::none,
            "Shutdown is requested before dispatch");
    require(QTest::qWaitFor([=] { return *delivered && *stopped; }, 10000),
            "The skipped completion and the shutdown complete");
    QCoreApplication::processEvents();
    require(*delivered == 1 && *stopped == 1, "Exactly one successor and one shutdown delivery");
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
    // 776.95: the sealed v24 head built on a stopped copy of the v23 store (the production
    // advance now continues to v25), then opened through the shipped writer.
    std::unique_ptr<Store> open_v24() {
        auto store = std::make_unique<Store>();
        v23_.copy_to(store->file);
        rates_015::build_v24(store->file);
        store->open();
        // open() succeeds even when recognition refuses, so the head is required (N776C-1).
        require(head(store->writer) == 24, "The built v24 store is recognized at head 24");
        return store;
    }
    // 776.95 at v26: the sealed v25 head built on a stopped copy of the v23 store (the production
    // advance now continues to v26), then opened through the shipped writer.
    std::unique_ptr<Store> open_v25() {
        auto store = std::make_unique<Store>();
        v23_.copy_to(store->file);
        rates_015::build_v24(store->file);
        v26::build_v25(store->file);
        store->open();
        require(head(store->writer) == 25, "The built v25 store is recognized at head 25");
        return store;
    }
    // 776.95 at v27: the sealed v26 head built on a stopped copy of the v23 store (the production
    // advance now continues to v27), then opened through the shipped writer.
    std::unique_ptr<Store> open_v26() {
        auto store = std::make_unique<Store>();
        v23_.copy_to(store->file);
        rates_015::build_v24(store->file);
        v26::build_v25(store->file);
        v27::build_v26(store->file);
        store->open();
        require(head(store->writer) == 26, "The built v26 store is recognized at head 26");
        return store;
    }
    // 776.95 at v28: the sealed v27 head built on a stopped copy of the v23 store (the production
    // advance now continues to v28), then opened through the shipped writer.
    std::unique_ptr<Store> open_v27() {
        auto store = std::make_unique<Store>();
        v23_.copy_to(store->file);
        rates_015::build_v24(store->file);
        v26::build_v25(store->file);
        v27::build_v26(store->file);
        v28::build_v27(store->file);
        store->open();
        require(head(store->writer) == 27, "The built v27 store is recognized at head 27");
        return store;
    }
    // 776.95 at v38: the sealed v28 head built on a stopped copy of the v23 store (the production
    // advance now continues to v38), then opened through the shipped writer.
    std::unique_ptr<Store> open_v28() {
        auto store = std::make_unique<Store>();
        v23_.copy_to(store->file);
        rates_015::build_v24(store->file);
        v26::build_v25(store->file);
        v27::build_v26(store->file);
        v28::build_v27(store->file);
        v29::build_v28(store->file);
        store->open();
        require(head(store->writer) == 28, "The built v28 store is recognized at head 28");
        return store;
    }
    // K17: the v23 copy advanced once to N = 38, then reopened by the same writer, which the
    // committed advance closed (#943 §8).
    std::unique_ptr<Store> open_v38() {
        auto store = open_v23();
        s3::expect_current(advance(store->writer), 38, 15);
        store->open();
        return store;
    }

    // STORAGE-049 (#1296): an empty head-22 store from a blank file; a copy of it raised to v23;
    // and a copy where W1 staged at 22 before the rebuild (head, state, slot and root present).
    s3::DisposableFile empty_v22_, empty_v23_, staged_v23_;

    // A copy of a v23 store at the routed head `at` of the production list: 23, the sealed v24
    // head (rates_015::build_v24), the sealed v25 to v28 heads (built on it in turn) or the
    // production advance to 38, with the writer open.
    std::unique_ptr<Store> routed_copy(const s3::DisposableFile &v23, qint32 at) {
        auto store = std::make_unique<Store>();
        v23.copy_to(store->file);
        if (at >= 24 && at <= 28)
            rates_015::build_v24(store->file);
        if (at >= 25 && at <= 28)
            v26::build_v25(store->file);
        if (at >= 26 && at <= 28)
            v27::build_v26(store->file);
        if (at == 27 || at == 28)
            v28::build_v27(store->file);
        if (at == 28)
            v29::build_v28(store->file);
        store->open();
        if (at == 38) {
            s3::expect_current(advance(store->writer), 38, 15);
            store->open();
        }
        require(head(store->writer) == at, QString("The store is at head %1").arg(at));
        require(routed(store->writer), QString("Head %1 is routed and not head 22").arg(at));
        return store;
    }

    // 1296.1 (b): on an empty store at a routed head W1 commits what it commits on head 22.
    void empty_routed_stages(qint32 at) {
        const auto s = routed_copy(empty_v23_, at);
        const auto where = QString("Empty routed head %1").arg(at);
        expect_w1_rows(w1_rows(s->writer), no_w1_rows(), where + " before W1");
        expect_w1(stage_initial(s->writer), SqliteBundleInitialDisposition::inserted, where);
        expect_w1_rows(w1_rows(s->writer), initial_w1_rows(), where + " after W1");
    }

    // W1 refuses with invalid_statement and changes neither the main file nor the WAL.
    void routed_refuses(Store &s, const std::string &configuration, const QString &where) {
        const auto rows = w1_rows(s.writer);
        const auto before = file_state(s.path());
        expect_w1(stage_initial(s.writer, configuration), WorkError::invalid_statement, where);
        require(file_state(s.path()) == before, where + ": main file and WAL unchanged");
        expect_w1_rows(w1_rows(s.writer), rows, where + " after W1");
    }

    // 1296.2 condition 3: the donor's only row in W1's relations is the retained configuration
    // K (bounds_tests.cpp:53, X'4b' with document X'01'). W1 with configuration W refuses.
    void retained_only_refuses(qint32 at) {
        const auto s = routed_copy(v23_, at);
        const auto where = QString("Retained-only routed head %1").arg(at);
        auto only = no_w1_rows();
        only["configurations"] = {{s3::blob("K"), s3::blob(QByteArray::fromHex("01"))}};
        expect_w1_rows(w1_rows(s->writer), only, where + " before W1");
        routed_refuses(*s, "W", where);
        expect_w1_rows(w1_rows(s->writer), only, where + " keeps only K");
    }

    // 1296.1 (b): a store with W1's own rows keeps invalid_statement for the same input, where
    // head 22 would return already_present.
    void staged_refuses(qint32 at) {
        const auto s = routed_copy(staged_v23_, at);
        const auto where = QString("Populated routed head %1").arg(at);
        expect_w1_rows(w1_rows(s->writer), initial_w1_rows(), where + " before W1");
        routed_refuses(*s, "K", where);
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
    void initTestCase() {
        row([this] { build_v23(v23_); });
        row([this] {
            build_empty_v22(empty_v22_);
            empty_v22_.copy_to(empty_v23_);
            rebuild_v23(empty_v23_);
            empty_v22_.copy_to(staged_v23_);
            SqliteWriter writer;
            require(writer.open(staged_v23_.path(), s3::setup_profile) == StorageError::none,
                    "Open the empty v22 copy");
            expect_w1(stage_initial(writer), SqliteBundleInitialDisposition::inserted,
                      "W1 at head 22");
            s3::shutdown_writer(writer);
            rebuild_v23(staged_v23_);
        });
    }

    void e00_production_list_is_v24_and_v25() {
        row([] {
            require_not_stub(production());
            const auto &entries = production().entries;
            require(
                entries.size() >= 7 && entries[0].version == 24 && entries[0].id == rates_015::id &&
                    entries[0].step_sha256_hex == rates_015::digest &&
                    entries[0].prefix_sha256_hex == rates_015::prefix && entries[1].version == 25 &&
                    entries[1].id == v25::id && entries[1].step_sha256_hex == v25::digest &&
                    entries[1].prefix_sha256_hex == v25::prefix && entries[2].version == 26 &&
                    entries[2].id == v26::id && entries[2].step_sha256_hex == v26::digest &&
                    entries[2].prefix_sha256_hex == v26::prefix && entries[3].version == 27 &&
                    entries[3].id == v27::id && entries[3].step_sha256_hex == v27::digest &&
                    entries[3].prefix_sha256_hex == v27::prefix && entries[4].version == 28 &&
                    entries[4].id == v28::id && entries[4].step_sha256_hex == v28::digest &&
                    entries[4].prefix_sha256_hex == v28::prefix && entries[5].version == 29 &&
                    entries[5].id == v29::id && entries[5].step_sha256_hex == v29::digest &&
                    entries[5].prefix_sha256_hex == v29::prefix && entries[6].version == 30 &&
                    entries[6].id == v30::id && entries[6].step_sha256_hex == v30::digest &&
                    entries[6].prefix_sha256_hex == v30::prefix,
                "The first seven entries are the sealed v24 through v30 "
                "entries");
            require(entries.size() == 15, "Fifteen successors through the scene publications");
            const auto &e = entries[7];
            require(e.version == 31 && e.version != 30 && e.version != 32 && e.id == v31::id &&
                        e.step_sha256_hex == v31::digest && e.prefix_sha256_hex == v31::prefix &&
                        std::ranges::equal(e.statements, v31::statements),
                    "M01: exact overlay step and ordered statements");
            const auto &scene = entries[8];
            require(scene.version == 32 && scene.id == v32::id &&
                        scene.step_sha256_hex == v32::digest &&
                        scene.prefix_sha256_hex == v32::prefix &&
                        std::ranges::equal(scene.statements, v32::statements),
                    "Exact scene step and ordered statements");
            const auto &days = entries[9];
            require(days.version == 33 && days.id == v33::id &&
                        days.step_sha256_hex == v33::digest &&
                        days.prefix_sha256_hex == v33::prefix &&
                        std::ranges::equal(days.statements, v33::statements),
                    "Exact past-day step and ordered statements");
            const auto &rate = entries[10];
            require(rate.version == 34 && rate.id == v34::id &&
                        rate.step_sha256_hex == v34::digest &&
                        rate.prefix_sha256_hex == v34::prefix &&
                        std::ranges::equal(rate.statements, v34::statements),
                    "Exact rate-state step and ordered statement");
            const auto &sections = entries[11];
            require(sections.version == 35 && sections.id == v35::id &&
                        sections.step_sha256_hex == v35::digest &&
                        sections.prefix_sha256_hex == v35::prefix &&
                        std::ranges::equal(sections.statements, v35::statements),
                    "Exact setup-section step and ordered statement");
            const auto &restores = entries[12];
            require(restores.version == 36 && restores.id == v36::id &&
                        restores.step_sha256_hex == v36::digest &&
                        restores.prefix_sha256_hex == v36::prefix &&
                        std::ranges::equal(restores.statements, v36::statements),
                    "Exact restore-review step and ordered statement");
            const auto &corrections = entries[13];
            require(corrections.version == 37 && corrections.id == v37::id &&
                        corrections.step_sha256_hex == v37::digest &&
                        corrections.prefix_sha256_hex == v37::prefix &&
                        std::ranges::equal(corrections.statements, v37::statements),
                    "Exact timer-adjustment step and ordered statements");
            const auto &last = entries.back();
            require(last.version == 38 && last.id == v38::id &&
                        last.step_sha256_hex == v38::digest &&
                        last.prefix_sha256_hex == v38::prefix &&
                        std::ranges::equal(last.statements, v38::statements),
                    "Exact scene-publication tail and ordered statements");
        });
    }

    void e01_earlier_production_seals() {
        row([] {
            const auto entries = production().entries;
            require(entries.size() >= 14, "Production entries through v37");
            for (const auto &seal :
                 {v24_seal, v25::seal, v26::seal, v27::seal, v28::seal, v29::seal, v30::seal,
                  v31::seal, v32::seal, v33::seal, v34::seal, v35::seal, v36::seal, v37::seal}) {
                const auto count = static_cast<std::size_t>(seal.migration.versions - 23);
                shipped_list_gate({entries.first(count), seal}, seal);
            }
        });
    }

    void e01_shipped_list_gate() {
        row([] {
            require_not_stub(production());
            // N = 38 recognizes the heads 22 to 38 and admits 23 to 38, 38 verify-only (L5).
            shipped_list_gate(production(), v38::seal);
            shipped_list_gate(production(), v38::seal, &sd::compiled_successor_catalog());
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
            require(bytes == 163'665, "v23 adds 163,665 preflight bytes (2,073,591 at merge)");
        });
    }

    // 943.9: the real runner preflight on the full v1-v23 manifest, through the private
    // preflight header, at the §4 merge limits: 2,073,591 manifest bytes are accepted and
    // 2,073,590 are refused (invalid_manifest).
    void e01_real_preflight_v1_v23() {
        row([] {
            const auto preflight = [](qsizetype bytes) {
                MigrationRequest request{
                    MigrationMode::inspect, manifest_v23(), {23, 55, 294, bytes}, {}};
                try {
                    return sd::migration_preflight(request).size() == 23;
                } catch (const MigrationFailure &failure) {
                    require(failure.reason() == MigrationReason::invalid_manifest,
                            "Preflight refuses with invalid_manifest");
                    return false;
                }
            };
            require(preflight(2'073'591), "Real preflight accepts 2,073,591 bytes for v1-v23");
            require(!preflight(2'073'590), "Real preflight refuses 2,073,590 bytes for v1-v23");
        });
    }

    void e06_production_gate() {
        row([this] {
            SqliteWriter closed; // never opened: the open store is the file witness
            const auto s = open_v23();
            const MigrationAdmission gate{StorageError::invalid_options,
                                          MigrationReason::resource_limit};
            refuse(s->path(), gate,
                   [&](auto done) { return sd::enqueue_successor_advance(closed, {}, done); });
            refuse(s->path(), gate, [&](auto done) {
                const auto admission = sd::enqueue_successor_advance(s->writer, {}, done);
                require(s->writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                            StorageError::none,
                        "Same owner turn, before any event: ordinary work is admitted (no fence)");
                return admission;
            });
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
            const auto calls = std::make_shared<int>(0);
            const auto before = file_state(s->path());
            in_session(s->writer,
                       [&](const auto &) { inside = admit([calls](auto) { ++*calls; }); });
            QCoreApplication::processEvents();
            require(inside && *calls == 0 && file_state(s->path()) == before,
                    "Admission ran inside active work; no completion, file and WAL unchanged");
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
            require(head(v22.writer) == 22, "The exact v22 donor is recognized at head 22");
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
            refuse(v22.path(), unsupported,
                   [&](auto done) { return Fixture::enqueue(v22.writer, {}, done); });
            refuse(v21.path(), unsupported,
                   [&](auto done) { return Fixture::enqueue(v21.writer, {}, done); });
        });
    }

    void e14_verify_only_production_list() {
        row([this] {
            const auto s = open_v38();
            std::optional<sd::SuccessorMeterReading> reading;
            const auto read = [&reading](auto value) { reading = value; };
            s3::expect_current(advance(s->writer, read), 38, 0);
            require(reading && reading->statement_utf8_bytes == 3'564,
                    "The reading's width equals the sealed 3,564");
            require(
                reading->statements == 69 && reading->bindings == 0 && reading->rows == 0 &&
                    reading->values == 0,
                QString(
                    "v38 remaining statements/bindings/rows/bytes %1/%2/%3/%4, expected 69/0/0/0")
                    .arg(reading->statements)
                    .arg(reading->bindings)
                    .arg(reading->rows)
                    .arg(reading->values));
            require(head(s->writer) == 38, "The writer stays open at head 38");
            s3::expect_rows(history(s->writer), v38::history38(), "Verify-only appends nothing");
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
        });
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private:
#else
  private slots:
#endif
    void release_e00_shipped_list() {
        row([] {
            require_not_stub(production());
            const auto &list = production();
            require(list.catalog_format == 2 && list.entries.size() == 1,
                    "The shipped list has catalog format 2 and one step");
            const auto &entry = list.entries.front();
            require(entry.version == 1 && entry.id == frozen_v38::release_id &&
                        entry.step_sha256_hex == frozen_v38::release_digest &&
                        entry.prefix_sha256_hex == frozen_v38::release_prefix,
                    "Version 1 with its ID, digest and prefix");
            const auto objects =
                frozen_v38::read_reference(QFINDTESTDATA("../fixtures/frozen_v38.jsonl"),
                                           text(v38::digest), text(v38::prefix))
                    .objects;
            const auto step = to_step(entry);
            require(step.sql == frozen_v38::release_statements(objects),
                    "The 195 ordered statements of the frozen objects and seeds");
            QList<CatalogObject> frozen;
            for (const auto &o : objects)
                frozen.append(
                    {o[0].bytes, o[1].bytes, o[2].bytes,
                     o[3].type == 'n' ? std::nullopt : std::optional{QString(o[3].bytes)}});
            require(step.expected_schema == frozen, "The 408 frozen objects in catalog order");
        });
    }
    // The gate, also on the first-use result, and the real preflight at the exact number of bytes
    // and one less.
    void release_e01_shipped_list_gate() {
        row([] {
            shipped_list_gate(production(), release_seal);
            shipped_list_gate(production(), release_seal, &sd::compiled_successor_catalog());
            const auto &compiled =
                std::get<sd::CompiledSuccessorCatalog>(sd::compiled_successor_catalog());
            auto limits = release_seal.migration;
            MigrationRequest exact{MigrationMode::inspect, compiled.manifest, limits, {}};
            require(sd::migration_preflight(exact, 2) == compiled.hashes, "396,372 bytes pass");
            --limits.manifest_utf8_bytes;
            MigrationRequest lower{MigrationMode::inspect, compiled.manifest, limits, {}};
            bool refused = false;
            try {
                (void)sd::migration_preflight(lower, 2);
            } catch (const MigrationFailure &failure) {
                refused = failure.reason() == MigrationReason::invalid_manifest;
            }
            require(refused, "396,371 bytes refuse with invalid_manifest");
        });
    }
    // E14 and E27 on a fresh store of release 1, reopened by the writer that the commit closed.
    void release_e14_e27_reopened() {
        row([] {
            Store s;
            s.open();
            s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                                   return sd::enqueue_fresh_store(s.writer, {}, std::move(done));
                               }),
                               1, 1);
            s.open();
            require(head(s.writer) == 1 && Fixture::recognition_charge(s.writer) ==
                                               std::array<qsizetype, 5>{6, 661, 412, 4912, 470'676},
                    "Head 1 with the recognition charge {6, 661, 412, 4,912, 470,676}");
            std::optional<sd::SuccessorMeterReading> left;
            s3::expect_current(advance(s.writer, [&left](auto value) { left = value; }), 1, 0);
            require(left && left->statement_utf8_bytes == 187 && left->statements == 0 &&
                        left->bindings == 0 && left->rows == 0 && left->values == 0,
                    "The advance uses its allowance up, at the sealed width 187");
            require(head(s.writer) == 1, "The writer stays open at head 1");
            s3::expect_rows(history(s.writer), frozen_v38::release_history(),
                            "Verify-only appends nothing");
            (void)s3::owner_pragmas(s.writer, probe_batch); // a WriteBatch is admitted and runs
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
            require_literal_digests(reserved.catalog);
            require_literal_digests(control.catalog);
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

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
    void e38_busy_before_dispatch() {
        row([this] {
            const auto s = open_v38();
            const auto result = std::make_shared<std::optional<MigrationResult>>();
            const auto ran = std::make_shared<bool>(false);
            expect_admission(Fixture::enqueue(s->writer, {},
                                              [result](auto value) { *result = std::move(value); }),
                             {});
            require(s->writer.enqueue_work([ran](auto) { return QVariant(*ran = true); },
                                           [](auto) {}) == StorageError::busy,
                    "Work is busy in the admission turn");
            require(s->writer.enqueue(probe_batch, [ran](auto) { *ran = true; }) ==
                        StorageError::busy,
                    "A WriteBatch is busy in the admission turn");
            require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
                    "The advance completes");
            QCoreApplication::processEvents();
            require(!*ran, "Neither refused submission runs");
            s3::expect_current(result->value(), 38, 0);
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

    // 776.95: the real upgrade path. The sealed v24 head advanced through the shipped writer
    // applies only v25 to v38, and its history and catalog
    // then equal those of the v23 store advanced straight to 38.
    void k17_v24_head_upgrades_to_v25() {
        row([this] {
            const auto catalog = [](SqliteWriter &writer) {
                SqlRows rows;
                in_session(writer, [&rows](const auto &session) {
                    rows = session.execute({"SELECT type,name,tbl_name,sql FROM "
                                            "main.sqlite_schema ORDER BY type,name",
                                            {}});
                });
                return rows;
            };
            const auto direct = open_v38();
            const auto upgraded = open_v24();
            require(head(upgraded->writer) == 24, "The built store is recognized at head 24");
            s3::expect_current(advance(upgraded->writer), 38, 14);
            upgraded->open();
            require(head(upgraded->writer) == 38, "The upgraded store is at head 38");
            s3::expect_rows(history(upgraded->writer), v38::history38(), "Upgraded history");
            s3::expect_rows(history(direct->writer), v38::history38(), "Direct history");
            s3::expect_rows(catalog(upgraded->writer), catalog(direct->writer),
                            "The upgraded catalog equals the direct v38 catalog");
        });
    }

    // K18/K19 drift gate (776.60, 776.95): the production v25 statements equal the rules_007
    // fixture's non-synthetic vN statements, in order and byte for byte.
    void k19_drift_gate_v25_statements() {
        row([] {
            const auto &entries = production().entries;
            require(
                entries.size() == 15 && entries[1].id == v25::id &&
                    std::ranges::equal(entries[1].statements, rules_007_successor::vn_statements),
                "The production v25 statements equal vn_statements");
        });
    }

    // RULES-007 (#776) K19 (776.84, 776.89): verified_rules007 is false at the governing
    // production rates v24 head. Labelled control: a witness that accepts by head range
    // (head >= 24) or any verified successor entry fails it.
    void k19_verified_rules007_false_at_production_rates_v24() {
        row([this] {
            const auto s = open_v24();
            bool governing = false, witness = true;
            in_session(s->writer, [&](const auto &session) {
                governing = sd::CatalogWriterAccess::governing(session);
                witness = sd::CatalogWriterAccess::verified_rules007(session);
            });
            require(governing && !witness,
                    "verified_rules007 is false at the governing rates v24 head");
        });
    }

    // RULES-007 (#776) control (i) (K19, 776.84 (i), 776.87, V776K-2, C776K-2): a verified
    // production rates-v24 store plus one test-seeded v25 history row carrying the rules_007
    // fixture vN ID and a 32-byte BLOB digest. Recognition must refuse it: catalog_mismatch,
    // "a forged row" (§7 item 6; E10, E31). Before part (a) the list ends at v24, so the
    // refusal is unsupported_version, "a head past the list": the intended red.
    void k19_rules_007_fixture_vn_row_refused() {
        row([this] {
            const auto s = open_v24();
            s3::shutdown_writer(s->writer);
            {
                auto db = QSqlDatabase::addDatabase("QSQLITE", "k19_fixture_vn_row");
                db.setDatabaseName(s->path());
                require(db.open(), "Open the stopped v24 store");
                QSqlQuery query(db);
                query.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                              "content_sha256) VALUES (25,?,?)");
                // The fixture vN identity's own ID and digest (C776T-2), so a recognition
                // that accepts that identity would pass the admission and fail this row.
                const auto &vn = sd::rules007_fixture_vn_identity;
                query.addBindValue(QString::fromUtf8(vn.id.data(), qsizetype(vn.id.size())));
                query.addBindValue(QByteArray::fromHex(
                    QByteArray(vn.step_sha256_hex.data(), qsizetype(vn.step_sha256_hex.size()))));
                require(query.exec(), "Seed the v25 history row");
                require(query.exec("SELECT typeof(content_sha256),length(content_sha256) FROM "
                                   "subathon_migration_history WHERE version=25") &&
                            query.next() && query.value(0).toString() == "blob" &&
                            query.value(1).toInt() == 32,
                        "The seeded digest is a 32-byte BLOB");
            }
            QSqlDatabase::removeDatabase("k19_fixture_vn_row");
            // A fresh writer with default options, as #776's above-vN row opens its store.
            SqliteWriter writer;
            require(writer.open(s->path(), {}) == StorageError::none,
                    "The writer opens the seeded store");
            refuse(s->path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(writer, {}, done); });
            s3::shutdown_writer(writer);
        });
    }

    // STORAGE-049 (#1296) head-22 control: W1 on the empty v22 store commits exactly
    // initial_w1_rows(), the rows the routed-head rows expect.
    void s1296_w1_empty_v22_control() {
        row([this] {
            Store s;
            empty_v22_.copy_to(s.file);
            s.open();
            expect_w1_rows(w1_rows(s.writer), no_w1_rows(), "Empty head 22 before W1");
            expect_w1(stage_initial(s.writer), SqliteBundleInitialDisposition::inserted,
                      "Empty head 22");
            expect_w1_rows(w1_rows(s.writer), initial_w1_rows(), "Empty head 22 after W1");
        });
    }
    void s1296_w1_empty_routed_v23() {
        row([this] { empty_routed_stages(23); });
    }
    void s1296_w1_empty_routed_v24() {
        row([this] { empty_routed_stages(24); });
    }
    void s1296_w1_empty_routed_v25() {
        row([this] { empty_routed_stages(25); });
    }
    void s1296_w1_retained_only_routed_v23_refuses() {
        row([this] { retained_only_refuses(23); });
    }
    void s1296_w1_retained_only_routed_v24_refuses() {
        row([this] { retained_only_refuses(24); });
    }
    void s1296_w1_retained_only_routed_v25_refuses() {
        row([this] { retained_only_refuses(25); });
    }
    // The advanced head with W1's rows is pinned by storage_021 control_tests.cpp
    // same_writer_reopen (1296.1 (b)).
    void s1296_w1_populated_routed_v23_refuses() {
        row([this] { staged_refuses(23); });
    }
    void s1296_w1_populated_routed_v24_refuses() {
        row([this] { staged_refuses(24); });
    }
#ifdef SUBATHON_KEYED_RECOVERY_WRITER_BASELINE
    // #1252 A17 (CW): open() recognition recorded a refusal on k19's stopped v24 store with the
    // forged v25 row. The keyed recovery probe and an ordinary control are invalid_work.
    void keyed_recovery_a17_recognition_refusal() {
        row([this] {
            const auto s = open_v24();
            s3::shutdown_writer(s->writer);
            { // k19's forged row: the rules_007 fixture vN identity at version 25.
                auto db = QSqlDatabase::addDatabase("QSQLITE", "a17_fixture_vn_row");
                db.setDatabaseName(s->path());
                require(db.open(), "Open the stopped v24 store");
                QSqlQuery query(db);
                query.prepare("INSERT INTO subathon_migration_history(version,migration_id,"
                              "content_sha256) VALUES (25,?,?)");
                query.addBindValue(text(sd::rules007_fixture_vn_identity.id));
                query.addBindValue(
                    QByteArray::fromHex(literal(sd::rules007_fixture_vn_identity.step_sha256_hex)));
                require(query.exec(), "Seed the forged v25 history row");
                require(query.exec("SELECT typeof(content_sha256),length(content_sha256) FROM "
                                   "subathon_migration_history WHERE version=25") &&
                            query.next() && query.value(0).toString() == "blob" &&
                            query.value(1).toInt() == 32,
                        "The seeded digest is a 32-byte BLOB");
            }
            QSqlDatabase::removeDatabase("a17_fixture_vn_row");
            SqliteWriter writer;
            require(writer.open(s->path(), {}) == StorageError::none,
                    "A new writer with D opens the seeded store");
            const auto before = file_state(s->path());
            const auto control = std::make_shared<krf::ProbeCalls>(),
                       probe = std::make_shared<krf::ProbeCalls>();
            const auto ordinary =
                writer.enqueue_work([control](auto) { return QVariant(++control->body); },
                                    [control](auto) { ++control->done; });
            const auto keyed = krf::catalog_probe(writer, probe);
            QCoreApplication::processEvents();
            require(ordinary == StorageError::invalid_work,
                    "Negative control: the ordinary work is invalid_work");
            require(keyed == StorageError::invalid_work,
                    "A17: the keyed recovery probe is invalid_work" + krf::admission_note(keyed));
            require(control->body == 0 && control->done == 0 && probe->body == 0 &&
                        probe->done == 0,
                    "No body or completion ran");
            require(file_state(s->path()) == before, "The main file and WAL are unchanged");
            s3::shutdown_writer(writer);
        });
    }

    // #1252 A23a (CW): a successor fence and a shutdown in one owner turn, as in skip(), with
    // the keyed probe before dispatch: busy, because the fence is checked before stopping_.
    void keyed_recovery_a23a_fence_then_shutdown() {
        row([this] {
            const auto s = open_v23();
            const auto catalog = [](SqliteWriter &writer) {
                SqlRows rows;
                in_session(writer, [&rows](const auto &session) {
                    rows = session.execute(
                        {"SELECT type,name,tbl_name,sql FROM main.sqlite_schema ORDER BY type,name",
                         {}});
                });
                return rows;
            };
            const auto catalog_before = catalog(s->writer), history_before = history(s->writer);
            std::optional<MigrationResult> r;
            const auto delivered = std::make_shared<int>(0), stopped = std::make_shared<int>(0);
            const auto probe = std::make_shared<krf::ProbeCalls>();
            expect_admission(Fixture::enqueue(s->writer, {},
                                              [&r, delivered](MigrationResult value) {
                                                  r = std::move(value);
                                                  ++*delivered;
                                              }),
                             {});
            require(s->writer.shutdown([stopped] { ++*stopped; }) == StorageError::none,
                    "Shutdown is requested before dispatch");
            const auto keyed = krf::catalog_probe(s->writer, probe);
            require(QTest::qWaitFor([=] { return *delivered && *stopped; }, 10000),
                    "The skipped completion and the shutdown complete");
            QCoreApplication::processEvents();
            require(keyed == StorageError::busy,
                    "A23a: the keyed recovery probe is busy" + krf::admission_note(keyed));
            require(*delivered == 1 && *stopped == 1,
                    "Exactly one successor and one shutdown delivery");
            require(r->work.transaction == TransactionOutcome::not_started &&
                        r->work.error == WorkError::writer_unavailable &&
                        r->reason == MigrationReason::writer_unavailable && !r->report,
                    "Skipped: {not_started, writer_unavailable}, reason writer_unavailable");
            require(!r->work.value, "A23a: the skipped successor has no work value (V1252T-2)");
            require(probe->body == 0 && probe->done == 0,
                    "The probe's body and completion ran 0 times");
            SqliteWriter fresh;
            require(fresh.open(s->path(), s3::setup_profile) == StorageError::none,
                    "A fresh writer opens the stopped store");
            s3::expect_rows(catalog(fresh), catalog_before, "The logical catalog is unchanged");
            s3::expect_rows(history(fresh), history_before, "The history is unchanged");
            s3::shutdown_writer(fresh);
        });
    }
#endif
};

// #1304: this suite's rows, then the fresh-store rows X01-X15 (fresh_store_tests.cpp), #1616's
// rate state (rate_sync_tests.cpp), #1635's requests (rate_request_tests.cpp) and #1574's past days
// (history_day_tests.cpp). #738's frozen v38 rows (frozen_v38_tests.cpp) run before the past days.
// All parts run.
int run_fresh_store_tests(int argc, char **argv);
int run_rate_sync_tests(int argc, char **argv);
int run_rate_request_tests(int argc, char **argv);
int run_frozen_v38_tests(int argc, char **argv);
int run_history_day_tests(int argc, char **argv);

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    Storage035SuiteTests suite;
    int rows = QTest::qExec(&suite, argc, argv);
    rows += run_fresh_store_tests(argc, argv);
#ifdef SUBATHON_OLD_STORE_CASES
    rows += run_rate_sync_tests(argc, argv);
    rows += run_rate_request_tests(argc, argv);
    return rows + run_history_day_tests(argc, argv);
#else
    return rows + run_frozen_v38_tests(argc, argv);
#endif
}
#include "suite_tests.moc"
