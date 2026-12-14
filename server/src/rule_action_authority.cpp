// SPDX-License-Identifier: GPL-3.0-or-later
// RULES (#1113) tests commit: a stub that compiles and throws, so every authored row fails at
// the adapter, not at the build. The code commit replaces this file.
#include <subathon/server/rule_action_authority.hpp>

#include <stdexcept>
#include <utility>

namespace subathon::server {
namespace {
[[noreturn]] void not_implemented() {
    throw std::logic_error("RULES #1113: permission-graph rule authority not implemented");
}
} // namespace

PermissionGraphTrust rule_permission_graph_trust() { not_implemented(); }

PermissionGraphRuleAuthority::PermissionGraphRuleAuthority(std::string installation_ref,
                                                           PermissionGraphTrust trust,
                                                           PermissionGraphLimits limits)
    : installation_(std::move(installation_ref)), trust_(std::move(trust)), limits_(limits) {}

std::optional<core::RuleActionAuthorityFacts>
PermissionGraphRuleAuthority::facts(const SqliteWorkSession &, std::string_view,
                                    const core::PermissionRequest &) {
    not_implemented();
}

} // namespace subathon::server
