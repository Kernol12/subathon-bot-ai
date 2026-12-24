// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sqlite_rate_sync.hpp"
#include <array>
#include <string_view>

// #1635: the currencies of the euro reference rates of the European Central Bank for 23 December
// 2026, checked on 24 December 2026 against its public feed (402.43, 402.50). A request asks for
// the whole list. Another version is not trusted. It says nothing about what Frankfurter covers.
namespace subathon::server::rate_sync {
inline constexpr Day ecb_versions[]{std::chrono::year{2026} / 12 / 23};
// Sorted, without the base EUR.
inline constexpr std::array<std::string_view, 29> ecb_quotes{
    "AUD", "BRL", "CAD", "CHF", "CNY", "CZK", "DKK", "GBP", "HKD", "HUF",
    "IDR", "ILS", "INR", "ISK", "JPY", "KRW", "MXN", "MYR", "NOK", "NZD",
    "PHP", "PLN", "RON", "SEK", "SGD", "THB", "TRY", "USD", "ZAR"};
} // namespace subathon::server::rate_sync
