// SPDX-License-Identifier: GPL-3.0-or-later
#include "management_authority.hpp"

namespace subathon::server::program {
ManagementAuthority::ManagementAuthority(SqliteWriter &, CurrentSessionClock &) {}

std::optional<twitch::ManagementDecision>
ManagementAuthority::current(const twitch::SessionBinding &, twitch::Operation,
                             std::optional<twitch::GrantRole>, bool) {
    return {};
}

std::optional<twitch::ManagementDecision>
ManagementAuthority::in_unit(const SqliteWorkSession &, const twitch::SessionBinding &,
                             twitch::Operation, std::optional<twitch::GrantRole>, bool) {
    return {};
}
} // namespace subathon::server::program
