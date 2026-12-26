// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/core/rate_snapshot.hpp>
#include <variant>
#include <vector>

namespace subathon::core {
using DisplayDay = std::chrono::year_month_day;
inline constexpr std::chrono::days maximum_historical_lookback{7};

struct HistoricalOffer {
    std::reference_wrapper<const FetchedRateObservation> observation;
    std::optional<DisplayDay> requested_day;
    std::optional<DisplayDay> returned_day;
};
struct ManualDisplayRate {
    RateQuoteInput quote;
    DisplayDay effective_day;
    std::string actor_ref;
    std::int64_t recorded_at_utc_ms;
};

// Caller attests currency admission, capture linkage, historical request and returned
// group, and manual authorization. No current table or accounting valuation is consulted.
struct DisplayInput {
    ReceiptMoney original;
    std::optional<DisplayDay> amount_day;
    const EffectiveRateSnapshot *captured{};
    std::optional<HistoricalOffer> historical{};
    std::optional<ManualDisplayRate> manual{};
};

enum class DisplaySource { identity, stored, historical, manual, unconverted };
enum class DisplayGap {
    no_rate,
    unknown_amount_day,
    amount_not_past,
    unknown_request_day,
    request_mismatch,
    unknown_returned_day,
    later_rate,
    too_old,
    no_common_base,
    missing_leg,
    wrong_manual_day,
    wrong_manual_pair,
    malformed_manual
};
struct RejectedHistory {
    std::optional<DisplayDay> requested_day;
    std::optional<DisplayDay> returned_day;
    DisplayGap reason;
};
struct HistoricalQuote {
    std::uint64_t ordinal; // One-based within the supplied observation.
    RateQuoteInput quote;
};
struct HistoricalEvidence {
    DisplayDay requested_day;
    DisplayDay returned_day;
    bool earlier_day;
    RateObservationContext context;
    std::vector<HistoricalQuote> quotes; // Only real legs, in observation order.
};

struct DisplayRow {
    ReceiptMoney original;
    std::optional<DisplayDay> amount_day;
    DisplaySource source{DisplaySource::unconverted};
    std::optional<Exact> rate; // Reporting units per original unit.
    std::optional<Exact> value;
    std::variant<std::monostate, RatePairProvenance, HistoricalEvidence, ManualDisplayRate>
        evidence;
    std::optional<RejectedHistory> rejected_history; // Retained even on manual success.
    // Last failed offer, or no_rate if none. A missing captured pair is no offer. An observation
    // without quotes gives no_common_base.
    std::optional<DisplayGap> unresolved;
};

enum class SubtotalAbsence { no_converted_rows, arithmetic_limit };
struct DisplayReport {
    std::string reporting_currency;
    std::vector<DisplayRow> rows;
    std::optional<Exact> subtotal;
    bool partial{}; // Exactly when some row is unresolved, independent of sum overflow.
    std::optional<SubtotalAbsence> subtotal_absence;
};

// Owned, in input order. Try identity, captured pair, one common-base observation
// requested for the past amount day (returned day up to seven days earlier),
// then a forward manual rate for that past day. Unknown days cannot qualify
// either offer. No rounding.
// Sum resolved rows in order (empty gives zero). A 16384-bit arithmetic limit
// removes only the subtotal. No conversion changes a hold or a credited effect.
// At most 1024 rows. All offers must fit rate model and decimal limits even when
// unused (length_error). Invalid dates or identifiers throw invalid_argument.
// Source money keeps make_rate_money failures. Bad manual syntax/sign is row-local.
[[nodiscard]] DisplayReport convert_historical_display(std::string_view reporting_currency,
                                                       DisplayDay today,
                                                       std::span<const DisplayInput> inputs);
} // namespace subathon::core
