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
// #738: this file is built three times. The shipped list of catalog format 2 has the release rows,
// E33 and E34, the domain list (-domain) the advance, its fence and W1 on release 1 and two later
// versions, and the program -old-store the rows on the list of format 1.
#include "../access_001a/v27_entry.hpp"
#include "../acct_012/v26_entry.hpp"
#include "../api_882/v28_entry.hpp"
#include "../rates_015/v24_entry.hpp"
#include "../rules_007/v25_entry.hpp"
#include "../storage_035/v38_entry.hpp"
#include "fake_ops02_update_hold.hpp"
#include "format2/domain_advance.hpp"
#include "format2/format2_literals.hpp"
#include "frozen_v38_compare.hpp"
#include "populated/list.hpp"
#include "successor_fixture_digests.hpp"
#include "successor_support.hpp"
#include "w1_heads.hpp"

#include "contribution_review_writer_access.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QSet>
#include <thread>
#ifdef SUBATHON_KEYED_RECOVERY_WRITER_BASELINE
// #1252 rows A17 and A23a, placed here by advisor 1252.14 (production list).
#include "../support/keyed_recovery_writer_fixture.hpp"
namespace krf = keyed_recovery_fixture;
#endif

namespace {
using namespace storage_035_fixture;
namespace domain = storage_035_domain;
using sd::testing::FakeOps02UpdateHoldIssuer;

constexpr MigrationAdmission busy{StorageError::busy, MigrationReason::busy};
constexpr MigrationAdmission unsupported{StorageError::invalid_options,
                                         MigrationReason::unsupported_version};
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
[[maybe_unused]] void build_v23(const s3::DisposableFile &file) {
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

// The same statement as the one step of catalog format 2, each ID sealed by the separate script.
constexpr sd::SealedSuccessorLimits one_step_seal{{1, 22, 4, 623}, {12, 187, 16, 3'652}};
constexpr sd::SuccessorAllowance one_step_fresh{15, 187, 10, 1'849};
VariantList one_step(std::string_view id, std::string_view digest, std::string_view prefix) {
    using namespace storage_035_format2;
    return {
        {{1, id, {table_a}, {history_index, a_table, header_table, history_table}, digest, prefix}},
        one_step_seal,
        {},
        2,
        one_step_fresh};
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
    // K17: the v23 copy advanced once to N = 38, then reopened by the same writer, which the
    // committed advance closed (#943 §8).
    std::unique_ptr<Store> open_v38() {
        auto store = open_v23();
        s3::expect_current(advance(store->writer), 38, 15);
        store->open();
        return store;
    }

    s3::DisposableFile empty_v22_; // STORAGE-049 (#1296): an empty head-22 store from a blank file.
    // #738: the same three states at release 1, stopped: empty, with only K, and with W1's rows.
    s3::DisposableFile empty_, retained_, staged_;

    // A copy of a release 1 with its writer open at version `at` of the domain list: 2 by the
    // literal step, 3 by the real guarded advance through both steps.
    std::unique_ptr<Store> open_at(qint32 at, const s3::DisposableFile *from = nullptr) {
        auto store = std::make_unique<Store>();
        (from ? *from : empty_).copy_to(store->file);
        if (at == 2)
            domain::add_second(store->file);
        if (at == 3) {
            store->open();
            domain::advance(store->writer, store->path(), 1);
        }
        reopen(*store, at);
        return store;
    }
    // Opens the stopped store after its exact header, history and schema, as one release by
    // version, ID and digest. The rows of the recognition charge are its 408, 410 or 424 objects,
    // `at` and 3.
    static void reopen(Store &store, qint32 at) {
        domain::require_version(store.path(), at);
        store.open();
        domain::require_recognition(store.writer, at);
        require(head(store.writer) == at && routed(store.writer),
                QString("Version %1 is routed and not head 22").arg(at));
    }

    // 1296.1 (b): on an empty store at a routed head W1 commits what it commits on head 22.
    static void empty_stages(Store &s, const QString &where) {
        expect_w1_rows(w1_rows(s.writer), no_w1_rows(), where + " before W1");
        expect_w1(stage_initial(s.writer), SqliteBundleInitialDisposition::inserted, where);
        expect_w1_rows(w1_rows(s.writer), initial_w1_rows(), where + " after W1");
    }
    void empty_routed_stages(qint32 at) {
        empty_stages(*open_at(at), QString("Empty routed head %1").arg(at));
    }

    // W1 refuses with invalid_statement and changes neither the main file nor the WAL.
    void routed_refuses(Store &s, const std::string &configuration, const QString &where) {
        const auto rows = w1_rows(s.writer);
        const auto before = file_state(s.path());
        expect_w1(stage_initial(s.writer, configuration), WorkError::invalid_statement, where);
        require(file_state(s.path()) == before, where + ": main file and WAL unchanged");
        expect_w1_rows(w1_rows(s.writer), rows, where + " after W1");
    }

    // 1296.2 condition 3: the store's only row in W1's relations is the retained configuration K
    // (X'4b' with document X'01', as in the donor of format 1). W1 with configuration W refuses.
    void retained_only_refuses(qint32 at) {
        const auto s = open_at(at, &retained_);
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
        const auto s = open_at(at, &staged_);
        const auto where = QString("Populated routed head %1").arg(at);
        expect_w1_rows(w1_rows(s->writer), initial_w1_rows(), where + " before W1");
        routed_refuses(*s, "K", where);
    }

    // A stopped store with one more history row, the next version with the ID and the 32-byte
    // digest of another list: v25 as the rules_007 fixture vN (C776T-2), or version 3 as the
    // populated list has it. A recognition that accepts that identity would pass the admission.
    std::unique_ptr<Store> forged() {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
        auto s = open_at(2);
        const sd::SuccessorIdentity other{3, fixture_b_id, storage_035_populated::digest_3};
#else
        auto s = open_v24();
        const auto &other = sd::rules007_fixture_vn_identity;
#endif
        s3::shutdown_writer(s->writer);
        const auto version = QString::number(other.version), id = text(other.id);
        const auto digest = QByteArray::fromHex(literal(other.step_sha256_hex));
        domain::Observer db(s->path());
        (void)db.rows(QString("INSERT INTO subathon_migration_history VALUES (%1,'%2',X'%3')")
                          .arg(version, QString(id).replace("'", "''"), digest.toHex()));
        s3::expect_rows(db.rows("SELECT migration_id,content_sha256,typeof(content_sha256),"
                                "length(content_sha256) FROM subathon_migration_history WHERE "
                                "version=" +
                                version),
                        {{id, digest, "blob", s3::integer(32)}}, "The seeded digest is a BLOB");
        return s;
    }

  private slots:
    void initTestCase() {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
        row([this] {
            domain::build(empty_, 1);
            empty_.copy_to(retained_);
            (void)domain::Observer(retained_.path())
                .rows("INSERT INTO subathon_retained_configurations VALUES (X'4b',X'01')");
            empty_.copy_to(staged_);
            SqliteWriter writer;
            require(writer.open(staged_.path(), s3::setup_profile) == StorageError::none,
                    "Open the empty release 1");
            expect_w1(stage_initial(writer), SqliteBundleInitialDisposition::inserted,
                      "W1 at release 1");
            s3::shutdown_writer(writer);
        });
#elif defined(SUBATHON_OLD_STORE_CASES)
        row([this] { build_v23(v23_); });
        row([this] { build_empty_v22(empty_v22_); });
#endif
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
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

    void e01_shipped_list_gate() {
        row([] {
            require_not_stub(production());
            // N = 38 recognizes the heads 22 to 38 and admits 23 to 38, 38 verify-only (L5).
            shipped_list_gate(production(), v38::seal);
            shipped_list_gate(production(), v38::seal, &sd::compiled_successor_catalog());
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

    // The live v23 reservation alone, until its code goes (B27).
    void e08_live_v23_reservation() {
        row([this] {
            const auto s = open_v23();
            {
                const auto lease = sd::V23RebuildAccess::acquire(s->writer);
                require(s->writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                            StorageError::busy,
                        "The v23 reservation is live");
                refuse(s->path(), busy,
                       [&](auto done) { return Fixture::enqueue(s->writer, {}, done); });
            }
            (void)head(s->writer); // no fence remains
        });
    }

#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
  private slots:
#else
  private:
#endif
    void e07_off_owner_thread() {
        row([this] {
            const auto s = open_at(1);
            refuse(s->path(), {StorageError::wrong_thread, MigrationReason::none}, [&](auto done) {
                MigrationAdmission seen;
                std::thread([&] { seen = Fixture::enqueue(s->writer, {}, done); }).join();
                return seen;
            });
        });
    }

    void e08_busy_writer() {
        row([this] {
            const auto s = open_at(1);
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
            // B27: the live fence of a real advance, which stays when the v23 reservation goes.
            const auto done = std::make_shared<QList<MigrationResult>>();
            expect_admission(admit([done](auto value) { done->append(std::move(value)); }), {});
            require(s->writer.enqueue_work([calls](auto) { return QVariant(++*calls); },
                                           [calls](auto) { ++*calls; }) == StorageError::busy,
                    "Ordinary work is busy under the fence");
            expect_admission(admit([calls](auto) { ++*calls; }), busy);
            require(QTest::qWaitFor([done] { return !done->isEmpty(); }, 10000),
                    "The first advance completes");
            QCoreApplication::processEvents();
            require(done->size() == 1 && *calls == 0, "It alone ran, and once");
            s3::expect_current(done->front(), 3, 2);
            reopen(*s, 3);
            (void)head(s->writer); // no fence remains
        });
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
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

#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
  private slots:
#else
  private:
#endif
    // Control: the A4 append text stays refused as ordinary work and as a batch.
    void e16_append_text_refused_at_v1() {
        row([this] {
            const auto s = open_at(1);
            const auto append =
                QString("INSERT INTO main.subathon_migration_history"
                        "(version,migration_id,content_sha256) VALUES (2,'%1',X'%2')")
                    .arg(text(domain::id_2), text(domain::digest_2));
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
            s3::expect_rows(history(s->writer), domain::history(1), "No history row was written");
        });
    }

    void e20_shutdown_before_dispatch() {
        row([this] {
            const auto s = open_at(1);
            std::optional<MigrationResult> r;
            skip(s->writer, [&r](auto value) { r = std::move(value); });
            require(r->work.transaction == TransactionOutcome::not_started &&
                        r->work.error == WorkError::writer_unavailable &&
                        r->reason == MigrationReason::writer_unavailable && !r->report,
                    "Skipped: {not_started, writer_unavailable}, reason writer_unavailable");
        });
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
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

#if defined(SUBATHON_OLD_STORE_CASES) || defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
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
            const auto seal = s.file.seal();
            s.open();
            require(head(s.writer) == 1 && Fixture::recognition_charge(s.writer) ==
                                               std::array<qsizetype, 5>{6, 661, 412, 4912, 470'676},
                    "Head 1 with the recognition charge {6, 661, 412, 4,912, 470,676}");
            // #738: E06 and E26 on this store. The public entries refuse before a fence, a callback
            // or a byte, and the owner goes on with the advance below.
            SqliteWriter closed; // never opened
            const MigrationAdmission gate{StorageError::invalid_options,
                                          MigrationReason::resource_limit};
            const QList<std::shared_ptr<const int>> refusals{
                refuse(s.path(), gate,
                       [&](auto done) { return sd::enqueue_successor_advance(closed, {}, done); }),
                refuse(s.path(), gate,
                       [&](auto done) {
                           const auto admission = sd::enqueue_successor_advance(s.writer, {}, done);
                           require(s.writer.enqueue_work([](auto) { return QVariant{}; },
                                                         [](auto) {}) == StorageError::none,
                                   "Same owner turn, before any event: ordinary work is admitted");
                           return admission;
                       }),
                refuse(s.path(), {StorageError::invalid_options, MigrationReason::invalid_manifest},
                       [&](auto done) {
                           return SqliteMigrationRunner::enqueue(
                               s.writer, s3::request(MigrationMode::advance, manifest_v23()), done);
                       })};
            std::optional<sd::SuccessorMeterReading> left;
            s3::expect_current(advance(s.writer, [&left](auto value) { left = value; }), 1, 0);
            require(left && left->statement_utf8_bytes == 187 && left->statements == 0 &&
                        left->bindings == 0 && left->rows == 0 && left->values == 0,
                    "The advance uses its allowance up, at the sealed width 187");
            require(head(s.writer) == 1, "The writer stays open at head 1");
            s3::expect_rows(history(s.writer), frozen_v38::release_history(),
                            "Verify-only appends nothing");
            (void)s3::owner_pragmas(s.writer, probe_batch); // a WriteBatch is admitted and runs
            s3::shutdown_writer(s.writer);
            for (const auto &calls : refusals)
                require(*calls == 0, "No refusal calls back, also not after the shutdown");
            require(s.file.seal() == seal, "The stopped store keeps its bytes");
        });
    }

    // STORAGE-049 (#1296) control on the shipped list: W1 on a new store of release 1.
    void s1296_w1_empty_release_control() {
        row([] {
            Store s;
            s.open();
            s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                                   return sd::enqueue_fresh_store(s.writer, {}, std::move(done));
                               }),
                               1, 1);
            s.open();
            require(head(s.writer) == 1 && routed(s.writer), "Release 1 is routed");
            empty_stages(s, "Empty release 1");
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
        row([] {
            const auto reserved = one_step(
                fixture_a_id, "6ba01ae4740cf1b4da83adbfcf31b9bb8d8b8be77cbf27352ed5e1aebfb1e957",
                "3b158795110a23d864b122e1c42b692360c9db882fb05ea47cad050a9a706c1b");
            const auto control =
                one_step("successor-control-a-v1",
                         "c747d6adef86f05c96147fcec7eaf83eacb7ecd97088775d838b041605c1041a",
                         "7c61b2063ee52470b7bcff1a7f1a48e38d779fad41e52ab63e2f6b8f434a52ea");
            for (const auto *list : {&reserved.catalog, &control.catalog}) {
                require_literal_digests(*list);
                const auto raw = QByteArray::fromHex(literal(list->entries[0].step_sha256_hex));
                require(QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex() ==
                            literal(list->entries[0].prefix_sha256_hex),
                        "The prefix is the SHA-256 of the one raw digest");
            }
            require(!sd::check_successor_literals(reserved.catalog),
                    "The production check refuses a fixture- ID");
            const auto refused = sd::compile_successor_catalog(reserved.catalog);
            const auto *reason = std::get_if<MigrationReason>(&refused);
            require(reason && *reason == MigrationReason::invalid_manifest,
                    "A fixture- ID compiles to invalid_manifest");
            require(sd::check_successor_literals(control.catalog),
                    "check_successor_literals accepts the re-sealed non-reserved control");
            const auto compiled = sd::compile_successor_catalog(control.catalog);
            shipped_list_gate(control.catalog, one_step_seal, &compiled);
            const auto &fresh = std::get<sd::CompiledSuccessorCatalog>(compiled).fresh;
            require(fresh && same(*fresh, one_step_fresh), "The sealed fresh allowance");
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

#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
  private slots:
#else
  private:
#endif
    void e38_busy_before_dispatch() {
        row([this] {
            const auto s = open_at(3); // after a real advance from version 1, and reopened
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
            s3::expect_current(result->value(), 3, 0);
        });
    }

    void e40_skipped_completion_refuses_review() {
        row([this] {
            const auto s = open_at(1);
            std::optional<bool> inside;
            auto &writer = s->writer;
            skip(writer,
                 [&](auto) { inside = sd::ContributionReviewWriterAccess::acquire(writer); });
            require(inside == false, "Review acquire refuses inside the skipped completion");
            require(writer.enqueue(probe_batch, [](auto) {}) == StorageError::shutting_down,
                    "After the completion, enqueue gets shutting_down");
        });
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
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

#if defined(SUBATHON_OLD_STORE_CASES) || defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
  private slots:
#else
  private:
#endif
    // RULES-007 (#776) control (i) (K19, 776.84 (i), 776.87, V776K-2, C776K-2): a verified store
    // plus one test-seeded row of the next version with the ID and digest of another list.
    // Recognition must refuse it: catalog_mismatch, "a forged row" (§7 item 6; E10, E31).
    void k19_rules_007_fixture_vn_row_refused() {
        row([this] {
            const auto s = forged();
            // A fresh writer with default options, as #776's above-vN row opens its store.
            SqliteWriter writer;
            require(writer.open(s->path(), {}) == StorageError::none,
                    "The writer opens the seeded store");
            refuse(s->path(), {StorageError::invalid_options, MigrationReason::catalog_mismatch},
                   [&](auto done) { return Fixture::enqueue(writer, {}, done); });
            s3::shutdown_writer(writer);
        });
    }

#ifdef SUBATHON_OLD_STORE_CASES
  private slots:
#else
  private:
#endif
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
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
  private slots:
#else
  private:
#endif
    void s1296_w1_empty_routed_v1() {
        row([this] { empty_routed_stages(1); });
    }
    void s1296_w1_empty_routed_v2() {
        row([this] { empty_routed_stages(2); });
    }
    void s1296_w1_empty_routed_v3() {
        row([this] { empty_routed_stages(3); });
    }
    void s1296_w1_retained_only_routed_v1_refuses() {
        row([this] { retained_only_refuses(1); });
    }
    void s1296_w1_retained_only_routed_v2_refuses() {
        row([this] { retained_only_refuses(2); });
    }
    void s1296_w1_retained_only_routed_v3_refuses() {
        row([this] { retained_only_refuses(3); });
    }
    // The advanced head with W1's rows is pinned by storage_021 control_tests.cpp
    // same_writer_reopen (1296.1 (b)).
    void s1296_w1_populated_routed_v1_refuses() {
        row([this] { staged_refuses(1); });
    }
    void s1296_w1_populated_routed_v2_refuses() {
        row([this] { staged_refuses(2); });
    }
#ifdef SUBATHON_KEYED_RECOVERY_WRITER_BASELINE
#if defined(SUBATHON_OLD_STORE_CASES) || defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
  private slots:
#else
  private:
#endif
    // #1252 A17 (CW): open() recognition recorded a refusal on k19's stopped store with the
    // forged row. The keyed recovery probe and an ordinary control are invalid_work.
    void keyed_recovery_a17_recognition_refusal() {
        row([this] {
            const auto s = forged();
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

#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
  private slots:
#else
  private:
#endif
    // #1252 A23a (CW): a successor fence and a shutdown in one owner turn, as in skip(), with
    // the keyed probe before dispatch: busy, because the fence is checked before stopping_.
    void keyed_recovery_a23a_fence_then_shutdown() {
        row([this] {
            const auto s = open_at(1);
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

// #1304 and #738: the three programs run this suite's rows. Then the shipped list has those of
// fresh_store_tests.cpp, among them X01-X07 and X10-X15, and the frozen v38 rows
// (frozen_v38_tests.cpp). The domain list has only snapshotB_upgraded there, and the old list none.
// All snapshots need SUBATHON_SNAPSHOT_CASES. X08 and X09 run only in the format-2 program
// (format2/format2_tests.cpp). All parts run.
int run_fresh_store_tests(int argc, char **argv);
int run_frozen_v38_tests(int argc, char **argv);

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    Storage035SuiteTests suite;
    int rows = QTest::qExec(&suite, argc, argv);
#if !defined(SUBATHON_OLD_STORE_CASES) && !defined(SUBATHON_SUCCESSOR_DOMAIN_LIST)
    rows += run_fresh_store_tests(argc, argv);
    rows += run_frozen_v38_tests(argc, argv);
#elif defined(SUBATHON_SUCCESSOR_DOMAIN_LIST) && defined(SUBATHON_SNAPSHOT_CASES)
    rows += run_fresh_store_tests(argc, argv);
#endif
    return rows;
}
#include "suite_tests.moc"
