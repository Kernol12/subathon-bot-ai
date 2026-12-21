// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/core/effective_permissions.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

namespace subathon::server::program::milestone {
using Reply = api_negotiation::Reply;
struct Derive {};
struct Unavailable {};
using Source = std::variant<Unavailable, Derive, std::vector<core::MilestoneCompletion>>;

// Private boundaries for #1331. Status zero marks an inert implementation.
// A committed prefix (even empty) and permission to derive are distinct.
inline Reply project(const ServerFileConfiguration *, const ApplicationStateSnapshot &,
                     const Source &) {
    return {};
}
inline Reply observe(SqliteReader &, const ServerFileConfiguration *, const Source &) {
    return {};
}

enum class Access { inert, permit, unauthorized, denied, unavailable };
using Permission = std::function<Access(const ResolvedAccountSession &)>;
inline Access check_use(core::EffectivePermissionInput, const std::string &) {
    return Access::inert;
}
inline Access authorize(bool, const SessionLookupRequest &, CurrentSessionSource &,
                        CurrentSessionClock &, const Permission &) {
    return Access::inert;
}

// Called after the authorization work. nullopt withholds publication.
inline std::optional<Reply> complete(const SqliteWorkResult &, Access, bool,
                                     const std::function<bool()> &,
                                     const std::function<Reply()> &) {
    return Reply{};
}
} // namespace subathon::server::program::milestone
