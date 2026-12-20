// SPDX-License-Identifier: GPL-3.0-or-later
// RULES (#1113): the permission-graph rule authority adapter. Contract:
// rule_action_authority.hpp and the examples table of the #1113 PR.
#include "combined_permissions_internal.hpp"
#include <subathon/server/rule_action_authority.hpp>

#include <QByteArray>
#include <QCryptographicHash>
#include <algorithm>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

namespace subathon::server {
namespace {
using core::PermissionFactsState;
using core::PermissionPolicyFacts;
using core::PermissionQuantityDefinition;

// Original D1 profile. #1465 also admits the combined revision.
constexpr std::string_view rules_revision = "permission-rules-v1";

void add(PermissionGraphTrust &t, std::string operation, std::vector<std::string> resources,
         std::vector<PermissionQuantityDefinition> quantities = {}) {
    t.catalog.operations.push_back({std::move(operation), core::PermissionOperationClass::ordinary,
                                    std::move(resources), std::move(quantities), std::nullopt});
}

} // namespace

// One channel of the author, unchanged: individual entries, then each assigned role's entries
// in assigned_roles order. An absent role or more than `items` entries is no answer (step 4).
std::optional<PermissionPolicyFacts>
detail::expand_permission_policy(const core::PermissionEditableState &graph,
                                 std::string_view author, std::uint64_t items) {
    const auto account =
        std::ranges::find_if(graph.accounts, [&](const core::PermissionEditableAccount &a) {
            return a.account == author;
        });
    if (account == graph.accounts.end())
        return std::nullopt; // load() lists every current account; absence is not known-empty.
    PermissionPolicyFacts out{PermissionFactsState::complete, account->assigned_roles,
                              account->individual_entries};
    for (const auto &name : account->assigned_roles) {
        const auto role = std::ranges::find_if(
            graph.roles, [&](const core::PermissionEditableRole &r) { return r.role == name; });
        if (role == graph.roles.end())
            return std::nullopt;
        out.entries.insert(out.entries.end(), role->entries.begin(), role->entries.end());
    }
    if (out.entries.size() > items)
        return std::nullopt;
    return out;
}

namespace {
// [D5] "rule-authority/1/" + hex SHA-256 over the u32 BE length-prefixed strings, the graph
// revision as u64 BE and the enabled byte.
std::string snapshot(const StoredPermissionGraph &graph, std::string_view author,
                     const StoredAccountFacts &account) {
    QByteArray bytes;
    const auto number = [&](std::uint64_t value, int width) {
        for (int shift = (width - 1) * 8; shift >= 0; shift -= 8)
            bytes.append(char((value >> shift) & 0xff));
    };
    const auto text = [&](std::string_view value) {
        number(value.size(), 4);
        bytes.append(value.data(), qsizetype(value.size()));
    };
    text(graph.installation);
    number(graph.revision, 8);
    text(graph.catalog.revision);
    text(author);
    text(account.revision_ref);
    bytes.append(char(1)); // Only an enabled author reaches this point (step 3).
    return "rule-authority/1/" +
           QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
}
} // namespace

PermissionGraphTrust rule_permission_graph_trust() {
    auto t = reference_permission_graph_trust();
    t.catalog.revision = std::string(rules_revision);
    detail::append_rule_operations(t);
    return t;
}

void detail::append_rule_operations(PermissionGraphTrust &t) {
    const auto rational = core::PermissionNumberKind::rational;
    const auto integer = core::PermissionNumberKind::integer;
    constexpr std::uint8_t signed_modes = 13; // any | closed_interval | magnitude_at_most [D7]
    add(t, "rule.delta.milliseconds", {"target"},
        {{"amount", "milliseconds", rational, std::nullopt, std::nullopt, signed_modes}});
    add(t, "rule.delta.micro_points", {"target"},
        {{"amount", "micro_points", rational, std::nullopt, std::nullopt, signed_modes}});
    add(t, "rule.delta.whole_count", {"target"},
        {{"amount", "whole_count", integer, std::nullopt, std::nullopt, signed_modes}});
    add(t, "rule.modifier.activate", {"definition"});
    add(t, "rule.modifier.extend", {"modifier"},
        {{"duration", "milliseconds", integer, core::PermissionRational{"1", "1"},
          core::PermissionRational{"9223372036854775807", "1"}, 15}});
    add(t, "rule.modifier.terminate", {"modifier"});
    add(t, "rule.chat", {"route", "sender"});
    add(t, "rule.announcement", {"presentation"});
    add(t, "rule.animation", {"animation"});
    add(t, "rule.timer", {"timer", "command"});
    add(t, "rule.emit", {"name"});
    add(t, "rule.connector", {"connection", "operation"});
}

PermissionGraphRuleAuthority::PermissionGraphRuleAuthority(std::string installation_ref,
                                                           PermissionGraphTrust trust,
                                                           PermissionGraphLimits limits)
    : installation_(std::move(installation_ref)), trust_(std::move(trust)), limits_(limits) {}

// The request is not read: the core matches it against the facts [header].
std::optional<core::RuleActionAuthorityFacts>
PermissionGraphRuleAuthority::facts(const SqliteWorkSession &session, std::string_view author,
                                    const core::PermissionRequest &) {
    // Step 1. A SqliteWorkFailure from load() propagates unchanged [D6].
    auto read = SqlitePermissionGraphUnit(session, installation_, trust_, limits_).load();
    auto *graph = std::get_if<StoredPermissionGraph>(&read);
    if (!graph || (graph->catalog.revision != rules_revision &&
                   graph->catalog.revision != detail::combined_revision))
        return std::nullopt;
    // Step 2.
    if (graph->installation != installation_)
        return std::nullopt;
    // Step 3 [D4].
    const auto account = std::ranges::find_if(
        graph->current_accounts, [&](const auto &a) { return a.current.account_ref == author; });
    if (account == graph->current_accounts.end() || !account->current.application_access_enabled)
        return std::nullopt;
    // Step 4.
    auto use = detail::expand_permission_policy(graph->use, author, limits_.items);
    auto grant = detail::expand_permission_policy(graph->grant, author, limits_.items);
    if (!use || !grant)
        return std::nullopt;
    return core::RuleActionAuthorityFacts{snapshot(*graph, author, *account),
                                          std::move(graph->catalog), std::move(graph->owner),
                                          std::move(*use), std::move(*grant)};
}

} // namespace subathon::server
