// SPDX-License-Identifier: GPL-3.0-or-later
// API-004 (#284): the overlay page server (D9, D10). Pages are read only from the immutable
// span this build carries; nothing here reads authoritative state (D3).
#include <subathon/server/overlay_assets.hpp>

#include "public_reply.hpp"

#include <algorithm>

namespace subathon::server::overlay_assets {
namespace pr = public_reply;

std::span<const Asset> built() noexcept {
    // The overlay page build is #451's. Until it lands this build has no overlay output, so
    // both targets answer 503/unavailable (row S03).
    return {};
}

api_negotiation::Reply serve(std::span<const Asset> pages, const api_negotiation::Request &r) {
    try {
        const bool typed = std::any_of(r.fields.begin(), r.fields.end(), [](const auto &f) {
            return pr::same_ascii(f.name, "content-type");
        });
        if (!r.body.empty() || typed)
            return pr::failure(400, "invalid_primitive");
        for (const auto &page : pages)
            if (page.target == r.target)
                return {200,
                        {pr::no_store, pr::html, pr::nosniff},
                        std::string(reinterpret_cast<const char *>(page.bytes.data()),
                                    page.bytes.size())};
        return pr::failure(503, "unavailable");
    } catch (...) {
        return {}; // allocation failure: status 0, the host closes without output
    }
}

} // namespace subathon::server::overlay_assets
