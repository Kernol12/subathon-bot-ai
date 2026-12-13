// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-049 (#1296; advisor 1296.1 (b) and 1296.2): stores and checks for W1's initial clock
// checkpoint stage (detail::stage_clock_checkpoint_initial) above head 22. The production-list
// suite uses them for the routed heads 23, 24 and 25, the fixture-list suite for the unrouted
// fixture heads 24 and 25. "Empty" is no row in the relations that W1 writes or checks on head
// 22: the application head, states and balances, the clock checkpoint and evidence, and the
// retained configurations. Expected rows are STORAGE-003's reviewed head-22 literals.
#include "fake_ops02_update_hold.hpp"
#include "sqlite_clock_checkpoint.hpp"
#include "sqlite_successor_readers.hpp"
#include "sqlite_v23_rebuild.hpp"
#include "successor_support.hpp"

#include <map>

namespace storage_035_fixture {
using W1Result = std::variant<SqliteBundleInitialDisposition, WorkError>;
using W1Rows = std::map<QString, SqlRows>;

// A blank file through the shipped guarded v22 advance: head 22, no row in W1's relations
// (rules_007's v23_base without its W1 stage).
inline void build_empty_v22(const s3::DisposableFile &file) {
    file.create_blank();
    const auto witness = s3::candidate(file, {0, sd::ClockPredecessor::blank, {}, {}});
    SqliteWriter writer;
    require(writer.open(file.path(), s3::profile(s3::blank_advance)) == StorageError::none,
            "Open the blank store");
    s3::expect_guarded_v22_advance(writer, s3::compiled_successor(), witness);
    s3::shutdown_writer(writer);
}

// A stopped v22 store raised to v23 by the private rebuild (storage_036's advance_v23).
inline void rebuild_v23(const s3::DisposableFile &file) {
    auto inspected = sd::inspect_v22_pre_open(file.path(), s3::setup_profile);
    require(std::holds_alternative<sd::V22PreOpenWitness>(inspected), "Authentic v22 store");
    SqliteWriter writer;
    require(writer.open(file.path(), s3::setup_profile) == StorageError::none, "Open v22");
    s3::expect_current(s3::collect_migration<MigrationResult>([&](auto done) {
                           return sd::enqueue_v23_rebuild(
                               std::get<sd::V22PreOpenWitness>(inspected),
                               sd::testing::FakeOps02UpdateHoldIssuer::issue(),
                               sd::V23RebuildAccess::acquire(writer), {}, {}, std::move(done));
                       }),
                       23, 1);
    s3::shutdown_writer(writer);
}

// One committed unit that runs W1 with STORAGE-003's initial inputs (w2_w4_fixture.hpp:122-131):
// state A (active, main 10000 ms) under `configuration` with document "configuration", slot
// installation I, timer T, lineage L, operation S/J, cadence 1000 ms, ledger revision 0.
inline W1Result stage_initial(SqliteWriter &writer, const std::string &configuration = "K") {
    using namespace subathon::core;
    std::optional<W1Result> staged;
    in_session(writer, [&](const auto &session) {
        const ApplicationStateSnapshot snapshot{
            "A",
            {"E", "active"},
            configuration,
            {TimerLifecycle::Active, CountdownPhase::Main, 10000, 0, false},
            0,
            {}};
        staged = sd::stage_clock_checkpoint_initial(
            session, {{RetainedKind::configuration, configuration}, "configuration", {}}, snapshot,
            {"I", "T", "L", {"S", "J"}, 1000, 0, s3::slot_document, s3::seed_root});
    });
    require(staged.has_value(), "W1 reached its typed result");
    return *staged;
}

inline void expect_w1(const W1Result &staged, const W1Result &expected, const QString &where) {
    require(staged == expected,
            where +
                (std::holds_alternative<WorkError>(staged)
                     ? QString(": W1 returned WorkError %1").arg(int(std::get<WorkError>(staged)))
                     : QString(": W1 returned disposition %1")
                           .arg(int(std::get<SqliteBundleInitialDisposition>(staged)))));
}

// Every row of W1's relations, read in one session of the open writer.
inline W1Rows w1_rows(SqliteWriter &writer) {
    W1Rows rows;
    in_session(writer, [&rows](const auto &session) {
        const auto read = [&](const QString &name, const QString &sql) {
            rows[name] = session.execute({sql, {}});
        };
        read("head", s3::select_head);
        read("states", s3::select_state);
        read("balances", "SELECT * FROM main.subathon_app_balances");
        read("configurations", s3::select_configuration);
        read("checkpoint",
             "SELECT singleton,base_token,configuration_ref,format_version,generation,revision,"
             "root_ordinal,pending_revision,pending_ordinal,main_ms,grace_ms,cadence_ms,"
             "ledger_revision,document FROM main.subathon_clock_checkpoint");
        read("evidence",
             "SELECT revision,ordinal,kind,installation_ref,timer_ref,lineage_ref,base_token,"
             "configuration_ref,ledger_revision,operation_scope,operation_ref,episode_ref,"
             "schedule_id,nominal_ms,fold_run,member_count,link_revision,link_ordinal,page_no,"
             "format_version,document FROM main.subathon_clock_evidence ORDER BY revision,ordinal");
    });
    return rows;
}

// No row in any of W1's relations.
inline W1Rows no_w1_rows() {
    return {{"head", {}},           {"states", {}},     {"balances", {}},
            {"configurations", {}}, {"checkpoint", {}}, {"evidence", {}}};
}

// What W1 commits on an empty head-22 store with stage_initial's inputs: STORAGE-003's reviewed
// literals (structural_fixture.hpp:76-111, protected_predecessor_fixture.hpp:62-63): the K
// configuration, active state A without balances, head A, the slot at generation 1 / revision 1
// and the J root at revision 1, ordinal 0.
inline W1Rows initial_w1_rows() {
    return {{"head", s3::initial_head},
            {"states", {s3::active_state}},
            {"balances", {}},
            {"configurations", s3::initial_configuration},
            {"checkpoint", {s3::seed_slot}},
            {"evidence", {s3::seed_evidence}}};
}

inline void expect_w1_rows(const W1Rows &actual, const W1Rows &expected, const QString &where) {
    for (const auto &[name, rows] : expected) {
        require(actual.contains(name), where + ": relation " + name + " was read");
        s3::expect_rows(actual.at(name), rows, where + ": " + name);
    }
    require(actual.size() == expected.size(), where + ": the same relations");
}

// The writer's session sees a routed successor head (routed_successor) and not head 22.
inline bool routed(SqliteWriter &writer) {
    bool routed = false, v22 = true;
    in_session(writer, [&](const auto &session) {
        routed = sd::routed_successor(session);
        v22 = sd::CatalogWriterAccess::verified_v22(session);
    });
    return routed && !v22;
}

} // namespace storage_035_fixture
