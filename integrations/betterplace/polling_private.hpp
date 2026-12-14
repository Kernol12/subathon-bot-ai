// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "public_polling.hpp"
#include <string_view>

namespace subathon::betterplace::detail {
inline constexpr std::size_t page_limit = 16;
inline constexpr std::size_t round_limit = 4;
inline constexpr char opinion_type[] = "betterplace.public.opinion.v1";

struct RetryAfter {
    std::optional<std::int64_t> delay_ms;
    bool unresolved{};
};

RetryAfter retry_after(const PublicFrame &, std::optional<std::int64_t> receipt_utc_ms);
PollResult project(const PublicPollSelection &, std::string_view body,
                   std::optional<std::int64_t> receipt_utc_ms, std::optional<OpinionRound> &round);
} // namespace subathon::betterplace::detail
