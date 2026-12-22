// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "milestone_read.hpp"
#include "program.hpp"
#include <subathon/server/sqlite_permission_graph.hpp>

namespace subathon::server::program::setup {
milestone::Access owner(const StoredPermissionGraph *, std::string_view account);

struct Observation {
    bool started = false;
    bool denied = false;
};
api_negotiation::Reply project(const ServerFileConfiguration &, Observation,
                               std::optional<detail::LiveUnavailable> reason,
                               std::optional<std::int64_t> utc_ms);
} // namespace subathon::server::program::setup
