// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1927: the owner's three routes for the exchange rates (docs/contracts/http-api-rates-v1.md). The
// Host gives the route numbers, and rate_runner.hpp has the one rate service.
#include "milestone_read.hpp"
#include "protected_post.hpp"
#include "rate_runner.hpp"
#include <array>

namespace subathon::server::program::rates {
inline constexpr std::string_view capability = "api.rates.v1";
// The three POSTs in this order, each with the check of its closed body for the IO owner.
enum class Route { status, choose, refresh };
const std::array<protected_post::PostRoute, 3> &routes();

struct Ports {
    SqliteWriter &writer;
    std::function<RateRunner *()> runner; // Null until it exists.
    // The pin, the session and the enrolled owner, in one short work of the writer.
    std::function<milestone::Access(const SqliteWorkSession &, const SessionLookupRequest &,
                                    const milestone::Permission &)>
        owner;
};
// One request on Qt. Without a reply the connection closes.
std::optional<api_negotiation::Reply> answer(const Ports &, Route, const protected_post::Input &);
} // namespace subathon::server::program::rates
