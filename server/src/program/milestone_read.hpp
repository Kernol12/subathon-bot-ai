// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>
#include <span>
#include <subathon/core/effective_permissions.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

namespace subathon::server::program::milestone {
using Reply = api_negotiation::Reply;
struct Derive {};
struct Unavailable {};
struct Stored {}; // For observe() only: the store's own history, or Derive without any (#1771).
// Only the closed, non-lowering composition may derive. A supplied empty prefix is history.
using Source = std::variant<Unavailable, Derive, std::vector<core::MilestoneCompletion>, Stored>;

// The committed prefix with all its facts checked, Derive for an event that an older version
// started without any history, or Unavailable for a damaged one.
Source stored(const SqliteWorkSession &, const ServerFileConfiguration &);
// SQL condition: the group `alias` is a reached milestone without actions, under the exact name
// of its own operation. NULL for damaged cells, so negate it with IS NOT TRUE.
QString achieved(const QString &alias);

// Both adapters verify the retained R and R2 before applying the same Start and score checks.
// Only a preview may propose milestones that a supplied prefix does not have yet.
std::optional<core::MilestoneProgressionData> progression(const ServerFileConfiguration &,
                                                          const ApplicationStateSnapshot &,
                                                          const Source &, bool preview = false);
// The three bodies of one observation: http-api-milestone-progress-v1 §2 and §2.1, and the label of
// http-api-overlay-reads-v1 §1. `times` has one time for each member of a stored prefix and is
// empty for a derived one.
enum class Body { progress, details, label };
Reply project(const ServerFileConfiguration *, const ApplicationStateSnapshot &, const Source &,
              Body = Body::progress, std::span<const std::int64_t> times = {});
Reply observe(SqliteReader &, const ServerFileConfiguration *, const Source &,
              Body = Body::progress);
// #1793: the store's own history with the name and the time of each milestone (contract §2.1).
Reply details(SqliteReader &, const ServerFileConfiguration *);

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
