// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-004 (#284): the two MVP overlay pages (#1303 S4) compiled into this server build.
// Matching by construction: a server serves only the pages built into its own binary.
// Each page is one self-contained HTML file with no subresource (D9). The overlay
// credential never travels in the page's path or query; #284 works with the URL fragment,
// read by the page script, as its assumption for gap C1, which #982 decides (D11).

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <subathon/server/api_negotiation.hpp>

namespace subathon::server::overlay_assets {

inline constexpr std::array<std::string_view, 2> targets{"/overlay/timer", "/overlay/progress"};

struct Asset {
    std::string_view target;
    std::span<const std::byte> bytes;
};

// The pages of this build, in `targets` order: the tracked web/overlay/output pages (#451).
std::span<const Asset> built() noexcept;

// GET of one target (reference-http-v1 §1 GET rules: no body, no Content-Type, else
// 400/invalid_primitive). A built page is 200 with Cache-Control no-store, html and nosniff
// (D10); a target without a page in `pages` is 503/unavailable. Never throws; status 0 only
// when memory runs out, and the host then closes without output.
api_negotiation::Reply serve(std::span<const Asset> pages, const api_negotiation::Request &);

} // namespace subathon::server::overlay_assets
