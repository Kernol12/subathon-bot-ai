// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Test-only fakes for the owners RULES-007 consumes. Each is an implementation-stage
// gate: #943 (successor), #944 and intake (arrivals), #867 and MILE-07 (milestones,
// reset), the restore owner (marker), and the application owners (actions).
#include "../storage_035/successor_support.hpp"
#include "../support/sqlite_test_support.hpp"
#include "sqlite_successor_catalog.hpp"
#ifdef SUBATHON_RULES_007_RELEASES // #738: the five programs on domain/, and no other user
#include "domain_stores.hpp"
#else
// The rows on the old list compare the files of a store alone.
namespace rules_007 {
inline int picture(const QString &) { return 0; }
} // namespace rules_007
#endif

#include <QSet>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/sqlite_migrations.hpp>
#include <subathon/server/sqlite_milestone_interruption.hpp>

// The successor admission's declared testing friend (sqlite_successor_catalog.hpp:58-68) is
// storage_035/successor_support.hpp's: one definition per program, since the STORAGE-036 reader
// stores (vn_reader_controls.cpp) include it too after #872.

namespace rules_007 {
namespace sqlite_detail = subathon::server::detail;
using namespace subathon::server;
using namespace subathon::server::rule_chain_state;
namespace core = subathon::core;
using qt_test_support::require;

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

// #943 stand-in. Revised baseline (776.56: "776.45 superseded by #943 L2"): vN is no longer
// placed here at v22 on v21. The rules_007 fixture successor list
// (successor/successor_fixture_entries.inc, K18) holds fixture vN (RULES-007's intended schema
// plus the synthetic owner tables) at v25 on the rates copy (K19, 776.79), and advance() runs
// the real successor admission from the v23 base. The host's `vn` is not read: the drift gate
// (successor/README.md) binds the production statements to the list's.
class FakeSuccessorCatalog final : public SuccessorCatalogPort {
  public:
    // The last caller manifest the shipped runner accepts (v21); C15's "old" inspection.
    static MigrationManifest predecessor() {
        return milestone_slot_interruption_repository_manifest();
    }
    // The compiled fixture list (v1-v23, the rates copy and vN) with step N replaced by `vn`.
    static MigrationManifest manifest(const MigrationStep &vn) {
        const auto &compiled = sqlite_detail::compiled_successor_catalog();
        require(std::holds_alternative<sqlite_detail::CompiledSuccessorCatalog>(compiled),
                "The rules_007 fixture list compiles");
        auto result = std::get<sqlite_detail::CompiledSuccessorCatalog>(compiled).manifest;
        auto &step = result.steps.back();
        step = {step.version, vn.id, vn.sql, vn.expected_schema};
        return result;
    }
    ChainRefusal advance(SqliteWriter &writer, const MigrationStep &step) override {
        asked.push_back(step);
        auto state = std::make_shared<std::optional<MigrationResult>>();
        const auto admitted = sqlite_detail::testing::SuccessorAdvanceFixture::enqueue(
            writer, {}, [state](MigrationResult r) { *state = std::move(r); });
        if (admitted.error != StorageError::none || admitted.reason != MigrationReason::none)
            return ChainRefusal::conflict;
        require(QTest::qWaitFor([state] { return state->has_value(); }, 60000),
                "Successor advance completes");
        const auto &r = **state;
        // Contract r5 §8 row 1: only an applied commit (>= 1 entry) closes the writer, and its
        // owner reopens. A verify-only run (applied 0) leaves it open, so nothing reopens.
        applied = r.report ? r.report->applied : -1;
        if (reopen && r.reason == MigrationReason::none && r.report && r.report->applied > 0) {
            reopen();
            ++reopened;
        }
        return r.reason == MigrationReason::none && r.report ? ChainRefusal::none
                                                             : ChainRefusal::conflict;
    }
    std::function<void()> reopen; // The writer owner's authenticated reopen (Scenario).
    // #738: the step of each call, the entries that the last run applied and the reopens.
    std::vector<MigrationStep> asked;
    qsizetype applied = -1;
    int reopened = 0;
    // Presents `changed` to successor recognition (776.65, as #943 E31/E10): the stopped copy's
    // vN history row is rewritten to the changed step's ID and digest outside the writer, and
    // the successor reason on a writer opened on the copy is returned: the admission's refusal, or
    // none after an accepted (verify-only) run.
    static MigrationReason recognize(const QString &stopped_copy, const MigrationStep &changed) {
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "rules007_changed_vn");
            db.setDatabaseName(stopped_copy);
            require(db.open(), "Open the stopped copy");
            QSqlQuery query(db);
            query.prepare("UPDATE subathon_migration_history SET migration_id=?, "
                          "content_sha256=? WHERE version=?");
            query.addBindValue(changed.id);
            query.addBindValue(migration_content_sha256(changed));
            query.addBindValue(changed.version);
            require(query.exec() && query.numRowsAffected() == 1, "Rewrite the vN history row");
        }
        QSqlDatabase::removeDatabase("rules007_changed_vn");
        const auto stopped = picture(stopped_copy);
        const auto check = qScopeGuard([&stopped_copy, before = stopped] {
            if (picture(stopped_copy) != before)
                qFatal("The run changes no file, row, object, header or history of the copy");
        });
        SqliteWriter writer;
        require(writer.open(stopped_copy, {}) == StorageError::none, "Open the changed copy");
        require(picture(stopped_copy) == stopped, "The open changes nothing of the copy");
        auto result = std::make_shared<std::optional<MigrationResult>>();
        const auto admitted = sqlite_detail::testing::SuccessorAdvanceFixture::enqueue(
            writer, {}, [result](MigrationResult r) { *result = std::move(r); });
        if (admitted.reason != MigrationReason::none) { // Refused at admission: no completion.
            require(admitted.error == StorageError::invalid_options, "§7 item 6: invalid_options");
            require(picture(stopped_copy) == stopped, "Nor does the refusal beside its writer");
            storage_003_fixture::shutdown_writer(writer);
            QCoreApplication::processEvents();
            require(!*result, "The refused admission completes nothing, the shutdown included");
            return admitted.reason;
        }
        require(admitted.error == StorageError::none, "Successor admission without a reason");
        // Accepted: the copy is at the list head, so the run is verify-only; wait for it.
        require(QTest::qWaitFor([result] { return result->has_value(); }, 60000),
                "The verify-only successor run completes");
        const auto &r = **result;
        // sqlite-successor-catalog-v1 §7 item 6: a changed copy never gets this far.
        require(r.reason == MigrationReason::none,
                "The admission refuses a changed copy, not its run");
        // `none` only with the committed verify-only report at the copy's head (V776FR-2).
        require(r.work.transaction == TransactionOutcome::committed &&
                    r.work.error == WorkError::none && r.report &&
                    r.report->state == CatalogState::current &&
                    r.report->version == changed.version &&
                    r.report->target_version == changed.version && r.report->applied == 0,
                "The accepted successor run commits a verify-only current report");
        return MigrationReason::none;
    }
};

class FakeArrivals final : public ArrivalPort {
  public:
    struct Seed {
        Arrival arrival;
        std::optional<RootCapture> capture; // nullopt: none resolves (C27)
    };
    std::vector<Seed> seeds;
    // #944 activation limit (944.9); replaced by #944 r5's rule_configuration_document_limit().
    static constexpr std::size_t activation_limit = 32768;
    // Stand-in for the size of #944's encode_rule_configuration, per #944 r5 rule 7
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

// A failure outside the std::exception hierarchy, thrown by an owner (1026.8 (4), V1026b1-4).
struct ForeignOwnerFailure {};

// Credits 60000 ms x 2 per "M" in the event's retained context (spec l.257/l.260),
// activates modifiers and queues chat jobs, all inside the unit's session.
class FakeActions final : public ActionOwner {
  public:
    bool oversized_context = false; // Context over 262144 bytes (C26, C34).
    bool refuse_chat = false;       // Chat actions refused by their owner (C30).
    bool bad_observation = false;   // A lineage observed for a delta action (C17 conflict).
    // A row may script the next apply() to throw ForeignOwnerFailure, before the unit's COMMIT.
    bool throw_foreign = false;
    std::vector<std::string> dispatched;
    core::RuleOwnerResult apply(const SqliteWorkSession &s, const ActionRequest &r) override {
        if (std::exchange(throw_foreign, false))
            throw ForeignOwnerFailure{};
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
        std::vector<std::string> out(oversized_context ? 65 : 0, std::string(4096, 'z'));
        for (const auto &row : s.execute({"SELECT CAST(name AS TEXT) FROM rules007_modifiers "
                                          "WHERE active=1 ORDER BY rowid",
                                          {}}))
            out.push_back(row.at(0).toString().toStdString());
        return out;
    }
    // A row may script dispatch to throw: the host dispatches only after the unit's COMMIT is
    // acknowledged, so this models a failure after commit (advisor 1026.8 point 4).
    bool throw_on_dispatch = false; // Fails before the claim: the job stays queued.
    // [78] (1026.14): the owner's exactly-once claim (queued -> sending). `claimed` stands for the
    // delivery store's durable claim, so it outlives a Scenario restart; `dispatched` records every
    // started job, so a second dispatch of one job would show. A row may script the next claim's
    // start to fail: that job is then claimed (sending) but not started.
    std::set<std::string> claimed;
    bool claim_then_throw = false;
    void dispatch(const std::string &job) override {
        if (throw_on_dispatch)
            throw std::runtime_error("FakeActions dispatch failure");
        claimed.insert(job);
        if (std::exchange(claim_then_throw, false))
            throw std::runtime_error("FakeActions start failure after the claim");
        dispatched.push_back(job);
    }
    // [78] (1026.14): the recovery read. Committed jobs (rules007_jobs rows commit or roll back
    // with their unit) not yet claimed, in commit order, each with the chain and the event-pass
    // unit whose anchor queued it (FakeActions names jobs event/action). A row may script an
    // owner that cannot answer.
    bool undispatched_unavailable = false;
    std::optional<std::vector<UndispatchedJob>> undispatched(const SqliteWorkSession &s) override {
        if (undispatched_unavailable)
            return std::nullopt;
        std::vector<UndispatchedJob> out;
        for (const auto &row : s.execute({"SELECT job FROM rules007_jobs ORDER BY rowid", {}})) {
            const auto job = row.at(0).toByteArray().toStdString();
            if (claimed.contains(job))
                continue;
            const auto anchor = job.substr(0, job.rfind('/'));
            const auto unit = s.execute(
                {"SELECT installation_ref,root_ref,unit_ref FROM main.subathon_rule_chain_units "
                 "WHERE anchor_ref=? AND purpose=0",
                 {QByteArray::fromStdString(anchor)}});
            if (unit.size() != 1)
                continue;
            out.push_back({{unit.at(0).at(0).toByteArray().toStdString(),
                            unit.at(0).at(1).toByteArray().toStdString()},
                           unit.at(0).at(2).toByteArray().toStdString(),
                           job});
        }
        return out;
    }
    // [69] owner-side checks (1026.5): permit, true and supported, unless a row scripts an
    // execution deny for the bound actions it selects (by payload, never by request names).
    std::function<bool(const core::RuleBoundAction &)> deny_execution;
    core::RuleGate execution(const core::RuleBoundAction &bound, std::string_view) override {
        return deny_execution && deny_execution(bound) ? core::RuleGate::deny
                                                       : core::RuleGate::permit;
    }
    // A row may script an owner without a target check (1026.6): checks_target() answers for
    // the owner, so the host asks it once per unit.
    bool silent_target = false;
    bool checks_target() const override { return !silent_target; }
    bool valid_target(const core::RuleBoundAction &) override { return true; }
    core::RuleCapability capability(const core::RuleBoundAction &) override {
        return core::RuleCapability::supported;
    }
};

// I1026-AUTH ([69], spec l.369-371): the rule author's delegated automation authority. Every
// author holds USE and GRANT for each bound request's exact tuple, as rule_simulator.cpp's
// modelled grant, unless a row scripts otherwise: a `denied` author holds complete facts with no
// allow row for a request that binds one of the listed resource values (authorization_hold), and
// `unavailable` authors get no facts (authority_unavailable). No decision depends on operation,
// slot or unit names, which [69] leaves non-normative (1026.5 (3)).
class FakeAuthority final : public AuthorityPort {
  public:
    std::map<std::string, std::set<std::string>> denied; // author -> resource values not granted
    std::set<std::string> unavailable;                   // authors with no facts
    std::optional<core::RuleActionAuthorityFacts> facts(const SqliteWorkSession &,
                                                        std::string_view author,
                                                        const core::PermissionRequest &r) override {
        const std::string who(author);
        if (unavailable.contains(who))
            return std::nullopt;
        std::vector<std::string> resource_slots;
        std::vector<core::PermissionResourceConstraint> resources;
        for (const auto &resource : r.resources) {
            resource_slots.push_back(resource.slot);
            resources.push_back(
                {resource.slot, core::PermissionResourceMode::allowed_set, {resource.resource}});
        }
        std::vector<core::PermissionQuantityDefinition> quantity_slots;
        std::vector<core::PermissionQuantityConstraint> quantities;
        for (const auto &quantity : r.quantities) {
            quantity_slots.push_back(
                {quantity.slot, quantity.unit, core::PermissionNumberKind::rational, {}, {}, 15});
            quantities.push_back({quantity.slot, quantity.unit,
                                  core::PermissionQuantityMode::closed_interval, quantity.value,
                                  quantity.value});
        }
        std::vector<core::PermissionPolicyEntry> entries;
        const auto refused = denied.find(who);
        if (refused == denied.end() ||
            std::ranges::none_of(r.resources, [&](const core::PermissionResourceBinding &bound) {
                return refused->second.contains(bound.resource);
            }))
            entries.push_back({core::PermissionOrigin::individual,
                               who,
                               {},
                               r.operation,
                               core::PermissionEffect::allow,
                               "fake-grant",
                               std::move(resources),
                               std::move(quantities)});
        return core::RuleActionAuthorityFacts{"fake-authority",
                                              {core::PermissionFactsState::complete,
                                               "fake-catalog",
                                               {{r.operation,
                                                 core::PermissionOperationClass::ordinary,
                                                 std::move(resource_slots),
                                                 std::move(quantity_slots),
                                                 {}}}},
                                              {core::PermissionOwnerState::present, "fake-owner"},
                                              {core::PermissionFactsState::complete, {}, entries},
                                              {core::PermissionFactsState::complete, {}, entries}};
    }
};

// Fixture seed rows for the FK `_occurrences.occurrence_ref` -> subathon_milestone_groups
// (776.64, revising 776.61; precedent 288.13). Shipped stage() and the milestone readers do not
// route a fixture-vN store, so no owner call is made: complete rows are INSERTed and SQLite
// enforces every NOT NULL, CHECK and FK. Every value below is synthetic test data.
// The fixture's retained configuration: arrivals' receipts and the seed app states use it.
inline constexpr auto arrival_configuration = "arrival-cfg";

namespace seed {
inline constexpr auto receipt_root = "seed-origin";      // The origin's receipt (its owner) ...
inline constexpr auto receipt_provider = "seed";         // ... under a provider no arrival uses.
inline constexpr auto operation_scope = "rules007-seed"; // subathon_app_operations key
inline constexpr auto operation_ref = "seed-origin-operation";
inline constexpr qint64 operation_kind = 0; // original: CHECK requires reversal_ref NULL
inline constexpr qint64 subject_kind = 1;   // receipt: CHECK requires contribution_id NULL
inline constexpr auto advance_explanation = "";
inline constexpr auto choices_format = "seed-choices";
inline constexpr auto choices_document = "";
inline constexpr auto plan_ref = "seed-plan"; // subathon_plan_headers/_revisions
// Revision 1: CHECK requires no parent and no override fields.
inline const QByteArray plan_revision = QByteArray::fromHex("0000000000000001");
inline constexpr auto policy_ref = "seed-policy";
// payment_evidence, monetary, missing_rate, review, evidence_policy, application, reversal,
// settlement and valuation_state; valuation_format takes its DEFAULT 0.
inline constexpr qint64 plan_enum = 0;
inline constexpr auto before_token = "seed-before"; // subathon_app_states (head, before)
inline constexpr auto after_token = "seed-after";   // subathon_app_states (after)
inline constexpr auto state_format = "seed-state";
inline constexpr auto state_document = "seed-state-document";
// lifecycle, phase, main_remaining_ms, grace_remaining_ms, awaiting_confirmation, time_debt_ms
// and balance_count.
inline constexpr qint64 state_number = 0;
inline constexpr auto definition_revision = "seed-definition"; // subathon_milestone_groups
inline constexpr qint64 target_micro_points = 1000000;
inline constexpr qint64 score_micro_points = 1000000;
inline constexpr auto completion_context = "seed-completion";
inline constexpr qint64 presentation_ms = 5000;
inline constexpr qint64 gap_ms = 0;
inline constexpr qint64 released = 0; // Unreleased.

inline QByteArray b(const char *text) { return QByteArray(text); }

// The origin operation and its FK parents, in one setup session after the receipt exists.
inline void origin(const SqliteWorkSession &s) {
    const auto receipts = s.execute({"SELECT receipt_id FROM main.subathon_receipts", {}});
    require(receipts.size() == 1, "The seed receipt is the store's only receipt");
    const auto receipt = receipts.at(0).at(0).toByteArray();
    (void)s.execute({"INSERT INTO main.subathon_plan_headers(plan_ref,event_ref,parent_event_ref,"
                     "root_event_ref,receipt_id,contribution_id,head_revision) "
                     "VALUES(?,?,NULL,?,?,NULL,?)",
                     {b(plan_ref), b(receipt_root), b(receipt_root), receipt, plan_revision}});
    (void)s.execute({"INSERT INTO main.subathon_plan_revisions(plan_ref,revision,parent_revision,"
                     "payment_evidence,monetary,missing_rate,review,evidence_policy,policy_ref,"
                     "application,reversal,settlement,valuation_state) "
                     "VALUES(?,?,NULL,?,?,?,?,?,?,?,?,?,?)",
                     {b(plan_ref), plan_revision, plan_enum, plan_enum, plan_enum, plan_enum,
                      plan_enum, b(policy_ref), plan_enum, plan_enum, plan_enum, plan_enum}});
    for (const auto *token : {before_token, after_token})
        (void)s.execute(
            {"INSERT INTO main.subathon_app_states(token,format_ref,document,"
             "configuration_ref,lifecycle,phase,main_remaining_ms,grace_remaining_ms,"
             "awaiting_confirmation,time_debt_ms,balance_count) "
             "VALUES(?,?,?,?,?,?,?,?,?,?,?)",
             {b(token), b(state_format), b(state_document), b(arrival_configuration), state_number,
              state_number, state_number, state_number, state_number, state_number, state_number}});
    (void)s.execute(
        {"INSERT INTO main.subathon_app_operations(operation_scope,operation_ref,"
         "operation_kind,subject_kind,receipt_id,contribution_id,plan_ref,plan_revision,"
         "head_token,before_token,after_token,advance_explanation,choices_format_ref,"
         "choices_document,reversal_ref) VALUES(?,?,?,?,?,NULL,?,?,?,?,?,?,?,?,NULL)",
         {b(operation_scope), b(operation_ref), operation_kind, subject_kind, receipt, b(plan_ref),
          plan_revision, b(before_token), b(before_token), b(after_token), b(advance_explanation),
          b(choices_format), b(choices_document)}});
}

// One unreleased group row under the origin operation, at the next queue position.
// One unreleased group row under the operation `scope`/`ref` (by default the origin operation).
inline void group(const SqliteWorkSession &s, const StagedGroup &g,
                  const QByteArray &scope = b(operation_scope),
                  const QByteArray &ref = b(operation_ref)) {
    (void)s.execute(
        {"INSERT INTO main.subathon_milestone_groups(occurrence_ref,operation_scope,operation_ref,"
         "queue_order,milestone_ref,definition_revision_ref,target_micro_points,"
         "score_micro_points,completion_context_ref,presentation_ms,gap_ms,released) "
         "SELECT ?,?,?,coalesce(max(queue_order),0)+1,?,?,?,?,?,?,?,? "
         "FROM main.subathon_milestone_groups",
         {QByteArray::fromStdString(g.occurrence_ref), scope, ref,
          QByteArray::fromStdString(g.milestone_ref), b(definition_revision), target_micro_points,
          score_micro_points, b(completion_context), presentation_ms, gap_ms, released}});
}
} // namespace seed

// #867 and MILE-07 stand-in: the groups each source event stages, and their state. Each staged
// group gets its seed row in subathon_milestone_groups (776.64) inside the unit's session, so it
// commits or rolls back with the unit; rules007_groups holds only the fake's own state.
class FakeMilestones final : public MilestonePort {
  public:
    std::map<std::string, std::vector<StagedGroup>> plan; // By source event ref.
    bool staged_unavailable = false; // A row may script an owner that cannot answer staged().
    // A row may script an owner that answers staged() on a read session but not inside a release
    // unit's own transaction: it answers nullopt while a release attempt with neither its unit nor
    // a closure exists, and such an attempt exists only while the release unit's own transaction
    // runs in a turn (V1026b1-6, T1026b1-16).
    bool staged_unavailable_in_unit = false;
    // A row may script the next staged() read to fail with a SQL error (a SqliteWorkFailure),
    // once, on whichever session reads it (V1026b2-6).
    bool fail_staged_sql = false;
    // A row may script the next stage() to fail with a SQL error, after the unit's captures and
    // events are written: the writer then rolls the unit back (V1026b1-1).
    bool fail_stage = false;
    // 1026.12 (Q1026-GRP): the groups are staged under the source unit's own operation, as the
    // group owner does (§3.1), so staged() reads them back by that operation. The unit's row and
    // operation exist in the unit's session when the host stages. A direct fixture call with no
    // chain unit (successor_fixture_tests' seed-group row, 776.64) stages under the seed origin
    // operation, as before 1026.12.
    std::vector<StagedGroup> stage(const SqliteWorkSession &s,
                                   const chain::EventBinding &source) override {
        if (std::exchange(fail_stage, false))
            (void)s.execute({"SELECT * FROM main.rules007_no_such_table", {}});
        const auto found = plan.find(source.event);
        if (found == plan.end())
            return {};
        const auto unit = s.execute(
            {"SELECT operation_scope,operation_ref FROM main.subathon_rule_chain_units WHERE "
             "installation_ref=? AND root_ref=? AND anchor_ref=? AND purpose=0",
             {QByteArray::fromStdString(source.chain.installation),
              QByteArray::fromStdString(source.chain.root),
              QByteArray::fromStdString(source.event)}});
        for (const auto &g : found->second) {
            if (unit.isEmpty())
                seed::group(s, g);
            else
                seed::group(s, g, unit.at(0).at(0).toByteArray(), unit.at(0).at(1).toByteArray());
            (void)s.execute({"INSERT INTO rules007_groups VALUES(?,?,?,0)",
                             {QByteArray::fromStdString(source.event),
                              QByteArray::fromStdString(g.occurrence_ref), qint64(g.queue_order)}});
        }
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
    std::optional<std::vector<StagedGroup>> staged(const SqliteWorkSession &s,
                                                   const std::string &operation_scope,
                                                   const std::string &operation_ref) override {
        if (staged_unavailable)
            return std::nullopt;
        if (std::exchange(fail_staged_sql, false))
            (void)s.execute({"SELECT * FROM main.rules007_no_such_table", {}});
        if (staged_unavailable_in_unit &&
            !s.execute({"SELECT 1 FROM main.subathon_rule_chain_attempts a WHERE a.purpose=1 AND "
                        "NOT EXISTS(SELECT 1 FROM main.subathon_rule_chain_units u WHERE "
                        "u.installation_ref=a.installation_ref AND u.root_ref=a.root_ref AND "
                        "u.unit_ref=a.unit_ref) AND NOT EXISTS(SELECT 1 FROM "
                        "main.subathon_rule_chain_closures c WHERE c.installation_ref="
                        "a.installation_ref AND c.root_ref=a.root_ref AND c.unit_ref=a.unit_ref) "
                        "LIMIT 1",
                        {}})
                 .isEmpty())
            return std::nullopt;
        std::vector<StagedGroup> out;
        for (const auto &row :
             s.execute({"SELECT occurrence_ref,milestone_ref,queue_order FROM "
                        "main.subathon_milestone_groups WHERE operation_scope=? AND "
                        "operation_ref=? ORDER BY queue_order",
                        {QByteArray::fromStdString(operation_scope),
                         QByteArray::fromStdString(operation_ref)}}))
            out.push_back({row.at(0).toByteArray().toStdString(),
                           row.at(1).toByteArray().toStdString(), row.at(2).toUInt()});
        return out;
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
