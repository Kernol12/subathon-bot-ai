// SPDX-License-Identifier: GPL-3.0-or-later
#include "vn_owning_ports.hpp"

#include "../storage_021/owning_port_fixture.hpp"
#include "fakes.hpp"
#ifdef SUBATHON_RULES_007_RELEASES
#include "../storage_021/guard_stores.hpp"
#endif

namespace {
// #941 R3 (rate-sync-publication-v1.md l.143; rule-chain-state-v1.md §3.4 R6): with the plan
// gate {23, vN}, legacy and exact revisions read as at v23. Each row is one read of
// owning_port_controls (storage_021/control_tests.cpp), whose reviewed v23 outcome it expects,
// on the same seeded store with the same exact revisions ("010", "011", "100"), at vN.
enum Variant { legacy, e010, e011, e100, store_count };
struct Step {
    const char *stage;
    Variant store;
    std::function<void(SqliteWriter &)> body;
    // A step that opens its own writers on the copy (the V872T-1 budget check).
    std::function<void(const DisposableFile &)> on_file = {};
};
template <class Read> auto reads(Read read, std::uint64_t rev, bool chain = false) {
    return [read, rev, chain](SqliteWriter &w) {
        committed_work(w, [&](auto s) { read(s, rev, chain); });
    };
}
auto refuses(std::size_t port, Port read, std::uint64_t rev, bool chain = false) {
    return [port, read, rev, chain](SqliteWriter &w) {
        owning_ports[port].refuse(w, read, rev, chain);
    };
}
// One row per owning port: its reads of owning_port_controls, in that order.
const std::pair<const char *, std::vector<Step>> rows[] = {
    {"R3 plan",
     {{"legacy", legacy, reads(plan_port, 3)},
      // I776P2b-1 (776.74): the {23, vN} gate at sqlite_application_plans.cpp:446, through
      // V872T-1's reviewed budget: the full find of plan P takes exactly 7,444 bytes.
      {"full-find budget", legacy, {}, [](const DisposableFile &f) { full_find_at(f, "vN"); }},
      {"mixed", e010, reads(plan_port, 3)},
      {"exact-dependent complete history", e010, check_exact_history},
      {"legacy with exact anchor", e100, reads(plan_port, 2)}}},
    {"R3 bundle",
     {{"legacy", legacy, reads(bundle_port, 3)},
      {"mixed", e010, reads(bundle_port, 3)},
      {"exact-dependent current revision", e011, check_exact_inputs}}},
    {"R3 hold",
     {{"legacy", legacy, reads(hold_port, 3)},
      {"legacy before exact", e010, reads(hold_port, 1)},
      {"mixed", e010, reads(hold_port, 3)},
      {"exact-dependent captured revision", e010, check_exact_hold}}},
    {"R3 reference capture",
     {{"legacy", legacy, reads(capture_port, 3)},
      {"exact-dependent initial revision", e100, refuses(3, capture_port, 1)}}},
};

// The seeded v23 store and its exact variants, built as owning_port_controls builds them, then
// each advanced to fixture vN through the #943 admission over the rules_007 list (L2).
struct VnSeeded {
    std::array<DisposableFile, store_count> files;
    VnSeeded() {
#ifdef SUBATHON_RULES_007_RELEASES
        // #738: version 1 with W1, capture A, plan P and the three holds, from the program of the
        // guard. The old v23 store with the same rows is only compared with it.
        pinned_donor = qEnvironmentVariable("STORAGE_021_DONOR");
        const DisposableFile seeded;
        require(!QFileInfo::exists(seeded.path()) &&
                    QProcess::execute(SUBATHON_GUARD_PROGRAM,
                                      {"--export-h1", "owning", seeded.path()}) == 0,
                "The producer of version 1 exits normally");
        expect_first(seeded, Kind::owning);
        const auto verify = exact_rows(1);
#else
        Fixture f(qEnvironmentVariable("STORAGE_021_DONOR"));
        seed_owning_ports(f);
        commit_v23(f);
        shutdown_writer(f.writer);
        const auto &seeded = f.file;
        const auto verify = verify_exact;
#endif
        seeded.copy_to(files[legacy]);
        seeded.copy_to(files[e100]);
        install_exact(files[e100], 1, true);
        verify(files[e100], "100");
        seeded.copy_to(files[e010]);
        install_exact(files[e010], 2, true);
        verify(files[e010], "010");
        files[e010].copy_to(files[e011]);
        install_exact(files[e011], 3, false);
        verify(files[e011], "011");
        for (const auto &file : files) {
            const auto before = rules_007::picture(file.path());
            SqliteWriter writer;
            require(writer.open(file.path(), setup_profile) == StorageError::none,
                    "Open the seeded v23 store");
            require(rules_007::picture(file.path()) == before, "The open changes nothing");
#ifdef SUBATHON_RULES_007_RELEASES
            expect_contents(file.path(), Kind::owning, &file != &files[legacy]);
#endif
            rules_007::FakeSuccessorCatalog successor;
            require(successor.advance(writer, {}) == rules_007::ChainRefusal::none,
                    "The seeded store advances to fixture vN through the #943 admission");
#ifdef SUBATHON_RULES_007_RELEASES
            require(successor.applied == 2, "Both later steps");
            rules_007::expect_advanced(file.path(), before.tables);
#else
            expect_rows(
                read_stopped(file, "SELECT max(version) FROM subathon_migration_history", 1),
                {{integer(25)}}, "The seeded store is at fixture vN (v25, K19)");
#endif
        }
    }
};
VnSeeded &seeded() {
    static VnSeeded stores;
    return stores;
}
} // namespace

namespace rules_007 {
std::vector<std::string> vn_owning_port_rows() {
    std::vector<std::string> names;
    for (const auto &row : rows)
        names.emplace_back(row.first);
    return names;
}

void run_vn_owning_port_row(std::size_t index) {
    for (const auto &step : rows[index].second) {
        DisposableFile file;
        seeded().files[step.store].copy_to(file);
        if (step.on_file) {
            try {
                step.on_file(file);
            } catch (const std::exception &e) {
                require(false, QString("%1: %2").arg(step.stage, e.what()));
            }
            continue;
        }
        const FileState before{main_digest(file.path()), wal_bytes(file.path())};
        SqliteWriter writer;
        require(writer.open(file.path(), setup_profile) == StorageError::none, "Normal vN reopen");
        std::optional<std::string> failure;
        try {
            step.body(writer);
        } catch (const std::exception &e) {
            failure = e.what();
        }
        shutdown_writer(writer);
        require(!failure,
                QString("%1: %2").arg(step.stage, QString::fromStdString(failure.value_or(""))));
        require(FileState{main_digest(file.path()), wal_bytes(file.path())} == before &&
                    !QFileInfo::exists(file.path() + "-journal"),
                "Main and WAL bytes are unchanged and no rollback journal remains");
    }
}
} // namespace rules_007
