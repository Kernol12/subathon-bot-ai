// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>
#include <subathon/core/effective_permissions.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

namespace subathon::server::program::milestone {
using Reply = api_negotiation::Reply;
struct Derive {};
struct Unavailable {};
// Only the closed, non-lowering composition may derive. A supplied empty prefix is history.
using Source = std::variant<Unavailable, Derive, std::vector<core::MilestoneCompletion>>;

// Both adapters verify the retained R and R2 before applying the same Start and score checks.
std::optional<core::MilestoneProgressionData>
progression(const ServerFileConfiguration &, const ApplicationStateSnapshot &, const Source &);
Reply project(const ServerFileConfiguration *, const ApplicationStateSnapshot &, const Source &);
Reply observe(SqliteReader &, const ServerFileConfiguration *, const Source &);

enum class Access { unavailable, permit, unauthorized, denied };
using Permission = std::function<Access(const ResolvedAccountSession &)>;
Access check_use(core::EffectivePermissionInput, const std::string &track);
Access current_use(const SqliteWorkSession &, const ResolvedAccountSession &,
                   const std::string &track);
Access authorize(bool current, const SessionLookupRequest &, CurrentSessionSource &,
                 CurrentSessionClock &, const Permission &);

// The final authorization completion on Qt. nullopt withholds publication.
std::optional<Reply> complete(const SqliteWorkResult &, Access, bool current,
                              const std::function<bool()> &enabled,
                              const std::function<Reply()> &observation);
} // namespace subathon::server::program::milestone
