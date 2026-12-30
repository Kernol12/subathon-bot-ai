// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <subathon/server/session_resolution.hpp>
#include <subathon/server/sqlite_permission_graph.hpp>

namespace subathon::server {
struct ServerFileConfiguration;

// #1465, contract with the PR case table. permission-combined-v1 had this order:
// reference §1 including bindings, rates.override.edit.v1 (pair), credential §6,
// timer.state.read, timer.start, timer.manual_pause (timer), milestone.progress.read
// (track, #1331), then the twelve rule operations in rule_action_authority.hpp.
// Additions are ordinary. This is the combined trust foreseen by that adapter's D1.
// It returns the loaded catalog and both current channels unchanged also under this
// revision. No other revision gains admission.
//
// #1588: Catalog permission-combined-v2 keeps the 29 operations of permission-combined-v1
// in order and all three management bindings. It appends timer.adjust as an ordinary
// operation on the single resource timer with no helper target. Its only quantity is
// adjustment in ms, an integer from -9223372036854775808/1 through 9223372036854775807/1
// inclusive. Modes 13 allow any, closed_interval and magnitude_at_most. Beyond reference
// §1 only the rules and timer.adjust have quantity slots.
// One complete grant must cover the requested amount, including zero. An absent amount
// is invalid. The separate reference.time-add.v1 still requires installation, timer and
// source and accepts only 0 through 9223372036854775807 ms.
// On a current graph a missing allow with no other applicable entry gives default_deny
// and the internal decision names timer.adjust. A different stored catalog revision is
// unavailable. No authority follows from ownership alone for this operation.
[[nodiscard]] PermissionGraphTrust combined_permission_graph_trust();

// Trusted deployment, inside a caller-owned writer work. Check the exact old trust
// and both channels under the combined definitions, including typed scopes. Inspect
// returns the original graph without writes. Upgrade rechecks and synchronizes only
// the catalog by CAS at expected (one increment, stale writes nothing). No grants.
enum class PreviousCatalog { reference, rates, credentials };
[[nodiscard]] PermissionGraphRead<StoredPermissionGraph>
inspect_permission_upgrade(const SqliteWorkSession &, std::string_view installation,
                           PreviousCatalog);
[[nodiscard]] PermissionGraphRead<PermissionGraphWrite>
upgrade_permission_catalog(const SqliteWorkSession &, std::string_view installation,
                           PreviousCatalog, std::uint64_t expected);

enum class OwnerSetup {
    unavailable,
    unauthenticated,
    not_owner,
    catalog_unavailable,
    already_provisioned,
    stale,
    staged
};

// Trusted validated server file and audit operation ref. Resolve a current session
// on this work and require the enrolled owner, closed T2, matching M1 audit and
// pristine reference head 1 with empty channels. A prior provisioning refuses even
// after revocation. No second bootstrap. Sync to 2, USE to 3, owner GRANT to 4.
// USE covers the three timer operations and track read in catalog order, then both fixed
// delta kinds, milliseconds on timer.timer_ref and micro_points on milestones.track_ref,
// even with no rules, then timer.adjust as the seventh entry. GRANT covers only those
// two deltas (#1792).
// Individual allow, source = operation, grant "1", singleton allowed_set.
// EU = B (1465.4) allows any fixed amount for that exact kind and target.
// #1588: At first provisioning append timer.adjust to the enrolled owner's individual USE
// entries after both fixed deltas. Its source is timer.adjust, its grant ID is 1, its
// allowed_set contains only timer.timer_ref and its adjustment constraint is any with
// both endpoints absent. Nobody else receives it. GRANT still contains only the two fixed
// deltas. Never restore a removed right or upgrade an earlier combined graph on sign-in.
// Append T5 at next ordinal: owner_permissions_provisioned, operation, owner as actor
// and target, configuration_ref as subject, stage UTC. Never mint rate or credential
// grants. The caller rolls back on failure, confirms only normal committed completion.
// Storage exceptions escape. No retry or restoration on restart.
[[nodiscard]] OwnerSetup provision_owner_permissions(const SqliteWorkSession &,
                                                     const SessionLookupRequest &,
                                                     AccountSessionReadScope, CurrentSessionClock &,
                                                     const ServerFileConfiguration &,
                                                     std::string_view operation,
                                                     std::uint64_t expected);

enum class TimerPermission { state_read, start, manual_pause };
enum class TimerRefusal { unavailable, unauthenticated, catalog_unavailable, denied };
// Reresolve the current actor (no freshness), then load combined trust and evaluate
// current USE for the exact timer. Success carries the nonzero graph revision for
// this work only. Missing/unsynchronized graph is catalog_unavailable.
[[nodiscard]] std::variant<std::uint64_t, TimerRefusal>
check_timer_permission(const SqliteWorkSession &, const SessionLookupRequest &,
                       AccountSessionReadScope, CurrentSessionClock &, TimerPermission,
                       std::string_view timer);
} // namespace subathon::server
