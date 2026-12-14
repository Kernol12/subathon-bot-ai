// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-004 (#284, R284-1): the shipped binding of the public routes to their handlers.

#include <span>
#include <subathon/server/api_host.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/overlay_assets.hpp>
#include <vector>

namespace subathon::server::api_host {

// The three API-004 public routes for Options::public_routes, in this order: POST
// /api/v1/negotiate answered by api_negotiation::negotiate with `profile`, then GET of each
// overlay_assets::targets entry answered by overlay_assets::serve with `pages`. Server
// composition (#1306) passes overlay_assets::built(); the host tests pass synthetic pages.
// `pages` is borrowed and must outlive the routes.
std::vector<PublicRoute> compose_public_routes(api_negotiation::Profile profile,
                                               std::span<const overlay_assets::Asset> pages);

} // namespace subathon::server::api_host
