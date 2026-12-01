// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR2b: readers R7-R13 (credential-removal-sql-v1.md r2 R7-R13, D7, D9)
// on the #730 fixture lists, in their own translation unit so storage_036/reader_stores.hpp stays
// apart from the storage_021 fixture (RULES-007 precedent, rules_007/vn_reader_controls.cpp).
// - fixture26: each STORAGE-036 normal entry on its populated store advanced to 26 from v23, a
//   built v24 and a built v25 expects its reviewed v21 literal (D7: routed_successor gains
//   verified_v26). R8-R13 check the reviewed STORAGE-036 cells (routed v25 result = reviewed v21
//   literal, the RULES-007 vN precedent at vn_reader_controls.cpp:7-9; 730.27); full-value
//   comparison applies to R3, the R7 manual save and the R7 replays.
//   V730R-9 and V730R-10 ride on these entries: the milestone class checks run in E3 pending,
//   the delivery-job catalog selection in E3 stranded (delivery_jobs.cpp:421, via
//   milestone_sql::catalog()), and the fallback validations in every entry. V730R-9's per-job
//   release check in stranded() (:429-433) and the application start fence (:202) have their own
//   R10 delivery rows below (V730P2B-1). R7's removal replay
//   expects the reviewed removal receipt; its manual save and replay equal the same inputs on the
//   v25 baseline.
// - fixture27 and fixture26other: over-acceptance controls. routed_successor is false at head 27
//   and under another identity at 26, so each family runs its v21 top-row marker check (e.g.
//   sqlite_rate_overrides.cpp:640-655) on a top row of 27 or 26 and refuses as STORAGE-036's
//   reviewed refusal cell expects. A range or version-only routing turns these rows red.
#include "../storage_036/reader_stores.hpp"
#include "v26_entry.hpp"

#include <QString>
#include <functional>

namespace {
// Where an over-acceptance control runs, for its row name (T730P2B-4).
#if SESSION_016_FIXTURE_V27
[[maybe_unused]] constexpr const char *control_where = "at head 27";
#else
[[maybe_unused]] constexpr const char *control_where = "under another identity at 26";
#endif
namespace s35 = storage_035_fixture;
using Row = std::pair<QString, std::function<void()>>;

// The #941 readers and the STORAGE-036 entries that exercise them (vn_reader_controls.cpp:11-16).
constexpr std::pair<const char *, const char *> routed_rows[] = {
    {"R7", "E7 rates"},    {"R8", "E6 definition"},     {"R8", "E6 instance"},
    {"R9", "E5 lookup"},   {"R9", "E5 resolution"},     {"R9", "E5 active"},
    {"R10", "E3 pending"}, {"R10", "E3 interrupted"},   {"R10", "E3 stranded"},
    {"R11", "E4 preview"}, {"R11", "E4 read"},          {"R12", "E1 dense"},
    {"R12", "E1 tagged"},  {"R12", "E1 contradictory"}, {"R13", "E2 preview"},
    {"R13", "E2 lookup"}};
constexpr const char *readers[] = {"R7", "R8", "R9", "R10", "R11", "R12", "R13"};

// Brings a stopped v23 store to `base` with the list's own entries outside the writer (776.95);
// with `advance`, the guarded mechanism then applies every entry above it.
void bring(const s3::DisposableFile &file, int base, bool advance = true) {
    const auto &list = s35::production();
    for (const auto &e : list.entries)
        if (e.version <= base)
            session_016_v26::apply_step(file, e.statements, e.version, e.id, e.step_sha256_hex);
    if (!advance)
        return;
    const auto top = list.entries.back().version;
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
            "Open the populated store for the advance");
    s3::expect_current(s35::advance(writer), top, top - base);
    s3::shutdown_writer(writer);
}

// The populated stores, built once and released before main returns (T730P2B-3): their fixtures
// hold Qt SQL connections, which must close while the QCoreApplication exists.
std::unique_ptr<ReaderStores> &stores_holder() {
    static std::unique_ptr<ReaderStores> stores;
    return stores;
}
ReaderStores &reader_stores() {
    auto &stores = stores_holder();
    if (!stores) {
        stores = std::make_unique<ReaderStores>();
        stores->build_a();
        stores->build_g();
        stores->build_e();
        stores->build_financial(false);
        stores->build_financial(true);
    }
    return *stores;
}
// Each reader base's S23 store brought to `base` (and advanced, or not), built once.
const s3::DisposableFile &at(Base reader_base, int base, bool advance = true) {
    static std::map<std::tuple<int, int, bool>, Owned> cache;
    auto &file = cache[{reader_base, base, advance}];
    if (!file) {
        file = copy_of(*reader_stores().stores[reader_base].at(st::S23));
        bring(*file, base, advance);
    }
    return *file;
}

// Runs every entry of `reader` on a fresh copy of its store; `refused` picks the refusal cell.
void reader_row(const char *reader, int base, bool refused) {
    QStringList failures;
    for (const auto &[r, name] : routed_rows) {
        if (QString(r) != reader)
            continue;
        const auto &entries = reader_stores().entries;
        const auto entry = std::ranges::find_if(
            entries, [&](const ReaderEntry &e) { return e.name == QByteArray(name); });
        require(entry != entries.end(), "The STORAGE-036 entry exists");
        const auto file = copy_of(at(entry->base, base));
        const auto before = file->seal();
        SqliteWriter writer;
        require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
                "The ordinary writer opens the store");
        try {
            (refused ? entry->refused : entry->value)(writer);
        } catch (const std::exception &e) {
            failures << QString("%1: %2").arg(name, e.what());
        }
        s3::shutdown_writer(writer);
        if (!(entry->writes && !refused) &&
            !(file->seal() == before && !QFileInfo::exists(file->path() + "-journal")))
            failures << QString("%1: the stopped file changed").arg(name);
    }
    require(failures.isEmpty(), failures.join(" | "));
}

// R7 removal: base E's S23 copy with the reviewed temporary removal committed through the shipped
// save_removal (vn_reader_controls.cpp:52-78), then brought to `base` and advanced.
[[maybe_unused]] const s3::DisposableFile &removal_store(int base) {
    static std::map<int, Owned> cache;
    auto &file = cache[base];
    if (file)
        return *file;
    file = copy_of(*reader_stores().stores[base_e].at(st::S23));
    const auto expected = rm::example(rm::Start::temporary).expected_preview();
    SqliteWriter writer;
    require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
            "Open S23 for the removal");
    in_unit(writer, [&](const auto &s) {
        const SqliteRateOverrideUnit unit(s);
        rate_fixture::Authority source(rm::permitted()), saver(rm::permitted());
        const auto trust = rate_fixture::literal_rate_trust();
        const auto previewed = unit.preview_removal(source, trust, expected.edit, expected.basis);
        const auto *p = std::get_if<RateRemovalPreview>(&previewed);
        require(p && std::holds_alternative<RateRemovalReceiptSelection>(
                         unit.save_removal(saver, trust, p->edit, *p, p->basis,
                                           [] { return std::optional<std::int64_t>{}; })),
                "SETUP: the shipped removal commits at S23");
    });
    s3::shutdown_writer(writer);
    bring(*file, base);
    return *file;
}
// The committed removal recovers as a retained receipt equal to the reviewed removal oracle.
[[maybe_unused]] void removal_replay(int base) {
    const auto file = copy_of(removal_store(base));
    SqliteWriter writer;
    require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
            "Open the replay store");
    std::optional<std::string> failure;
    try {
        in_unit(writer, [](const auto &s) {
            const auto expected = rm::example(rm::Start::temporary).expected_preview();
            rate_fixture::Authority source(rm::permitted());
            const auto result = SqliteRateOverrideUnit(s).recover_removal(
                source, rate_fixture::literal_rate_trust(), expected.edit, expected);
            const auto *receipt = std::get_if<RateRemovalReceiptSelection>(&result);
            require(receipt != nullptr, "Recovery verifies the exact committed removal closure");
            rm::expect_receipt(*receipt, RateReceiptOrigin::retained, expected);
        });
    } catch (const std::exception &e) {
        failure = e.what();
    }
    s3::shutdown_writer(writer);
    require(!failure, QString::fromStdString(failure.value_or("")));
}

// R7 manual save (776.76): one pinned introduction on head T with test-chosen refs.
const RateOverrideEdit manual_save = rm::pin("K7", "T", "V7", "Q7", "J7", "CAD", "JPY", "110");
struct ManualSave {
    RateEditPreview preview;
    RateReceiptSelection receipt;
    std::vector<SqlRows> image; // the committed rate rows after the save
};
// Previews and saves `manual_save` on `file`, sampling acceptance time 0.
[[maybe_unused]] ManualSave save_manual(const s3::DisposableFile &file) {
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
            "Open the manual-save store");
    std::optional<ManualSave> out;
    std::optional<std::string> failure;
    try {
        in_unit(writer, [&](const auto &s) {
            const SqliteRateOverrideUnit unit(s);
            rate_fixture::Authority source(rm::permitted()), saver(rm::permitted());
            const auto trust = rate_fixture::literal_rate_trust();
            const auto previewed =
                unit.preview(source, trust, manual_save, rate_fixture::empty_basis);
            const auto *p = std::get_if<RateEditPreview>(&previewed);
            require(p != nullptr, "The manual introduction previews on head T");
            const auto saved = unit.save(saver, trust, p->edit, *p, p->basis,
                                         [] { return std::optional<std::int64_t>{0}; });
            const auto *r = std::get_if<RateReceiptSelection>(&saved);
            require(r != nullptr, "The manual introduction saves");
            out = ManualSave{*p, *r, {}};
        });
    } catch (const std::exception &e) {
        failure = e.what();
    }
    s3::shutdown_writer(writer);
    require(!failure, QString::fromStdString(failure.value_or("")));
    for (const auto *sql :
         {rate_fixture::revision_rows, rate_fixture::observation_rows, rate_fixture::decision_rows,
          rate_fixture::occurrence_rows, rate_fixture::head_rows})
        out->image.push_back(s3::read_stopped(file, sql, 256));
    return *out;
}
// Full equality (vn_reader_controls.cpp:162-187): every edit and receipt field, the candidate as
// its snapshot encoding, the ordered exact changes, and the committed rate rows.
[[maybe_unused]] void expect_same(const ManualSave &a, const ManualSave &b) {
    const auto edit = [](const RateOverrideEdit &e) {
        const auto &o = e.override_input;
        return std::tie(e.installation, e.operation, e.base, e.successor, e.replacement,
                        o.override_ref, o.kind, o.from_currency, o.to_currency, o.original_decimal,
                        o.decision_ref, o.actor_ref, o.reason, o.recorded_at_utc_ms);
    };
    const auto receipt = [](const RateReceiptSelection &r) {
        return std::tie(r.origin, r.receipt.decision, r.receipt.base, r.receipt.successor,
                        r.receipt.introduced, r.receipt.replaced);
    };
    const auto &pa = a.preview, &pb = b.preview;
    require(edit(pa.edit) == edit(pb.edit) && pa.basis.policy_ref == pb.basis.policy_ref &&
                pa.basis.observations.empty() && pb.basis.observations.empty() &&
                pa.basis.edges.empty() && pb.basis.edges.empty() &&
                rate_fixture::snapshot_bytes(pa.proposal.candidate) ==
                    rate_fixture::snapshot_bytes(pb.proposal.candidate) &&
                pa.proposal.replaced_override_ref == pb.proposal.replaced_override_ref &&
                receipt(a.receipt) == receipt(b.receipt) && a.image == b.image,
            "The preview, receipt and committed rate rows equal the v25 baseline");
    rate_fixture::expect_changes(pb.proposal.affected_rates, pa.proposal.affected_rates);
    rate_fixture::expect_changes(b.receipt.receipt.changes, a.receipt.receipt.changes);
}
[[maybe_unused]] void manual_save_row(int base) {
    std::optional<ManualSave> v25;
    try {
        v25 = save_manual(*copy_of(at(base_e, 25, false)));
    } catch (const std::exception &e) {
        require(false, QString("SETUP v25 baseline: %1").arg(e.what()));
    }
    expect_same(save_manual(*copy_of(at(base_e, base))), *v25);
}
// The manual save committed at S23 (its routed result there, C776P2b-1), then brought to `base`
// and advanced to 26, replays through the shipped recover as a retained receipt equal to it.
[[maybe_unused]] void manual_replay_row(int base) {
    const auto file = copy_of(*reader_stores().stores[base_e].at(st::S23));
    const auto saved = save_manual(*file);
    bring(*file, base);
    SqliteWriter writer;
    require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
            "Open the manual replay store");
    std::optional<std::string> failure;
    try {
        in_unit(writer, [&](const auto &s) {
            rate_fixture::Authority source(rm::permitted());
            const auto result = SqliteRateOverrideUnit(s).recover(
                source, rate_fixture::literal_rate_trust(), manual_save, saved.preview);
            const auto *r = std::get_if<RateReceiptSelection>(&result);
            require(r != nullptr, "Recovery verifies the committed manual save");
            const auto &a = r->receipt, &b = saved.receipt.receipt;
            require(r->origin == RateReceiptOrigin::retained && a.decision == b.decision &&
                        a.base == b.base && a.successor == b.successor &&
                        a.introduced == b.introduced && a.replaced == b.replaced,
                    "The replay retains the saved receipt");
            rate_fixture::expect_changes(a.changes, b.changes);
        });
    } catch (const std::exception &e) {
        failure = e.what();
    }
    s3::shutdown_writer(writer);
    require(!failure, QString::fromStdString(failure.value_or("")));
}
// V730P2B-1: STORAGE-027's milestone application delivery (readers_tests.cpp:864-1032) rebuilt at
// v21: the original job enrolled in a real grouped application track and its head released; then
// either dispatched to sending revision 2, or stopped while queued by the exact Stop at v21. The
// stopped v21 file takes the reader stores' successor path (derive: W1 v22, the private v23), then
// the #730 list from `base`. The original credit is live::Fixture's, so its timer can finish.
const DeliveryJobKey delivery_key{finance::original, "original-job"};
struct DeliveryPorts final : DeliveryDispatchAuthority, DeliveryAdapter {
    std::vector<DeliveryJob> started;
    bool allows(const DeliveryJob &) override { return true; }
    void start(DeliveryJob job) override { started.push_back(std::move(job)); }
};
DeliveryDispatchCompletion dispatch(SqliteWriter &writer, std::shared_ptr<DeliveryPorts> ports) {
    return finance::completed<DeliveryDispatchCompletion>([&](auto done) {
        return dispatch_delivery_job(writer, delivery_key, 1, ports, ports, std::move(done));
    });
}
const s3::DisposableFile &delivery_store(bool stopped, int base) {
    static std::map<std::pair<bool, int>, Owned> cache;
    auto &file = cache[{stopped, base}];
    if (file)
        return *file;
    live::Fixture fin(finance::OriginalCredit{.milestone = true}, {}, false);
    auto &f = fin.file;
    report(migrate(*f.writer,
                   {MigrationMode::advance, connector_intake_repository_manifest(), {}, {}}),
           CatalogState::current, 20, 20, 1);
    reopen_financial(f, finance::limits());
    f.write([&](const auto &s) {
        require(SqliteAccountSessionUnit(s, {}).insert_installation(
                    {{"install", "epoch"}, "revision"}) == LifecycleWriteResult::staged,
                "SETUP: the command installation");
        const core::MilestoneCompletion completion{"target-35", "milestone-v1", 35000000, 40000000,
                                                   "ctx"};
        require(initialize_milestone_track(
                    s, {edit::track,
                        "cfg",
                        "milestone-v1",
                        "application-prefix",
                        {{"target-35", 35000000}},
                        std::vector<MilestoneTrackSeed::Member>{
                            {completion, finance::original, finance::achievement}}}),
                "SETUP: the grouped application job");
    });
    finance::normal(finance::completed<MilestoneReleaseCompletion>([&](auto done) {
                        return release_milestone_head(*f.writer, finance::achievement,
                                                      std::move(done));
                    }).work);
    if (!stopped) {
        const auto sent = dispatch(*f.writer, std::make_shared<DeliveryPorts>());
        require(sent.result && sent.result->disposition == DeliveryDisposition::changed,
                "SETUP: the released job is sending at revision 2");
    }
    advance_financial(f);
    if (stopped) {
        Authority owner;
        const auto key = stop("stop-application-delivery",
                              {edit::track, finance::achievement, finance::original},
                              QueueChoice::continue_queue);
        f.write([&](const auto &s) {
            require(stage_command(s, owner, key).disposition == Disposition::committed,
                    "SETUP: Stop commits the exact application delivery fence");
        });
    }
    // W1 admits a stopped predecessor clock only (sqlite_clock_checkpoint.cpp:180-182), as
    // build_financial finishes its timer (reader_stores.hpp:722-725).
    fin.move("finish-for-w1",
             {core::TimerLifecycle::Finished, core::CountdownPhase::Main, 0, 0, false});
    file = std::move(derive(snapshot(f.path))[st::S23]);
    bring(*file, base);
    return *file;
}
// R10 delivery class check (delivery_jobs.cpp:429-433): the sending job's stranded page holds its
// attempt at revision 2 (readers_tests.cpp:1026-1031); with its group's release removed, the
// v21-class check finds an unreleased job past revision 1 and the family refuses
// invalid_stored_data. With `refused` (routing off) both reads take the catalog refusal.
void delivery_class_row(int base, bool refused) {
    const auto stranded = [](const SqliteWorkSession &s) {
        const auto page = SqliteDeliveryJobStore(s).stranded({}, 1);
        require(page.attempts.size() == 1 && page.attempts[0].sending_revision == 2 &&
                    page.attempts[0].key.job_ref == delivery_key.job_ref,
                "stranded() returns the sending attempt at revision 2");
    };
    const auto read = [&](bool tampered) {
        const auto file = copy_of(delivery_store(false, base));
        if (tampered)
            alter(*file, "UPDATE subathon_milestone_groups SET released=0");
        const auto before = file->seal();
        SqliteWriter writer;
        require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
                "Open the delivery store");
        std::optional<std::string> failure;
        try {
            tampered || refused ? refuses(writer, stranded) : in_unit(writer, stranded);
        } catch (const std::exception &e) {
            failure = e.what();
        }
        s3::shutdown_writer(writer);
        require(!failure, QString("%1: %2").arg(tampered ? "unreleased" : "released",
                                                QString::fromStdString(failure.value_or(""))));
        require(file->seal() == before, "The stopped file is unchanged");
    };
    read(false);
    read(true);
}
// R10 delivery start fence (delivery_jobs.cpp:202): the stopped queued application job's dispatch
// is refused by the fence and starts nothing (readers_tests.cpp:1019-1022). With `refused`
// (routing off) the dispatch does not change the job and starts nothing. Either way the stopped
// main file and WAL are unchanged (C730P2B-1; credential-removal-sql-v1.md:203).
void delivery_fence_row(int base, bool refused) {
    const auto file = copy_of(delivery_store(true, base));
    const auto before = file->seal();
    SqliteWriter writer;
    require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
            "Open the stopped delivery store");
    auto ports = std::make_shared<DeliveryPorts>();
    const auto result = dispatch(writer, ports);
    s3::shutdown_writer(writer);
    require(ports->started.empty(), "Dispatch starts nothing");
    if (refused)
        require(!(result.result && result.result->disposition == DeliveryDisposition::changed),
                "Dispatch does not change the stopped job");
    else
        require(result.result && result.result->disposition == DeliveryDisposition::refused,
                "The start fence refuses the stopped application job");
    require(file->seal() == before, "The refused dispatch leaves the stopped file unchanged");
}
} // namespace

namespace session_016 {
// Releases the populated stores (catalog_host_tests.cpp calls it after the rows).
void release_reader_stores() { stores_holder().reset(); }
// The PR2b reader rows of this build (catalog_host_tests.cpp runs them).
std::vector<Row> reader_rows() {
    std::vector<Row> rows;
#if SESSION_016_FIXTURE_V27 || SESSION_016_FIXTURE_OTHER_V26
    for (const auto *reader : readers)
        rows.emplace_back(
            QString("%1 routing off %2 (over-acceptance control)").arg(reader, control_where),
            [reader] { reader_row(reader, 23, true); });
    rows.emplace_back(QString("R10 delivery class check routing off %1 (over-acceptance control)")
                          .arg(control_where),
                      [] { delivery_class_row(23, true); });
    rows.emplace_back(QString("R10 delivery start fence routing off %1 (over-acceptance control)")
                          .arg(control_where),
                      [] { delivery_fence_row(23, true); });
#else
    for (const int base : {23, 24, 25}) {
        for (const auto *reader : readers)
            rows.emplace_back(QString("%1 from v%2").arg(reader).arg(base),
                              [reader, base] { reader_row(reader, base, false); });
        rows.emplace_back(QString("R7 removal replay from v%1").arg(base),
                          [base] { removal_replay(base); });
        rows.emplace_back(QString("R7 manual save from v%1").arg(base),
                          [base] { manual_save_row(base); });
        rows.emplace_back(QString("R7 manual replay from v%1").arg(base),
                          [base] { manual_replay_row(base); });
        rows.emplace_back(QString("R10 delivery class check from v%1").arg(base),
                          [base] { delivery_class_row(base, false); });
        rows.emplace_back(QString("R10 delivery start fence from v%1").arg(base),
                          [base] { delivery_fence_row(base, false); });
    }
#endif
    return rows;
}
} // namespace session_016
