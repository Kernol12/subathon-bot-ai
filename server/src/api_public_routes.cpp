// SPDX-License-Identifier: GPL-3.0-or-later
// API-004 (#284, R284-1): the public route table. The handlers capture only immutable
// inputs fixed before listen (D3).
#include <subathon/server/api_public_routes.hpp>

#include <string>
#include <utility>

namespace subathon::server::api_host {

std::vector<PublicRoute> compose_public_routes(api_negotiation::Profile profile,
                                               std::span<const overlay_assets::Asset> pages) {
    std::vector<PublicRoute> routes;
    routes.push_back({"POST", "/api/v1/negotiate",
                      [profile = std::move(profile)](const api_negotiation::Request &r) {
                          return api_negotiation::negotiate(profile, r);
                      }});
    for (const auto target : overlay_assets::targets)
        routes.push_back({"GET", std::string(target), [pages](const api_negotiation::Request &r) {
                              return overlay_assets::serve(pages, r);
                          }});
    return routes;
}

} // namespace subathon::server::api_host
