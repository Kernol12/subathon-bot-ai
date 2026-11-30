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

// R3's plan reads (#941 R3, rule-chain-state-v1.md §3.4 R6): every stored plan's full find and
// every revision's targeted read, in stored order.
struct PlanReads {
    std::vector<std::optional<core::ApplicationPlan>> plans;
    std::vector<std::optional<SqlitePlanRevisionSnapshot>> revisions;
    bool operator==(const PlanReads &) const = default;
};
PlanReads plan_reads(const s3::DisposableFile &stored) {
    const auto file = copy_of(stored);
    SqliteWriter writer;
    require(writer.open(file->path(), s3::setup_profile) == StorageError::none, "Open for R3");
    PlanReads out;
    std::exception_ptr failure;
    try {
        in_unit(writer, [&](const auto &s) {
            const SqliteApplicationPlanStore plans(s);
            QByteArray last;
            for (const auto &row : s.execute({"SELECT plan_ref,revision FROM "
                                              "subathon_plan_revisions ORDER BY plan_ref,revision",
                                              {}})) {
                const auto ref = row[0].toByteArray().toStdString();
                if (row[0].toByteArray() != last)
                    out.plans.push_back(plans.find(ref));
                last = row[0].toByteArray();
                out.revisions.push_back(
                    plans.find_revision(ref, decode_plan_revision_uint64(row[1].toByteArray())));
            }
        });
    } catch (...) {
        failure = std::current_exception();
    }
    s3::shutdown_writer(writer);
    if (failure)
        std::rethrow_exception(failure);
    return out;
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
constexpr Base plan_bases[] = {base_a, base_g, base_e, base_f1, base_f2};
constexpr const char *base_names[] = {"A", "G", "E", "F1", "F2"};
} // namespace

namespace rules_007 {
std::vector<std::string> vn_reader_rows() {
    std::vector<std::string> rows;
    for (const auto base : plan_bases)
        rows.push_back(std::string("R3: plan reads, base ") + base_names[base]);
    for (const auto &[reader, entry] : routed_rows)
        rows.push_back(std::string(reader) + ": " + entry);
    return rows;
}

void run_vn_reader_row(std::size_t index) {
    auto &f = vn_stores();
    if (index < std::size(plan_bases)) {
        // #941 R3: gate {23, vN}; legacy (and exact) revisions read byte-equal to the v23 read.
        const auto base = plan_bases[index];
        const auto at_v23 = plan_reads(*f.stores[base].at(st::S23));
        require(!at_v23.revisions.empty(), "The base holds stored plan revisions");
        require(plan_reads(*f.vn[base]) == at_v23, "vN plan reads equal the v23 reads");
        return;
    }
    const auto &[reader, name] = routed_rows[index - std::size(plan_bases)];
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
