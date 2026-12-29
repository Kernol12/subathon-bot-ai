// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The bounds of a review request, once for the service and for the routes.
#include <charconv>
#include <cstdint>
#include <string_view>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/server/reviewed_credit.hpp>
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
// #1967: a rate entered by hand. The parser checks the size first and refuses with an exception.
inline bool rated(std::string_view decimal) noexcept {
    try {
        (void)core::parse_positive_rate(decimal);
        return true;
    } catch (...) {
        return false;
    }
}
// Such a rate is a choice of an Accept, and not beside the recorded one.
inline bool chosen(reviewed_credit::Intent intent, const reviewed_credit::Settle &settle) {
    return !settle.manual || (intent == reviewed_credit::Intent::accept && !settle.rate &&
                              rated(settle.manual->decimal));
}
} // namespace subathon::server::program::review
