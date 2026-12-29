// SPDX-License-Identifier: GPL-3.0-or-later
#include "combined_permissions_internal.hpp"
#include "permission_graph_sql.hpp"
#include "program/milestone_read.hpp"
#include <subathon/core/permission_graph_validation.hpp>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/server_file_configuration.hpp>

#include <algorithm>
#include <array>
#include <limits>

namespace subathon::server {
namespace {
using namespace core;
using Failure = PermissionGraphFailure;
using Graph = SqlitePermissionGraphUnit;
using Session = const SqliteWorkSession &;
constexpr std::array timer_operations{"timer.state.read", "timer.start", "timer.manual_pause"};
constexpr auto adjust_operation = "timer.adjust";

PermissionGraphTrust rates() {
    auto t = reference_permission_graph_trust();
    t.catalog.revision = "permission-rates-v1";
    t.catalog.operations.push_back(
        {"rates.override.edit.v1", PermissionOperationClass::ordinary, {"pair"}, {}, {}});
    return t;
}

bool credential_scopes(const PermissionEditableState &state) {
    const auto valid = [](const PermissionPolicyEntry &entry) {
        if (entry.operation != "credentials.remove.v1" &&
            entry.operation != "credentials.recovery-reset.v1")
            return true;
        for (const auto &resource : entry.resources)
            for (const auto &value : resource.allowed) {
                if (resource.slot == "provider") {
                    if (value.size() != 1 || value[0] < 1 || value[0] > 7)
                        return false;
                } else if (value.empty() || value.size() > 4096)
                    return false;
            }
        return true;
    };
    for (const auto &role : state.roles)
        if (!std::ranges::all_of(role.entries, valid))
            return false;
    for (const auto &account : state.accounts)
        if (!std::ranges::all_of(account.individual_entries, valid))
            return false;
    return true;
}

// Read before entering the resolver's exception boundary so a writer failure propagates.
// The resolver and audit use the same stage UTC. Neither facts nor time leave this work.
struct Stage final : CurrentSessionSource, CurrentSessionClock {
    CompleteSessionFacts facts;
    SessionClockResolution time;
    SessionLookup load_current(const SessionLookupRequest &, const SessionLimits &) override {
        return std::move(facts);
    }
    SessionClockResolution sample_current() override { return time; }

    AccountSessionResolution resolve(Session s, const SessionLookupRequest &request,
                                     AccountSessionReadScope scope, CurrentSessionClock &clock) {
        SqliteAccountSessionUnit accounts(s, scope);
        auto read = accounts.read_lifecycle_actor(request, {});
        if (auto failure = std::get_if<AccountSessionReadFailure>(&read))
            return *failure == AccountSessionReadFailure::missing ? SessionFailure::missing
                                                                  : SessionFailure::unavailable;
        facts = std::move(std::get<LifecycleCurrentSession>(read).current);
        time = clock.sample_current();
        return resolve_current_account_session(request, false, *this, *this);
    }
};

template <class Refusal> Refusal session_refusal(SessionFailure why) {
    return why == SessionFailure::missing || why == SessionFailure::revoked ||
                   why == SessionFailure::expired
               ? Refusal::unauthenticated
               : Refusal::unavailable;
}

bool pristine(const PermissionEditableState &state) {
    return state.roles.empty() && std::ranges::all_of(state.accounts, [](const auto &row) {
               return row.assigned_roles.empty() && row.individual_entries.empty();
           });
}

PermissionPolicyEntry allow(std::string op, std::string slot, const std::string &target) {
    return {PermissionOrigin::individual,
            op,
            {},
            op,
            PermissionEffect::allow,
            "1",
            {{std::move(slot), PermissionResourceMode::allowed_set, {target}}},
            {}};
}

bool configure(StoredPermissionGraph &graph, const ServerFileConfiguration &file) {
    auto use = std::ranges::find(graph.use.accounts, graph.owner.account,
                                 &PermissionEditableAccount::account);
    auto grant = std::ranges::find(graph.grant.accounts, graph.owner.account,
                                   &PermissionEditableAccount::account);
    if (use == graph.use.accounts.end() || grant == graph.grant.accounts.end())
        return false;
    auto &u = use->individual_entries;
    auto &g = grant->individual_entries;
    const auto &timer = file.timer.timer_ref;
    const auto &track = file.milestones.track_ref;
    for (auto op : timer_operations)
        u.push_back(allow(op, "timer", timer));
    u.push_back(allow("milestone.progress.read", "track", track));

    // CONFIG-1305 binds every fixed delta of a given kind to one target. Refuse any other.
    for (const auto &rule : file.rules.data().rules)
        for (const auto &action : rule.actions) {
            const auto *delta = std::get_if<RuleDeltaAction>(&action.payload);
            if (!delta || !std::holds_alternative<RuleFixedDelta>(delta->delta))
                return false;
            if (!(delta->unit == RuleDeltaUnit::milliseconds && delta->target_ref == timer) &&
                !(delta->unit == RuleDeltaUnit::micro_points && delta->target_ref == track))
                return false;
        }
    const auto add = [&](std::string unit, const std::string &target) {
        auto entry = allow("rule.delta." + unit, "target", target);
        entry.quantities.push_back({"amount", unit, PermissionQuantityMode::any, {}, {}});
        u.push_back(entry);
        g.push_back(std::move(entry));
    };
    // Both kinds in catalog order, whatever the rules give now: the owner can save others (#1792).
    add("milliseconds", timer);
    add("micro_points", track);
    // The correction by hand is for use alone, never to pass on (#1588).
    auto correction = allow(adjust_operation, "timer", timer);
    correction.quantities.push_back({"adjustment", "ms", PermissionQuantityMode::any, {}, {}});
    u.push_back(std::move(correction));
    return true;
}
} // namespace

PermissionGraphTrust combined_permission_graph_trust() {
    auto t = rates();
    const auto credentials = credential_permission_graph_trust();
    auto &ops = t.catalog.operations;
    // The two profiles share the complete reference prefix.
    ops.insert(ops.end(), credentials.catalog.operations.begin() + (ops.size() - 1),
               credentials.catalog.operations.end());
    t.catalog.revision = detail::combined_revision;
    for (auto op : timer_operations)
        ops.push_back({op, PermissionOperationClass::ordinary, {"timer"}, {}, {}});
    ops.push_back(
        {"milestone.progress.read", PermissionOperationClass::ordinary, {"track"}, {}, {}});
    detail::append_rule_operations(t);
    // Signed whole ms with modes 13: at_most would admit every negative amount (#1588).
    ops.push_back({adjust_operation,
                   PermissionOperationClass::ordinary,
                   {"timer"},
                   {{"adjustment", "ms", PermissionNumberKind::integer,
                     PermissionRational{"-9223372036854775808", "1"},
                     PermissionRational{"9223372036854775807", "1"}, 13}},
                   {}});
    return t;
}

PermissionGraphRead<StoredPermissionGraph>
inspect_permission_upgrade(Session s, std::string_view installation, PreviousCatalog old) {
    PermissionGraphTrust previous;
    switch (old) {
    case PreviousCatalog::reference:
        previous = reference_permission_graph_trust();
        break;
    case PreviousCatalog::rates:
        previous = rates();
        break;
    case PreviousCatalog::credentials:
        previous = credential_permission_graph_trust();
        break;
    default:
        return Failure::unavailable;
    }
    auto read = Graph(s, installation, previous).load();
    auto *graph = std::get_if<StoredPermissionGraph>(&read);
    if (!graph)
        return read;
    const auto next = combined_permission_graph_trust();
    try {
        // Project the upgraded snapshot before authorizing an upgrade near a read limit.
        const PermissionGraphLimits limits;
        permission_graph::Projection size{limits, limits.selected_bytes};
        size(graph->installation, graph->revision, graph->owner, next.catalog, graph->use,
             graph->grant, graph->current_installation, graph->current_accounts);
        // The encoded SQL rows have a separate budget. Only the trust blob grows.
        auto physical = limits;
        auto bytes = [&](const PermissionGraphTrust &t) {
            permission_graph::Projection p{limits, limits.selected_bytes};
            p.framed = true;
            p(t);
            return p.bytes;
        };
        physical.selected_bytes -= bytes(next) - bytes(previous);
        (void)permission_graph::metadata(s, installation, physical);
        for (const auto *channel : {&graph->use, &graph->grant}) {
            internal::validate_permission_graph(next.catalog, *channel);
            if (!detail::valid_rate_scopes(*channel) || !credential_scopes(*channel))
                return Failure::invalid_data;
        }
    } catch (const PermissionGraphStorageFailure &e) {
        return e.code();
    } catch (const EffectivePermissionFailure &e) {
        return e.code() == EffectivePermissionError::allocation_failure ? Failure::resource_limit
                                                                        : Failure::invalid_data;
    }
    return read;
}

PermissionGraphRead<PermissionGraphWrite> upgrade_permission_catalog(Session s,
                                                                     std::string_view installation,
                                                                     PreviousCatalog old,
                                                                     std::uint64_t expected) {
    auto read = inspect_permission_upgrade(s, installation, old);
    if (auto failure = std::get_if<Failure>(&read))
        return *failure;
    if (std::get<StoredPermissionGraph>(read).revision != expected)
        return PermissionGraphWrite::stale;
    const auto trust = combined_permission_graph_trust();
    try {
        return Graph(s, installation, trust).synchronize_catalog(expected);
    } catch (const PermissionGraphStorageFailure &e) {
        return e.code();
    }
}

OwnerSetup provision_owner_permissions(Session s, const SessionLookupRequest &request,
                                       AccountSessionReadScope scope, CurrentSessionClock &clock,
                                       const ServerFileConfiguration &file,
                                       std::string_view operation, std::uint64_t expected) {
    using permission_graph::blob;
    Stage stage;
    auto resolved = stage.resolve(s, request, scope, clock);
    if (auto why = std::get_if<SessionFailure>(&resolved))
        return session_refusal<OwnerSetup>(*why);
    const auto &actor = std::get<ResolvedAccountSession>(resolved);
    const auto installation = blob(actor.installation_ref);
    const auto account = blob(actor.account_ref);
    if (operation.empty() || operation.size() > 4096 || file.configuration_ref.empty() ||
        file.configuration_ref.size() > 4096 || account.size() > 256)
        return OwnerSetup::unavailable;

    // T5 survives grant revocation. Consult it before requiring the original M1 revision.
    const auto audit = s.execute(
        {"SELECT max(ordinal),count(*) FILTER (WHERE category='owner_permissions_provisioned'),"
         "count(*) FILTER (WHERE category='initial_owner_enrolled'),"
         "count(*) FILTER (WHERE category='initial_owner_enrolled' AND target_ref=?) "
         "FROM main.subathon_identity_security_audit WHERE installation_ref=?",
         {account, installation}});
    const auto &row = audit.front();
    if (row[1].toLongLong())
        return OwnerSetup::already_provisioned;

    const auto reference = reference_permission_graph_trust();
    auto read = Graph(s, actor.installation_ref, reference).load();
    auto *graph = std::get_if<StoredPermissionGraph>(&read);
    if (!graph)
        return OwnerSetup::catalog_unavailable;
    if (graph->owner.account != actor.account_ref)
        return OwnerSetup::not_owner;
    if (expected != graph->revision)
        return OwnerSetup::stale;
    if (expected != 1 || !pristine(graph->use) || !pristine(graph->grant))
        return OwnerSetup::already_provisioned;

    const auto last = row[0].toLongLong();
    if (last == std::numeric_limits<qint64>::max() || row[2].toLongLong() != 1 ||
        row[3].toLongLong() != 1 ||
        s.execute({"SELECT 1 FROM main.subathon_identity_enrollment_control "
                   "WHERE installation_ref=? AND bootstrap=1 AND code_digest IS NULL "
                   "AND code_issued_utc_ms IS NULL AND code_expires_utc_ms IS NULL",
                   {installation}})
            .isEmpty() ||
        !configure(*graph, file))
        return OwnerSetup::unavailable;

    const auto trust = combined_permission_graph_trust();
    Graph writer(s, actor.installation_ref, trust);
    constexpr auto staged = PermissionGraphWrite::staged;
    if (writer.synchronize_catalog(1) != staged)
        return OwnerSetup::stale;
    // No ordinary refusal after the first write. Unwind the caller's work on failure.
    if (writer.replace_use(2, graph->use) != staged ||
        writer.replace_grant_from_owner(3, graph->grant) != staged)
        throw PermissionGraphStorageFailure(Failure::unavailable);
    // Sparse rows became materialized. Ensure the resulting head is still readable.
    auto final = writer.load();
    if (auto failure = std::get_if<Failure>(&final))
        throw PermissionGraphStorageFailure(*failure);
    (void)s.execute(
        {"INSERT INTO main.subathon_identity_security_audit "
         "VALUES(?,?,'owner_permissions_provisioned',?,?,?,?,?)",
         {installation, last + 1, blob(operation), account, account, blob(file.configuration_ref),
          qint64(std::get<SessionClockSample>(stage.time).now_utc_ms)}});
    return OwnerSetup::staged;
}

std::variant<std::uint64_t, TimerRefusal>
check_timer_permission(Session s, const SessionLookupRequest &request,
                       AccountSessionReadScope scope, CurrentSessionClock &clock,
                       TimerPermission op, std::string_view timer) {
    const auto index = static_cast<std::size_t>(op);
    if (index >= timer_operations.size() || timer.empty() ||
        timer.size() > PermissionGraphLimits{}.reference_bytes)
        return TimerRefusal::unavailable;
    Stage stage;
    auto result = stage.resolve(s, request, scope, clock);
    if (auto why = std::get_if<SessionFailure>(&result))
        return session_refusal<TimerRefusal>(*why);
    const auto &actor = std::get<ResolvedAccountSession>(result);
    const auto trust = combined_permission_graph_trust();
    auto read = Graph(s, actor.installation_ref, trust).load();
    auto *graph = std::get_if<StoredPermissionGraph>(&read);
    if (!graph)
        return TimerRefusal::catalog_unavailable;
    auto policy = detail::expand_permission_policy(graph->use, actor.account_ref,
                                                   PermissionGraphLimits{}.items);
    if (!policy)
        return TimerRefusal::unavailable;
    try {
        auto decision = evaluate_effective_permission(
            {actor.account_ref,
             actor.snapshot_ref,
             std::move(graph->catalog),
             graph->owner,
             std::move(*policy),
             {timer_operations[index], {{"timer", std::string(timer)}}, {}}});
        if (decision.data().outcome == PermissionOutcome::permit)
            return graph->revision;
        return TimerRefusal::denied;
    } catch (const EffectivePermissionFailure &) {
        return TimerRefusal::unavailable;
    }
}

namespace program::milestone {
Access check_use(core::EffectivePermissionInput input, const std::string &track) {
    input.request = {"milestone.progress.read", {{"track", track}}, {}};
    try {
        const auto decision = core::evaluate_effective_permission(input);
        return decision.data().outcome == core::PermissionOutcome::permit ? Access::permit
                                                                          : Access::denied;
    } catch (const core::EffectivePermissionFailure &failure) {
        return failure.code() == core::EffectivePermissionError::facts_unavailable
                   ? Access::denied
                   : Access::unavailable;
    }
}

Access current_use(const SqliteWorkSession &session, const ResolvedAccountSession &actor,
                   const std::string &track) {
    const auto trust = combined_permission_graph_trust();
    auto read = Graph(session, actor.installation_ref, trust).load();
    auto *graph = std::get_if<StoredPermissionGraph>(&read);
    if (!graph)
        return Access::unavailable;
    auto policy = server::detail::expand_permission_policy(graph->use, actor.account_ref,
                                                           PermissionGraphLimits{}.items);
    if (!policy)
        return Access::unavailable;
    return check_use({actor.account_ref,
                      actor.snapshot_ref,
                      std::move(graph->catalog),
                      graph->owner,
                      std::move(*policy),
                      {}},
                     track);
}
} // namespace program::milestone
} // namespace subathon::server
