// SPDX-License-Identifier: GPL-3.0-or-later
#include "../fixtures/rate_snapshots_vectors.hpp"
#include <boost/multiprecision/cpp_int.hpp>
#include <chrono>
#include <gtest/gtest.h>
#include <stdexcept>
#include <subathon/core/historical_display.hpp>
#include <utility>

namespace {
using namespace subathon::core;
using boost::multiprecision::cpp_int;
using namespace std::chrono;
namespace fixtures = subathon::test::rates;

constexpr auto d = 2026y / November / 19;
constexpr auto today = 2026y / November / 21;
constexpr auto fetched = duration_cast<milliseconds>(sys_days{today}.time_since_epoch()).count();
const RateQuoteInput usd{"EUR", "USD", "1.250"};
const RateQuoteInput gbp{"EUR", "GBP", "0.800"};
const ManualDisplayRate manual{{"USD", "EUR", "1.5000"}, d, "operator", 0};

FetchedRateObservation observation(std::string id = "history",
                                   std::vector<RateQuoteInput> quotes = {usd, gbp},
                                   std::optional<std::string> date = "2026-11-19",
                                   RateTimeEvidence publication = {}) {
    return make_fetched_rate_observation({{id,
                                           "provider",
                                           "configuration",
                                           "request-" + id,
                                           "evidence-" + id,
                                           "version",
                                           fetched,
                                           {date, std::nullopt},
                                           publication},
                                          std::move(quotes)});
}

DisplayReport convert(std::string_view target, const std::vector<DisplayInput> &inputs) {
    auto report = convert_historical_display(target, today, inputs);
    EXPECT_EQ(report.reporting_currency, target);
    EXPECT_EQ(report.rows.size(), inputs.size());
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        SCOPED_TRACE(i);
        const auto &row = report.rows.at(i);
        EXPECT_EQ(row.original, inputs[i].original);
        EXPECT_EQ(row.amount_day, inputs[i].amount_day);
    }
    return report;
}

void total(const DisplayReport &report, const Exact &sum, bool partial = false) {
    EXPECT_EQ(report.partial, partial);
    EXPECT_FALSE(report.subtotal_absence);
    ASSERT_TRUE(report.subtotal);
    EXPECT_EQ(*report.subtotal, sum);
}

void no_total(const DisplayReport &report) {
    EXPECT_TRUE(report.partial);
    EXPECT_FALSE(report.subtotal);
    EXPECT_EQ(report.subtotal_absence, SubtotalAbsence::no_converted_rows);
}

void resolved(const DisplayRow &row, DisplaySource source, const Exact &rate, const Exact &value) {
    EXPECT_EQ(row.source, source);
    EXPECT_FALSE(row.unresolved);
    ASSERT_TRUE(row.rate);
    ASSERT_TRUE(row.value);
    EXPECT_EQ(*row.rate, rate);
    EXPECT_EQ(*row.value, value);
    if (source != DisplaySource::manual) {
        EXPECT_FALSE(row.rejected_history);
    }
}

void identity(const DisplayRow &row, const Exact &value) {
    resolved(row, DisplaySource::identity, 1, value);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(row.evidence));
}

void stored(const DisplayRow &row, std::string_view target, const Exact &rate, const Exact &value) {
    resolved(row, DisplaySource::stored, rate, value);
    const auto &pair = std::get<RatePairProvenance>(row.evidence);
    EXPECT_EQ(pair.snapshot_ref, "S1");
    EXPECT_EQ(pair.from_currency, row.original.currency);
    EXPECT_EQ(pair.to_currency, target);
}

void quote(const RateQuoteInput &actual, const RateQuoteInput &expected) {
    EXPECT_EQ(actual.from_currency, expected.from_currency);
    EXPECT_EQ(actual.to_currency, expected.to_currency);
    EXPECT_EQ(actual.original_decimal, expected.original_decimal);
}

void manually_converted(const DisplayRow &row) {
    resolved(row, DisplaySource::manual, Exact(3, 2), 6);
    const auto &used = std::get<ManualDisplayRate>(row.evidence);
    quote(used.quote, manual.quote);
    EXPECT_EQ(used.effective_day, d);
    EXPECT_EQ(used.actor_ref, "operator");
    EXPECT_EQ(used.recorded_at_utc_ms, 0);
}

void historical(const DisplayRow &row, const Exact &rate, const Exact &value,
                const RateObservationContext &expected, const std::vector<HistoricalQuote> &legs,
                DisplayDay requested = d, DisplayDay returned = d, bool earlier = false) {
    resolved(row, DisplaySource::historical, rate, value);
    const auto &used = std::get<HistoricalEvidence>(row.evidence);
    EXPECT_EQ(used.requested_day, requested);
    EXPECT_EQ(used.returned_day, returned);
    EXPECT_EQ(used.earlier_day, earlier);
    const auto &context = used.context;
    EXPECT_EQ(context.observation_ref, expected.observation_ref);
    EXPECT_EQ(context.provider_ref, expected.provider_ref);
    EXPECT_EQ(context.configuration_ref, expected.configuration_ref);
    EXPECT_EQ(context.request_ref, expected.request_ref);
    EXPECT_EQ(context.source_evidence_ref, expected.source_evidence_ref);
    EXPECT_EQ(context.provider_snapshot_ref, expected.provider_snapshot_ref);
    EXPECT_EQ(context.fetched_at_utc_ms, expected.fetched_at_utc_ms);
    EXPECT_EQ(context.source_rate_time.original_text, expected.source_rate_time.original_text);
    EXPECT_EQ(context.source_rate_time.utc_ms, expected.source_rate_time.utc_ms);
    EXPECT_EQ(context.publication_time.original_text, expected.publication_time.original_text);
    EXPECT_EQ(context.publication_time.utc_ms, expected.publication_time.utc_ms);
    ASSERT_EQ(used.quotes.size(), legs.size());
    for (std::size_t i = 0; i < legs.size(); ++i) {
        EXPECT_EQ(used.quotes[i].ordinal, legs[i].ordinal);
        quote(used.quotes[i].quote, legs[i].quote);
    }
}

void rejected(const DisplayRow &row, DisplayGap reason, DisplayDay requested,
              std::optional<DisplayDay> returned) {
    ASSERT_TRUE(row.rejected_history);
    EXPECT_EQ(row.rejected_history->reason, reason);
    EXPECT_EQ(row.rejected_history->requested_day, requested);
    EXPECT_EQ(row.rejected_history->returned_day, returned);
}

void unconverted(const DisplayRow &row, DisplayGap reason) {
    EXPECT_EQ(row.source, DisplaySource::unconverted);
    EXPECT_EQ(row.unresolved, reason);
    EXPECT_FALSE(row.rate);
    EXPECT_FALSE(row.value);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(row.evidence));
}

TEST(HistoricalDisplay, AIdentityNeedsNoEvidence) {
    const auto s = make_effective_rate_snapshot(fixtures::snapshot());
    const auto report = convert("EUR", {{{"1.2000", "EUR"}, d, &s}});
    identity(report.rows.at(0), Exact(6, 5));
    total(report, Exact(6, 5));
}

TEST(HistoricalDisplay, BStoredPairPrecedesBothOffers) {
    const auto s = make_effective_rate_snapshot(fixtures::snapshot());
    const auto h = observation();
    const auto report =
        convert("EUR", {{{"1.234500", "USD"}, d, &s, HistoricalOffer{h, d, d}, manual}});
    stored(report.rows.at(0), "EUR", Exact(6, 5), Exact(7407, 5000));
    total(report, Exact(7407, 5000));
}

TEST(HistoricalDisplay, CStoredCrossUsesOneComponent) {
    const auto s = make_effective_rate_snapshot(fixtures::snapshot());
    const auto report = convert("GBP", {{{"3", "EUR"}, d, &s}});
    stored(report.rows.at(0), "GBP", Exact(1, 2), Exact(3, 2));
    total(report, Exact(3, 2));
}

TEST(HistoricalDisplay, DHistoricalInverseFetchedTodayPrecedesManual) {
    const auto h = observation();
    const auto report =
        convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, d, d}, manual}});
    historical(report.rows.at(0), Exact(4, 5), Exact(16, 5), h.data().context, {{1, usd}});
    total(report, Exact(16, 5));
}

TEST(HistoricalDisplay, EEmptySnapshotAllowsAuthorizedManualRate) {
    const auto s = make_effective_rate_snapshot(fixtures::empty_snapshot());
    const auto report = convert("EUR", {{{"4", "USD"}, d, &s, std::nullopt, manual}});
    manually_converted(report.rows.at(0));
    EXPECT_FALSE(report.rows.at(0).rejected_history);
    total(report, 6);
}

TEST(HistoricalDisplay, FMissingRatesLeaveVisibleOriginal) {
    const auto report = convert("EUR", {{{"4.00", "USD"}, d}});
    unconverted(report.rows.at(0), DisplayGap::no_rate);
    EXPECT_FALSE(report.rows.at(0).rejected_history);
    no_total(report);
}

TEST(HistoricalDisplay, GSevenDaysEarlierIsMarkedAndEligible) {
    const auto h = observation("earlier", {usd, gbp}, "2026-11-12");
    const auto earlier = 2026y / November / 12;
    const auto report =
        convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, d, earlier}}});
    historical(report.rows.at(0), Exact(4, 5), Exact(16, 5), h.data().context, {{1, usd}}, d,
               earlier, true);
    total(report, Exact(16, 5));
}

TEST(HistoricalDisplay, HTodayCannotReplaceHistoryOrQualifyAsAPastDay) {
    const auto later = observation("later", {usd, gbp}, "2026-11-21");
    const auto current = observation("current", {usd, gbp}, "2026-11-21");
    auto entered = manual;
    entered.effective_day = today;
    const auto report = convert(
        "EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{later, d, today}, entered},
                {{"4", "USD"}, today, nullptr, HistoricalOffer{current, today, today}, entered}});
    rejected(report.rows.at(0), DisplayGap::later_rate, d, today);
    unconverted(report.rows.at(0), DisplayGap::wrong_manual_day);
    rejected(report.rows.at(1), DisplayGap::amount_not_past, today, today);
    unconverted(report.rows.at(1), DisplayGap::amount_not_past);
    no_total(report);
}

TEST(HistoricalDisplay, IRequestMismatchSurvivesManualFallback) {
    const auto h = observation("mismatch", {usd, gbp}, "2026-11-18");
    const auto other = 2026y / November / 18;
    const auto report =
        convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, other, other}, manual}});
    rejected(report.rows.at(0), DisplayGap::request_mismatch, other, other);
    manually_converted(report.rows.at(0));
    total(report, 6);
}

TEST(HistoricalDisplay, JStoredInverseSumsExactTiesWithoutRounding) {
    const auto s = make_effective_rate_snapshot(fixtures::snapshot());
    const auto report = convert("USD", {{{"3.00", "EUR"}, d, &s}, {{"0.60", "EUR"}, d, &s}});
    stored(report.rows.at(0), "USD", Exact(5, 6), Exact(5, 2));
    stored(report.rows.at(1), "USD", Exact(5, 6), Exact(1, 2));
    total(report, 3);
}

TEST(HistoricalDisplay, KSignedMoneyKeepsPositiveRate) {
    const auto s = make_effective_rate_snapshot(fixtures::snapshot());
    const auto report = convert("USD", {{{"-1.80", "EUR"}, d, &s}});
    stored(report.rows.at(0), "USD", Exact(5, 6), Exact(-3, 2));
    total(report, Exact(-3, 2));
}

TEST(HistoricalDisplay, LMixedReportKeepsEachGapAndOnlySumsKnownValues) {
    const auto h = observation();
    const auto report = convert("EUR", {{{"2.00", "EUR"}, d},
                                        {{"4", "USD"}, d, nullptr, HistoricalOffer{h, d, d}},
                                        {{"7.20", "CAD"}, d},
                                        {{"1.0", "GBP"}, d}});
    identity(report.rows.at(0), 2);
    historical(report.rows.at(1), Exact(4, 5), Exact(16, 5), h.data().context, {{1, usd}});
    unconverted(report.rows.at(2), DisplayGap::no_rate);
    unconverted(report.rows.at(3), DisplayGap::no_rate);
    total(report, Exact(26, 5), true);
}

TEST(HistoricalDisplay, MEmptyReportHasCompleteZero) {
    const auto report = convert("EUR", {});
    total(report, 0);
}

TEST(HistoricalDisplay, NMaximumDecimalMagnitudeRetainsExponentSpelling) {
    const auto report = convert("USD", {{{std::string(256, '9') + "e256", "USD"}, d}});
    const cpp_int scale = pow(cpp_int(10), 256u);
    const Exact expected((scale - 1) * scale);
    identity(report.rows.at(0), expected);
    total(report, expected);
}

TEST(HistoricalDisplay, OExcessMoneyDigitsRejectEvenIdentity) {
    try {
        convert("USD", {{{std::string(257, '9'), "USD"}, d}});
        FAIL() << "Expected source money refusal";
    } catch (const RateSnapshotFailure &failure) {
        EXPECT_EQ(failure.code(), RateSnapshotError::resource_limit);
    }
}

TEST(HistoricalDisplay, PMalformedManualRateLeavesNextRowUsable) {
    const auto h = observation();
    auto bad = manual;
    bad.quote.original_decimal = "1/2";
    const auto report = convert("EUR", {{{"4", "USD"}, d, nullptr, std::nullopt, bad},
                                        {{"2", "GBP"}, d, nullptr, HistoricalOffer{h, d, d}}});
    unconverted(report.rows.at(0), DisplayGap::malformed_manual);
    EXPECT_FALSE(report.rows.at(0).rejected_history);
    historical(report.rows.at(1), Exact(5, 4), Exact(5, 2), h.data().context, {{2, gbp}});
    total(report, Exact(5, 2), true);
}

TEST(HistoricalDisplay, QUnknownReturnedDayCannotBeInferred) {
    const auto h = observation("unknown", {usd, gbp}, std::nullopt);
    const auto report =
        convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, d, std::nullopt}}});
    rejected(report.rows.at(0), DisplayGap::unknown_returned_day, d, std::nullopt);
    unconverted(report.rows.at(0), DisplayGap::unknown_returned_day);
    no_total(report);
}

TEST(HistoricalDisplay, RManualRateCannotBeInverted) {
    auto reverse = manual;
    reverse.quote = {"EUR", "USD", "1.5000"};
    const auto report = convert("EUR", {{{"4", "USD"}, d, nullptr, std::nullopt, reverse}});
    unconverted(report.rows.at(0), DisplayGap::wrong_manual_pair);
    EXPECT_FALSE(report.rows.at(0).rejected_history);
    no_total(report);
}

TEST(HistoricalDisplay, SSignedZeroIsResolvedAndCounts) {
    const auto h = observation();
    const auto report = convert("EUR", {{{"-0.00", "USD"}, d, nullptr, HistoricalOffer{h, d, d}}});
    historical(report.rows.at(0), Exact(4, 5), 0, h.data().context, {{1, usd}});
    total(report, 0);
}

TEST(HistoricalDisplay, TTooManyRowsRejectTheWholeCall) {
    const auto s = make_effective_rate_snapshot(fixtures::snapshot());
    const std::vector<DisplayInput> inputs(1025, DisplayInput{{"1.2000", "EUR"}, d, &s});
    EXPECT_THROW(convert("EUR", inputs), std::length_error);
}

TEST(HistoricalDisplay, UEightDaysEarlierIsTooOld) {
    const auto h = observation("old", {usd, gbp}, "2026-11-11");
    const auto old = 2026y / November / 11;
    const auto report = convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, d, old}}});
    rejected(report.rows.at(0), DisplayGap::too_old, d, old);
    unconverted(report.rows.at(0), DisplayGap::too_old);
    no_total(report);
}

TEST(HistoricalDisplay, VLaterDayIsIneligibleEvenBeforeToday) {
    const auto h = observation("later", {usd, gbp}, "2026-11-20");
    const auto later = 2026y / November / 20;
    const auto report = convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, d, later}}});
    rejected(report.rows.at(0), DisplayGap::later_rate, d, later);
    unconverted(report.rows.at(0), DisplayGap::later_rate);
    no_total(report);
}

TEST(HistoricalDisplay, WHistoricalDirectUsesOnlyTheRealQuote) {
    const auto h = observation();
    const auto report = convert("USD", {{{"2", "EUR"}, d, nullptr, HistoricalOffer{h, d, d}}});
    historical(report.rows.at(0), Exact(5, 4), Exact(5, 2), h.data().context, {{1, usd}});
    total(report, Exact(5, 2));
}

TEST(HistoricalDisplay, XHistoricalCrossRetainsBothLegsAndIndependentTimes) {
    const auto h = observation("cross", {usd, gbp}, "2026-11-19", {"", 0});
    const auto report = convert("USD", {{{"2", "GBP"}, d, nullptr, HistoricalOffer{h, d, d}}});
    historical(report.rows.at(0), Exact(25, 16), Exact(25, 8), h.data().context,
               {{1, usd}, {2, gbp}});
    total(report, Exact(25, 8));
}

TEST(HistoricalDisplay, YNeverJoinSeparateObservationsOrMixedBases) {
    const auto earlier = 2026y / November / 18;
    const auto first = observation("first", {gbp}, "2026-11-18");
    const auto second = observation("second", {usd});
    const auto mixed = observation("mixed", {usd, {"USD", "GBP", "0.800"}});
    const auto report =
        convert("USD", {{{"2", "GBP"}, d, nullptr, HistoricalOffer{first, d, earlier}},
                        {{"2", "GBP"}, d, nullptr, HistoricalOffer{second, d, d}},
                        {{"2", "GBP"}, d, nullptr, HistoricalOffer{mixed, d, d}}});
    rejected(report.rows.at(0), DisplayGap::missing_leg, d, earlier);
    rejected(report.rows.at(1), DisplayGap::missing_leg, d, d);
    rejected(report.rows.at(2), DisplayGap::no_common_base, d, d);
    unconverted(report.rows.at(0), DisplayGap::missing_leg);
    unconverted(report.rows.at(1), DisplayGap::missing_leg);
    unconverted(report.rows.at(2), DisplayGap::no_common_base);
    no_total(report);
}

TEST(HistoricalDisplay, ZSubtotalLimitPreservesAllRowsIncludingLaterIdentity) {
    // Differences have only prime factors of 20!, while each denominator is 1
    // modulo those primes. The reduced sum needs the full product, > 2^16560.
    const cpp_int factorial("2432902008176640000");
    const cpp_int scale = pow(cpp_int(10), 237u);
    std::vector<cpp_int> denominators;
    std::vector<FetchedRateObservation> observations;
    observations.reserve(20); // Keep borrowed references stable.
    std::vector<DisplayInput> inputs;
    for (unsigned i = 0; i < 20; ++i) {
        const auto date = 2026y / October / day{i + 1};
        const auto text = "2026-10-" + std::string(i < 9 ? "0" : "") + std::to_string(i + 1);
        const cpp_int n = factorial * (scale + i) + 1;
        denominators.push_back(n);
        observations.push_back(observation(text, {{"EUR", "USD", n.str()}}, text));
        inputs.push_back(
            {{"1", "USD"}, date, nullptr, HistoricalOffer{observations.back(), date, date}});
    }
    inputs.push_back({{"1", "EUR"}, d});
    const auto report = convert("EUR", inputs);
    EXPECT_FALSE(report.partial);
    EXPECT_FALSE(report.subtotal);
    EXPECT_EQ(report.subtotal_absence, SubtotalAbsence::arithmetic_limit);
    for (std::size_t i = 0; i < 20; ++i) {
        SCOPED_TRACE(i);
        const Exact reciprocal(cpp_int(1), denominators[i]);
        const auto date = *inputs[i].amount_day;
        historical(report.rows.at(i), reciprocal, reciprocal, observations[i].data().context,
                   {{1, {"EUR", "USD", denominators[i].str()}}}, date, date);
    }
    identity(report.rows.at(20), 1);
}

// #1583. An offer that no row needs still has to fit every limit of the call.
DisplayReport convert_beside(const ManualDisplayRate &unused) {
    return convert("EUR", {{{"1", "EUR"}, d}, {{"2", "EUR"}, d, nullptr, std::nullopt, unused}});
}

// `call` converts with one identifier of the given spelling, 1 to `most` bytes long.
void identifier_bounds(std::size_t most, const auto &call) {
    EXPECT_THROW(call(""), std::invalid_argument);
    call("X");
    call(std::string(most, 'X'));
    EXPECT_THROW(call(std::string(most + 1, 'X')), std::length_error);
}

TEST(HistoricalDisplay, AAUnusedManualDecimalOverALimitRejectsTheWholeCall) {
    const std::pair<std::string, std::string> bounds[]{
        {"1e" + std::string(510, '0'), "1e" + std::string(511, '0')},
        {std::string(256, '9'), std::string(257, '9')},
        {"1e256", "1e257"}};
    for (const auto &[most, over] : bounds) {
        SCOPED_TRACE(over.size());
        auto unused = manual;
        unused.quote.original_decimal = most;
        const auto report = convert_beside(unused);
        identity(report.rows.at(0), 1);
        identity(report.rows.at(1), 2);
        total(report, 3);
        unused.quote.original_decimal = over;
        EXPECT_THROW(convert_beside(unused), std::length_error);
    }
}

TEST(HistoricalDisplay, ABInvalidCivilDayRejectsEvenIdentity) {
    const auto report = convert("EUR", {{{"4", "EUR"}, 2026y / February / 28}});
    identity(report.rows.at(0), 4);
    total(report, 4);
    EXPECT_THROW(convert("EUR", {{{"4", "EUR"}, 2026y / February / 29}}), std::invalid_argument);
}

TEST(HistoricalDisplay, ACCurrencyIdentifiersHoldOneToSixtyFourBytes) {
    identifier_bounds(64, [](const std::string &target) { total(convert(target, {}), 0); });
    for (const auto end : {&RateQuoteInput::from_currency, &RateQuoteInput::to_currency})
        identifier_bounds(64, [end](const std::string &currency) {
            auto unused = manual;
            unused.quote.*end = currency;
            identity(convert_beside(unused).rows.at(1), 2);
        });
}

TEST(HistoricalDisplay, ADManualActorHoldsOneTo256Bytes) {
    identifier_bounds(256, [](const std::string &actor) {
        auto unused = manual;
        unused.actor_ref = actor;
        identity(convert_beside(unused).rows.at(1), 2);
    });
}

TEST(HistoricalDisplay, AEManualRateMustBePositive) {
    std::vector<DisplayInput> inputs;
    for (const auto *rate : {"0", "-1", "1"}) {
        auto needed = manual;
        needed.quote.original_decimal = rate;
        inputs.push_back({{"4", "USD"}, d, nullptr, std::nullopt, needed});
    }
    const auto report = convert("EUR", inputs);
    for (std::size_t i = 0; i < 2; ++i) {
        SCOPED_TRACE(i);
        unconverted(report.rows.at(i), DisplayGap::malformed_manual);
        EXPECT_FALSE(report.rows.at(i).rejected_history);
    }
    const auto &row = report.rows.at(2);
    resolved(row, DisplaySource::manual, 1, 4);
    EXPECT_FALSE(row.rejected_history);
    const auto &used = std::get<ManualDisplayRate>(row.evidence);
    quote(used.quote, {"USD", "EUR", "1"});
    EXPECT_EQ(used.effective_day, d);
    EXPECT_EQ(used.actor_ref, "operator");
    EXPECT_EQ(used.recorded_at_utc_ms, 0);
    total(report, 4, true);
}

TEST(HistoricalDisplay, AFUnknownAmountDayCannotUseHistory) {
    const auto h = observation();
    const auto report =
        convert("EUR", {{{"4", "USD"}, std::nullopt, nullptr, HistoricalOffer{h, d, d}}});
    rejected(report.rows.at(0), DisplayGap::unknown_amount_day, d, d);
    unconverted(report.rows.at(0), DisplayGap::unknown_amount_day);
    no_total(report);
}

TEST(HistoricalDisplay, AGUnknownRequestDayCannotBeInferred) {
    const auto h = observation();
    const auto report =
        convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, std::nullopt, d}}});
    const auto &history = report.rows.at(0).rejected_history;
    ASSERT_TRUE(history);
    EXPECT_EQ(history->reason, DisplayGap::unknown_request_day);
    EXPECT_FALSE(history->requested_day);
    EXPECT_EQ(history->returned_day, d);
    unconverted(report.rows.at(0), DisplayGap::unknown_request_day);
    no_total(report);
}

TEST(HistoricalDisplay, AHSnapshotWithoutThePairFallsThroughToHistory) {
    const auto s = make_effective_rate_snapshot(fixtures::snapshot());
    const RateQuoteInput cad{"EUR", "CAD", "1.250"};
    const auto h = observation("history", {cad});
    const auto report = convert("EUR", {{{"4", "CAD"}, d, &s, HistoricalOffer{h, d, d}}});
    historical(report.rows.at(0), Exact(4, 5), Exact(16, 5), h.data().context, {{1, cad}});
    total(report, Exact(16, 5));
}

TEST(HistoricalDisplay, AISevenDayWindowCrossesMonthAndYear) {
    const auto asked = 2026y / January / 3;
    const auto seven = 2025y / December / 27;
    const auto eight = 2025y / December / 26;
    const auto h7 = observation("seven", {usd, gbp}, "2025-12-27");
    const auto h8 = observation("eight", {usd, gbp}, "2025-12-26");
    const auto report =
        convert("EUR", {{{"4", "USD"}, asked, nullptr, HistoricalOffer{h7, asked, seven}},
                        {{"4", "USD"}, asked, nullptr, HistoricalOffer{h8, asked, eight}}});
    historical(report.rows.at(0), Exact(4, 5), Exact(16, 5), h7.data().context, {{1, usd}}, asked,
               seven, true);
    rejected(report.rows.at(1), DisplayGap::too_old, asked, eight);
    unconverted(report.rows.at(1), DisplayGap::too_old);
    total(report, Exact(16, 5), true);
}

TEST(HistoricalDisplay, AJObservationWithoutQuotesHasNoCommonBase) {
    const auto h = observation("empty", {});
    const auto report = convert("EUR", {{{"4", "USD"}, d, nullptr, HistoricalOffer{h, d, d}}});
    rejected(report.rows.at(0), DisplayGap::no_common_base, d, d);
    unconverted(report.rows.at(0), DisplayGap::no_common_base);
    no_total(report);
}
} // namespace
