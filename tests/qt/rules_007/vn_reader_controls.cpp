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
            SqliteWriter writer;
            require(writer.open(vn[base]->path(), s3::setup_profile) == StorageError::none,
                    "Open S23 for the vN advance");
            rules_007::FakeSuccessorCatalog successor;
            require(successor.advance(writer, {}) == rules_007::ChainRefusal::none,
                    "S23 advances to fixture vN through the #943 admission");
            s3::expect_rows(s3::read_stopped(*vn[base],
                                             "SELECT max(version) FROM subathon_migration_history",
                                             1),
                            {{s3::integer(24)}}, "The populated store is at fixture vN (v23 + 1)");
        }
    }
};
VnStores &vn_stores() {
    static VnStores stores;
    return stores;
}
} // namespace

namespace rules_007 {
std::vector<std::string> vn_reader_rows() {
    std::vector<std::string> rows;
    for (const auto &[reader, entry] : routed_rows)
        rows.push_back(std::string(reader) + ": " + entry);
    return rows;
}

void run_vn_reader_row(std::size_t index) {
    auto &f = vn_stores();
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
