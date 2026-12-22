// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_status.hpp"

namespace subathon::server::program::setup {
// Inert until the tests commit has its recorded run.
milestone::Access owner(const StoredPermissionGraph *, std::string_view) {
    return milestone::Access::unavailable;
}

api_negotiation::Reply project(const ServerFileConfiguration &, Observation,
                               std::optional<detail::LiveUnavailable>, std::optional<std::int64_t>) {
    return {};
}
} // namespace subathon::server::program::setup
