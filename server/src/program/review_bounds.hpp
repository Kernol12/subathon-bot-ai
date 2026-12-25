// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The bounds of a review request, once for the service and for the routes.
#include <charconv>
#include <cstdint>
#include <string_view>
#include <system_error>

namespace subathon::server::program::review {
inline bool operation(std::string_view id) { return !id.empty() && id.size() <= 113; }
inline bool numbered(std::string_view unit) {
    std::uint32_t number{};
    if (unit.size() < 2 || unit[0] != 'U' || unit[1] < '1' || unit[1] > '9')
        return false;
    const auto [end, error] = std::from_chars(unit.data() + 1, unit.data() + unit.size(), number);
    return error == std::errc{} && end == unit.data() + unit.size();
}
inline bool reasoned(std::string_view text) { return !text.empty() && text.size() <= 256; }
} // namespace subathon::server::program::review
