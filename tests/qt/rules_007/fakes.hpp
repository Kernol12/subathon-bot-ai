// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Test-only fakes for the owners RULES-007 consumes. Each is an implementation-stage
// gate: #943 (successor), #944 and intake (arrivals), #867 and MILE-07 (milestones,
// reset), the restore owner (marker), and the application owners (actions).
#include "../support/sqlite_test_support.hpp"

#include <QSet>
#include <algorithm>
#include <map>
#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/sqlite_migrations.hpp>
#include <subathon/server/sqlite_milestone_interruption.hpp>

namespace rules_007 {
using namespace subathon::server;
using namespace subathon::server::rule_chain_state;
namespace core = subathon::core;
using qt_test_support::require;

// Synthetic owner state lives in the store so it commits or rolls back with the unit.
inline const QList<QString> synthetic_ddl{
    "CREATE TABLE rules007_effects(rule BLOB NOT NULL, event BLOB NOT NULL, "
    "ms INTEGER NOT NULL CHECK(ms<>13))",
    "CREATE TABLE rules007_modifiers(name BLOB NOT NULL, active INTEGER NOT NULL)",
    "CREATE TABLE rules007_jobs(job BLOB NOT NULL)",
    "CREATE TABLE rules007_groups(source BLOB NOT NULL, occurrence BLOB NOT NULL, "
    "milestone BLOB NOT NULL, queue_order INTEGER NOT NULL, state INTEGER NOT NULL)"};

inline MigrationResult migrate(SqliteWriter &writer, MigrationMode mode,
                               MigrationManifest manifest) {
    auto state = std::make_shared<std::optional<MigrationResult>>();
    MigrationLimits limits; // As storage_003's predecessor fixture: the full projected schema.
    limits.schema_objects =
        std::max<qsizetype>(limits.schema_objects, manifest.steps.back().expected_schema.size());
    const auto admitted =
        SqliteMigrationRunner::enqueue(writer, {mode, std::move(manifest), limits, {}},
                                       [state](MigrationResult r) { *state = std::move(r); });
    if (admitted.error != StorageError::none || admitted.reason != MigrationReason::none)
        return {{},
                admitted.reason == MigrationReason::none ? MigrationReason::inspection_failed
                                                         : admitted.reason,
                {}};
    require(QTest::qWaitFor([state] { return state->has_value(); }, 60000), "Migration completes");
    return std::move(**state);
}

// #943 stand-in: the shipped v21 manifest plus one test step holding RULES-007's
// vN SQL and the synthetic owner tables, so inspection stays exact.
class FakeSuccessorCatalog final : public SuccessorCatalogPort {
  public:
    static MigrationManifest predecessor() {
        return milestone_slot_interruption_repository_manifest();
    }
    MigrationManifest manifest(const MigrationStep &vn) const {
        auto result = predecessor();
        MigrationStep step{22, vn.id, vn.sql, vn.expected_schema};
        for (const auto &ddl : synthetic_ddl) {
            step.sql.append(ddl);
            const auto name = ddl.section(' ', 2, 2).section('(', 0, 0);
            step.expected_schema.append({"table", name, name, ddl});
        }
        std::ranges::sort(step.expected_schema, [](const auto &a, const auto &b) {
            return std::tie(a.type, a.name) < std::tie(b.type, b.name);
        });
        result.steps.append(std::move(step));
        result.supported_starting_versions.append(22);
        return result;
    }
    ChainRefusal advance(SqliteWriter &writer, const MigrationStep &vn) override {
        const auto r = migrate(writer, MigrationMode::advance, manifest(vn));
        return r.reason == MigrationReason::none && r.report ? ChainRefusal::none
                                                             : ChainRefusal::conflict;
    }
};

class FakeArrivals final : public ArrivalPort {
  public:
    struct Seed {
        Arrival arrival;
        std::optional<RootCapture> capture; // nullopt: none resolves (C27)
    };
    std::vector<Seed> seeds;
    // #944 activation limit (944.9); replaced by #944's constant at implementation.
    static constexpr std::size_t activation_limit = 32768;
    // Stand-in for the size of #944's encode_rule_configuration, per #944 r2 rule 7
    // (F = 46, 944.10). Sizes unconditional, action-free rules only.
    static std::size_t encoded_bytes(const core::RuleConfigurationInput &c) {
        std::size_t n = 4 + 4 + c.configuration_ref.size() + 4 + 4 + 4; // magic, ref, limits, count
        for (const auto &r : c.rules) {
            require(
                r.common_condition.empty() && r.actions.empty() && r.excluded_rule_refs.empty() &&
                    !r.exclusive_group_ref &&
                    std::ranges::all_of(r.triggers, [](auto &t) { return t.condition.empty(); }),
                "Stand-in sizes only unconditional, action-free rules");
            n += 4 * 4 + r.rule_ref.size() + r.version_ref.size() + r.name.size() +
                 r.description.size() + 1 + 8 + 1 + 4 + 4 + 4 + 5 * r.triggers.size() + 4;
        }
        return n;
    }
    std::optional<RootCapture> active; // The configuration in force.
    std::optional<RootCapture> in_force(const SqliteWorkSession &) override { return active; }
    std::vector<Arrival> pending(const SqliteWorkSession &) override {
        std::vector<Arrival> out;
        for (const auto &s : seeds)
            out.push_back(s.arrival);
        return out;
    }
    // Gate #944: replaced by resolve_arrival_rule_configuration. Then each receipt names
    // its cfg-N with RCF1(cfg-N) retained and a valid MCA1 for its context (T776-18).
    Resolved resolve(const SqliteWorkSession &, core::ReceiptId id) override {
        for (const auto &s : seeds)
            if (s.arrival.receipt == id)
                return {s.capture ? Resolution::resolved : Resolution::none_resolves, s.capture};
        return {Resolution::not_implemented, {}}; // Unseeded: fail loudly.
    }
};

// Credits 60000 ms x 2 per "M" in the event's retained context (spec l.257/l.260),
// activates modifiers and queues chat jobs, all inside the unit's session.
class FakeActions final : public ActionOwner {
  public:
    bool fail_next = false;         // A SQLite CHECK failure: the writer reports rolled_back.
    bool oversized_context = false; // Context over 262144 bytes (C26, C34).
    bool refuse_chat = false;       // Chat actions refused by their owner (C30).
    bool bad_observation = false;   // A lineage observed for a delta action (C17 conflict).
    std::vector<std::string> dispatched;
    void fail_if_armed(const SqliteWorkSession &s) {
        if (std::exchange(fail_next, false))
            (void)s.execute({"INSERT INTO rules007_effects VALUES(X'00',X'00',13)", {}});
    }
    core::RuleOwnerResult apply(const SqliteWorkSession &s, const ActionRequest &r) override {
        fail_if_armed(s);
        const auto unit = QByteArray::fromStdString(r.event.event);
        if (std::exchange(bad_observation, false))
            return core::RuleOwnerAcceptance{
                core::RuleEventLineage{r.event.event, {}, r.event.chain.root, {}}};
        if (refuse_chat && std::holds_alternative<core::RuleChatAction>(r.payload))
            return core::RuleOwnerRefusal{"declined"};
        if (const auto *delta = std::get_if<core::RuleDeltaAction>(&r.payload)) {
            auto ms = std::stoll(std::get<core::RuleFixedDelta>(delta->delta).original_decimal);
            for (const auto &m : r.context_modifiers)
                ms *= m == "M" ? 2 : 1;
            (void)s.execute({"INSERT INTO rules007_effects VALUES(?,?,?)",
                             {QByteArray::fromStdString(r.key.rule_ref), unit, qint64(ms)}});
            return core::RuleOwnerAcceptance{core::RuleEffectObservation{
                r.key.action_ref, core::RuleTimeObservation{ms, ms, 0, 0, ms}}};
        }
        if (const auto *m = std::get_if<core::RuleActivateModifier>(&r.payload)) {
            (void)s.execute({"INSERT INTO rules007_modifiers VALUES(?,1)",
                             {QByteArray::fromStdString(m->definition_version_ref)}});
            return core::RuleOwnerAcceptance{std::monostate{}};
        }
        const auto job = r.event.event + "/" + r.key.action_ref;
        (void)s.execute({"INSERT INTO rules007_jobs VALUES(?)", {QByteArray::fromStdString(job)}});
        return core::RuleOwnerAcceptance{
            core::RuleDeliveryObservation{job, core::RuleDeliveryState::queued, 1, {}, {}}};
    }
    std::vector<std::string> modifiers(const SqliteWorkSession &s) override {
        fail_if_armed(s);
        std::vector<std::string> out(oversized_context ? 65 : 0, std::string(4096, 'z'));
        for (const auto &row : s.execute({"SELECT CAST(name AS TEXT) FROM rules007_modifiers "
                                          "WHERE active=1 ORDER BY rowid",
                                          {}}))
            out.push_back(row.at(0).toString().toStdString());
        return out;
    }
    void dispatch(const std::string &job) override { dispatched.push_back(job); }
};

// #867 and MILE-07 stand-in: the groups each source event stages, and their state.
class FakeMilestones final : public MilestonePort {
  public:
    std::map<std::string, std::vector<StagedGroup>> plan; // By source event ref.
    std::vector<StagedGroup> stage(const SqliteWorkSession &s,
                                   const chain::EventBinding &source) override {
        const auto found = plan.find(source.event);
        if (found == plan.end())
            return {};
        for (const auto &g : found->second)
            (void)s.execute({"INSERT INTO rules007_groups VALUES(?,?,?,?,0)",
                             {QByteArray::fromStdString(source.event),
                              QByteArray::fromStdString(g.occurrence_ref),
                              QByteArray::fromStdString(g.milestone_ref), qint64(g.queue_order)}});
        return found->second;
    }
    std::optional<GroupState> state(const SqliteWorkSession &s,
                                    const std::string &occurrence) override {
        const auto rows = s.execute({"SELECT state FROM rules007_groups WHERE occurrence=?",
                                     {QByteArray::fromStdString(occurrence)}});
        if (rows.isEmpty())
            return {};
        return GroupState(rows.at(0).at(0).toInt());
    }
};

// Restore owner and reset owner stand-ins write their rows through RULES-007.
struct FakeRestoreOwner {
    static ChainRefusal write_marker(RuleChainHost &host, const std::string &ref) {
        return host.record_marker(ref);
    }
};
struct FakeResetOwner {
    static ChainRefusal reset(RuleChainHost &host, ResetDecision decision) {
        return host.record_reset(decision);
    }
    static ChainRefusal authorize_replay(RuleChainHost &host, const std::string &milestone,
                                         const std::string &reset_ref) {
        return host.record_replay(milestone, reset_ref, {"replay-" + reset_ref, "operator"});
    }
};
} // namespace rules_007
