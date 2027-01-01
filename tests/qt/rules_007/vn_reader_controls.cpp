// SPDX-License-Identifier: GPL-3.0-or-later
#include "vn_reader_controls.hpp"

#include "../storage_036/reader_stores.hpp"
#ifdef SUBATHON_RULES_007_RELEASES
#include "../storage_036/domain_stores.hpp"
#endif
#include "fakes.hpp"

namespace {
// #941 readers R7-R13 (rate-sync-publication-v1.md l.147-153; rule-chain-state-v1.md §3.4 R7)
// and the STORAGE-036 normal entries that exercise them. Each expects its routed v23 result:
// the entry's reviewed v21 literal, which the S23 cells of reader_routing_tests.cpp expect.
constexpr std::pair<const char *, const char *> routed_rows[] = {
    {"R7", "E7 rates"},          {"R8", "E6 definition"},   {"R8", "E6 instance"},
    {"R9", "E5 lookup"},         {"R9", "E5 resolution"},   {"R9", "E5 active"},
    {"R10", "E3 pending"},       {"R10", "E3 interrupted"}, {"R11", "E4 preview"},
    {"R11", "E4 read"},          {"R12", "E1 dense"},       {"R12", "E1 tagged"},
    {"R12", "E1 contradictory"}, {"R13", "E2 preview"},     {"R13", "E2 lookup"}};

// Advances a stopped store to fixture vN through the #943 admission over the rules_007 list (L2).
void advance_to_vn(const s3::DisposableFile &file) {
    const auto before = rules_007::picture(file.path());
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
            "Open S23 for the vN advance");
    require(rules_007::picture(file.path()) == before, "The open changes nothing");
#ifdef SUBATHON_RULES_007_RELEASES
    rules_007::expect_head(file.path(), 1);
#endif
    rules_007::FakeSuccessorCatalog successor;
    require(successor.advance(writer, {}) == rules_007::ChainRefusal::none,
            "S23 advances to fixture vN through the #943 admission");
#ifdef SUBATHON_RULES_007_RELEASES
    require(successor.applied == 2, "Both later steps");
    rules_007::expect_advanced(file.path(), before.tables);
#else
    s3::expect_rows(
        s3::read_stopped(file, "SELECT max(version) FROM subathon_migration_history", 1),
        {{s3::integer(25)}}, "The populated store is at fixture vN (v25, K19)");
#endif
}
#ifdef SUBATHON_RULES_007_RELEASES
// #738: the stopped v21 store P of a family, and in the place of its S23 the version 1 with every
// row of it. The comparison with P names the four plan columns of v23 and the new empty tables.
Stores derive_release(Owned p) {
    Stores out;
    out[st::S23] = release_store(p.get());
    out[st::P] = std::move(p);
    return out;
}
#endif

// Each base's populated stores (STORAGE-036) and its S23 store advanced to fixture vN.
struct VnStores : ReaderStores {
    std::array<Owned, base_count> vn;
    VnStores() {
#ifdef SUBATHON_RULES_007_RELEASES
        derived = derive_release;
#endif
        build_a();
        build_g();
        build_e();
        build_financial(false);
        build_financial(true);
        for (int base = 0; base < base_count; ++base) {
            vn[base] = copy_of(*stores[base].at(st::S23));
            advance_to_vn(*vn[base]);
        }
    }
};
VnStores &vn_stores() {
    static VnStores stores;
    return stores;
}

// R7 receipt replay (776.75): base E's S23 copy with the reviewed temporary removal committed
// through the shipped save_removal (as E7 saves it), and that copy advanced to fixture vN.
struct ReplayStores {
    Owned s23, vn;
};
const ReplayStores &replay_stores() {
    static const ReplayStores stores = [] {
        ReplayStores out{copy_of(*vn_stores().stores[base_e].at(st::S23)), nullptr};
        const auto expected = rm::example(rm::Start::temporary).expected_preview();
        SqliteWriter writer;
        require(writer.open(out.s23->path(), s3::setup_profile) == StorageError::none,
                "Open S23 for the removal");
        in_unit(writer, [&](const auto &s) {
            const SqliteRateOverrideUnit unit(s);
            rate_fixture::Authority source(rm::permitted()), saver(rm::permitted());
            const auto trust = rate_fixture::literal_rate_trust();
            const auto previewed =
                unit.preview_removal(source, trust, expected.edit, expected.basis);
            const auto *p = std::get_if<RateRemovalPreview>(&previewed);
            require(p && std::holds_alternative<RateRemovalReceiptSelection>(
                             unit.save_removal(saver, trust, p->edit, *p, p->basis,
                                               [] { return std::optional<std::int64_t>{}; })),
                    "SETUP: the shipped removal commits at S23");
        });
        s3::shutdown_writer(writer);
        out.vn = copy_of(*out.s23);
        advance_to_vn(*out.vn);
        return out;
    }();
    return stores;
}

// Recovers the committed removal on a copy of `stored`: a retained receipt equal to the reviewed
// removal oracle (rm::expect_receipt over Example::expected_preview(), as rm::expect_recovered).
void expect_replay(const s3::DisposableFile &stored, const char *step) {
    const auto file = copy_of(stored);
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
    require(!failure, QString("%1: %2").arg(step, QString::fromStdString(failure.value_or(""))));
}

// R7 manual save (776.76): one new pinned introduction on head T, with fresh refs and a pair that
// the reviewed removal grants permit (CAD/JPY, removal_test::permitted()). Test-chosen inputs.
const RateOverrideEdit manual_save = rm::pin("K7", "T", "V7", "Q7", "J7", "CAD", "JPY", "110");
struct ManualSave {
    RateEditPreview preview;
    RateReceiptSelection receipt;
    std::vector<SqlRows> image; // The committed rate rows after the save (C776P2b-2).
};
// The committed rate rows (rate_fixture::rate_image's queries) of a stopped store.
std::vector<SqlRows> rate_rows(const s3::DisposableFile &file) {
    std::vector<SqlRows> image;
    for (const auto *sql :
         {rate_fixture::revision_rows, rate_fixture::observation_rows, rate_fixture::decision_rows,
          rate_fixture::occurrence_rows, rate_fixture::head_rows})
        image.push_back(s3::read_stopped(file, sql, 256));
    return image;
}
// Previews and saves `manual_save` on `file` itself, sampling acceptance time 0.
ManualSave save_manual_on(const s3::DisposableFile &file, const char *step);
// The same on a copy of `stored`.
ManualSave save_manual(const s3::DisposableFile &stored, const char *step) {
    const auto file = copy_of(stored);
    return save_manual_on(*file, step);
}
ManualSave save_manual_on(const s3::DisposableFile &file, const char *step) {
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
    require(!failure, QString("%1: %2").arg(step, QString::fromStdString(failure.value_or(""))));
    out->image = rate_rows(file);
    return *out;
}
// Full equality: every edit and receipt field, the candidate as its shipped snapshot encoding,
// and the ordered exact changes (rate_fixture::expect_changes).
void expect_same(const ManualSave &a, const ManualSave &b) {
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
                receipt(a.receipt) == receipt(b.receipt),
            "vN preview and receipt equal the S23 routed result");
    rate_fixture::expect_changes(pb.proposal.affected_rates, pa.proposal.affected_rates);
    rate_fixture::expect_changes(b.receipt.receipt.changes, a.receipt.receipt.changes);
}

// C776P2b-1 (776.78): base E's S23 copy with `manual_save` committed through the shipped save,
// and that copy advanced to fixture vN. The saved preview and receipt are kept for the replay.
struct ManualReplayStores {
    Owned s23, vn;
    ManualSave saved;
};
const ManualReplayStores &manual_replay_stores() {
    static const ManualReplayStores stores = [] {
        ManualReplayStores out{copy_of(*vn_stores().stores[base_e].at(st::S23)), nullptr, {}};
        out.saved = save_manual_on(*out.s23, "SETUP: the shipped manual save commits at S23");
        out.vn = copy_of(*out.s23);
        advance_to_vn(*out.vn);
        return out;
    }();
    return stores;
}
// Replays the committed manual save on a copy of `stored` through the shipped recover (retry
// path, sqlite_rate_overrides.cpp:1210-1230): a retained receipt equal to the saved one.
void expect_manual_replay(const s3::DisposableFile &stored, const ManualSave &saved,
                          const char *step) {
    const auto file = copy_of(stored);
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
    require(!failure, QString("%1: %2").arg(step, QString::fromStdString(failure.value_or(""))));
}
} // namespace

namespace rules_007 {
std::vector<std::string> vn_reader_rows() {
    std::vector<std::string> rows;
    for (const auto &[reader, entry] : routed_rows)
        rows.push_back(std::string(reader) + ": " + entry);
    rows.emplace_back("R7: removal receipt replay");
    rows.emplace_back("R7: manual save");
    rows.emplace_back("R7: manual receipt replay");
    rows.emplace_back("R7: manual save committed rows");
    return rows;
}

void run_vn_reader_row(std::size_t index) {
    auto &f = vn_stores();
    if (index == std::size(routed_rows)) {
        expect_replay(*replay_stores().s23, "S23 anchor"); // control: the routed v23 result
        expect_replay(*replay_stores().vn, "vN");
        return;
    }
    if (index == std::size(routed_rows) + 1) {
        // Anchor (control): the S23 routed result, origin and identity from the inputs.
        const auto v23 = save_manual(*f.stores[base_e].at(st::S23), "S23 anchor");
        const auto &r = v23.receipt;
        require(r.origin == RateReceiptOrigin::newly_staged && r.receipt.decision == "J7" &&
                    r.receipt.base == "T" && r.receipt.successor == "V7" &&
                    r.receipt.introduced == "Q7" && !r.receipt.replaced,
                "S23 anchor: newly staged, with the chosen decision, base, successor and override");
        // Differential (#941 R7): the same inputs on a fresh vN copy give the v23 result in full.
        expect_same(v23, save_manual(*f.vn[base_e], "vN"));
        return;
    }
    if (index == std::size(routed_rows) + 2) {
        // C776P2b-1: the S23 anchor is a control; the vN replay is the red step.
        const auto &m = manual_replay_stores();
        expect_manual_replay(*m.s23, m.saved, "S23 anchor");
        expect_manual_replay(*m.vn, m.saved, "vN");
        return;
    }
    if (index == std::size(routed_rows) + 3) {
        // C776P2b-2 (#941 R7 "byte-for-byte"): the committed rate rows after the same manual
        // save on fresh S23 and vN copies are equal.
        const auto v23 = save_manual(*f.stores[base_e].at(st::S23), "S23 anchor");
        const auto vn = save_manual(*f.vn[base_e], "vN");
        require(vn.image == v23.image, "vN committed rate rows equal the S23 routed result");
        return;
    }
    const auto &[reader, name] = routed_rows[index];
    const auto entry = std::ranges::find_if(
        f.entries, [&](const ReaderEntry &e) { return e.name == QByteArray(name); });
    require(entry != f.entries.end(), "The STORAGE-036 entry exists");
    const auto file = copy_of(*f.vn[entry->base]);
    const auto before = file->seal();
    SqliteWriter writer;
    require(writer.open(file->path(), s3::setup_profile) == StorageError::none,
            "The ordinary writer opens the vN store");
    std::exception_ptr failure;
    try {
        entry->value(
            writer); // the routed v23 result (776.64: routing at vN is the implementation's)
    } catch (...) {
        failure = std::current_exception();
    }
    s3::shutdown_writer(writer);
    if (failure)
        std::rethrow_exception(failure);
    require(entry->writes ||
                (file->seal() == before && !QFileInfo::exists(file->path() + "-journal")),
            "The stopped vN file is unchanged");
}
} // namespace rules_007
