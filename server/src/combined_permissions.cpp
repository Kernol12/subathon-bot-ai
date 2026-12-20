// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/combined_permissions.hpp>

namespace subathon::server {
// Inert phase T boundaries. No authority, catalog, or writes.
PermissionGraphTrust combined_permission_graph_trust() { return {}; }

PermissionGraphRead<StoredPermissionGraph>
inspect_permission_upgrade(const SqliteWorkSession &, std::string_view, PreviousCatalog) {
    return PermissionGraphFailure::unavailable;
}

PermissionGraphRead<PermissionGraphWrite> upgrade_permission_catalog(const SqliteWorkSession &,
                                                                     std::string_view,
                                                                     PreviousCatalog,
                                                                     std::uint64_t) {
    return PermissionGraphFailure::unavailable;
}

OwnerSetup provision_owner_permissions(const SqliteWorkSession &, const SessionLookupRequest &,
                                       AccountSessionReadScope, CurrentSessionClock &,
                                       const ServerFileConfiguration &, std::string_view,
                                       std::uint64_t) {
    return OwnerSetup::unavailable;
}

std::variant<std::uint64_t, TimerRefusal>
check_timer_permission(const SqliteWorkSession &, const SessionLookupRequest &,
                       AccountSessionReadScope, CurrentSessionClock &, TimerPermission,
                       std::string_view) {
    return TimerRefusal::unavailable;
}
} // namespace subathon::server
