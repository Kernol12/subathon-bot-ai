// SPDX-License-Identifier: GPL-3.0-or-later
#include "vn_reader_controls.hpp"

#include "../storage_036/reader_stores.hpp"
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
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none,
            "Open S23 for the vN advance");
    rules_007::FakeSuccessorCatalog successor;
    require(successor.advance(writer, {}) == rules_007::ChainRefusal::none,
            "S23 advances to fixture vN through the #943 admission");
    s3::expect_rows(
        s3::read_stopped(file, "SELECT max(version) FROM subathon_migration_history", 1),
        {{s3::integer(24)}}, "The populated store is at fixture vN (v23 + 1)");
}

// Each base's populated stores (STORAGE-036) and its S23 store advanced to fixture vN.
struct VnStores : ReaderStores {
    std::array<Owned, base_count> vn;
    VnStores() {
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
} // namespace

namespace rules_007 {
std::vector<std::string> vn_reader_rows() {
    std::vector<std::string> rows;
    for (const auto &[reader, entry] : routed_rows)
        rows.push_back(std::string(reader) + ": " + entry);
    rows.emplace_back("R7: removal receipt replay");
    return rows;
}

void run_vn_reader_row(std::size_t index) {
    auto &f = vn_stores();
    if (index == std::size(routed_rows)) {
        expect_replay(*replay_stores().s23, "S23 anchor"); // control: the routed v23 result
        expect_replay(*replay_stores().vn, "vN");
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
