// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-004 (#284) private helpers shared by the negotiation processor and the overlay page
// server: the closed header lines of bounded-http-foundation §5 (correction 21), in its fixed
// order, and the CommonFailure body (reference-http-v1 §2, compact, D7).

#include <string>
#include <string_view>
#include <subathon/server/api_negotiation.hpp>

namespace subathon::server::public_reply {

inline const api_negotiation::Header no_store{"Cache-Control", "no-store"};
inline const api_negotiation::Header json{"Content-Type", "application/json"};
inline const api_negotiation::Header html{"Content-Type", "text/html; charset=utf-8"};
inline const api_negotiation::Header nosniff{"X-Content-Type-Options", "nosniff"};
inline const api_negotiation::Header upgrade{"X-Subathon-Upgrade", "compatible-client-or-server"};
inline constexpr std::string_view correlation_header = "X-Subathon-Correlation-Id";

// A CommonFailure reply: no_store, json, nosniff (and upgrade when asked), then the body
// {"code":"<code>","correlation_id":<"value" or null>}. `correlation` is already checked.
inline api_negotiation::Reply failure(std::uint16_t status, std::string_view code,
                                      std::string_view correlation = {},
                                      bool with_upgrade = false) {
    api_negotiation::Reply reply{status, {no_store, json, nosniff}, {}};
    if (with_upgrade)
        reply.headers.push_back(upgrade);
    reply.body =
        R"({"code":")" + std::string(code) + R"(","correlation_id":)" +
        (correlation.empty() ? std::string("null") : '"' + std::string(correlation) + '"') + "}";
    return reply;
}

// Case-insensitive ASCII comparison of a field name or media type.
inline bool same_ascii(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; };
        if (lower(a[i]) != lower(b[i]))
            return false;
    }
    return true;
}

} // namespace subathon::server::public_reply
