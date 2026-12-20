// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/server/sqlite_permission_graph.hpp>

namespace subathon::server::detail {
inline constexpr auto combined_revision = "permission-combined-v1";
void append_rule_operations(PermissionGraphTrust &);
std::optional<core::PermissionPolicyFacts>
expand_permission_policy(const core::PermissionEditableState &, std::string_view, std::uint64_t);
bool valid_rate_scopes(const core::PermissionEditableState &);
} // namespace subathon::server::detail
