// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES (#1113): the production AuthorityPort of the rule-chain host ([69] I1026-AUTH). Contract:
// this header plus the examples table of the #1113 PR. Binding inputs: advisor 1026.4-1026.6,
// board.137 and decision 1113.1 (D1-D11 accepted); specification l.369-375 (delegated
// authority, complete-grant evaluation, USE vs GRANT) and l.381 (sender identities).
//
// The adapter only reads the permission graph (sqlite-permission-graph-v1) on the unit's session.
// It never decides: the core (check_action -> evaluate_automation_point) evaluates the author's
// USE and GRANT, deny precedence and one-complete-grant matching from the facts returned here.

#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/sqlite_permission_graph.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace subathon::server {

// Catalog revision "permission-rules-v1" [D1]: the ten definitions and three bindings of
// permission-reference-v1, unchanged and in order, then these twelve ordinary operations, none
// with a helper target slot [D8]. They are the requests the host's mapper binds (rule_chain_host
// bind(), which from #1113 uses exactly these names and is normative only here).
//   operation                 resource slots          quantity slot (unit, kind, domain, modes)
//   rule.delta.milliseconds   target                  amount (milliseconds, rational, none, 13)
//   [D2,D7] rule.delta.micro_points   target                  amount (micro_points, rational, none,
//   13) [D2,D7] rule.delta.whole_count    target                  amount (whole_count, integer,
//   none, 13)  [D2,D7] rule.modifier.activate    definition              - rule.modifier.extend
//   modifier                duration (milliseconds, integer, 1..2^63-1, 15) rule.modifier.terminate
//   modifier                - rule.chat                 route, sender           -   sender is
//   exactly "bot" or "broadcaster" rule.announcement         presentation            -
//   rule.animation            animation               -
//   rule.timer                timer, command          -
//   rule.emit                 name                    -
//   rule.connector            connection, operation   -
// Modes 13 = any | closed_interval | magnitude_at_most: at_most is not offered on a signed delta,
// because "at most +N" would admit every negative amount [D7].
// Still refused by the mapper with unresolved_input, never bound to any operation above [D3,
// 1113.1; follow-up #1322]: a calculation delta (no calculation owner; owner DC = A, 1305.5,
// #1321) and a configured-default chat sender (no resolved default; spec l.381; the chat task).
// Neither is ever mapped to a sender or amount of Any.
[[nodiscard]] PermissionGraphTrust rule_permission_graph_trust();

// One instance per installation, composed into HostPorts::authority by the server program
// (#1306). facts() runs on the writer's owner thread inside the unit's work, on its session; it
// reads only, commits, rolls back and caches nothing, and loads the graph on every call [D11].
//
// facts(session, author, request), first failing step wins; each failure returns nullopt
// (the core then stops the action with authority_unavailable):
//   1. SqlitePermissionGraphUnit(session, installation, trust, limits).load() is
//      missing, unavailable (another catalog revision), invalid_data or resource_limit; or the
//      loaded catalog revision is not permission-rules-v1, whatever trust was passed [D1, 1113.1:
//      #1156 extends the accepted revisions by its combined revision].
//   2. The loaded installation differs from this instance's installation.
//   3. author is not an account in current_accounts, or that account's
//      application_access_enabled is false [D4].
//   4. A role assigned to the author is absent from that channel's roles, or the expanded
//      entries exceed limits.items.
// A SqliteWorkFailure (ticket, SQL, closed session) is NOT mapped: it propagates unchanged and
// the unit rolls back [D6].
// Otherwise it returns, without adding, removing, reordering or changing any stored fact:
//   catalog  = the loaded catalog (complete, revision permission-rules-v1)
//   owner    = the loaded owner (present, the owner account)
//   use      = {complete, author's assigned_roles, author's individual entries, then the entries
//               of each assigned role in assigned_roles order}           from the USE graph
//   grant    = the same expansion from the owner-configured GRANT graph
//   snapshot = "rule-authority/1/" + lower-case hex SHA-256 of: installation, graph revision
//              (u64 BE), catalog revision, author, the author's account revision_ref, then one
//              enabled byte 01; each string is prefixed by its byte length as u32 BE [D5]
// An author with no rows in a channel gets that channel complete and empty (known empty, so the
// core holds the action), never nullopt and never an allow. The owner gets no implicit USE or
// GRANT here (effective_permissions.cpp:571, delegated_permissions.cpp:1264) [D9]. The request is
// passed through to the core unread; an operation outside the catalog is the core's
// invalid_request -> invalid_binding.
class PermissionGraphRuleAuthority final : public rule_chain_state::AuthorityPort {
  public:
    PermissionGraphRuleAuthority(std::string installation_ref, PermissionGraphTrust trust,
                                 PermissionGraphLimits limits = {});
    [[nodiscard]] std::optional<core::RuleActionAuthorityFacts>
    facts(const SqliteWorkSession &session, std::string_view author,
          const core::PermissionRequest &request) override;

  private:
    std::string installation_;
    PermissionGraphTrust trust_;
    PermissionGraphLimits limits_;
};

} // namespace subathon::server
