// SPDX-License-Identifier: GPL-3.0-or-later
// RATES-009 T1 (#553): pure exact retained valuation, ERV1/EVK1 codecs and NUM-04.
// Sources: exact-valuation-storage-v1 (SC) §§2-8, exact-retained-valuations-v1 (LC),
// plan examples E1-E5, E8-E11, E13, E14, E20 and gates O1/O2, advisor ruling 553.1.
#include "../fixtures/exact_valuation_vectors.hpp"
#include "../fixtures/valuation_snapshot_codec_vectors.hpp"
#include "rules_005/fixture.hpp"

#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <initializer_list>
#include <limits>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <subathon/core/application_plan.hpp>
#include <subathon/core/exact_valuation.hpp>
#include <subathon/server/retained_exact_valuation.hpp>
#include <utility>
#include <vector>

namespace {
using namespace subathon::core;
using Error = ExactValuationError;
using Input = ExactRetainedValuationInput;
using Int = boost::multiprecision::cpp_int;
using I64 = std::numeric_limits<std::int64_t>; // V553T-4
using subathon::server::RetainedExactValuationDocument;
namespace rule_simulator = subathon::server::rule_simulator;
namespace vec = subathon::test::exact_valuation;
namespace wire = subathon::test::valuation_snapshot;
using wire::byte;
using wire::field;
using wire::u32;
constexpr std::int64_t distinct_utc = 0x0102030405060708; // V553T-5: I64 bytes 01 02 .. 08

// ---- Inputs -----------------------------------------------------------------
EffectiveRateSnapshotInput snapshot_s() { // E1: EUR->USD 1.20, EUR 1/1, USD 6/5.
    return {"S",
            {},
            {},
            {{{"o", "p", "c", "r", "e", {}, {}, {}, {}}, {{"EUR", "USD", "1.20"}}}},
            {},
            {FetchedRateConstraint{"o", 1}},
            {{{{"EUR", "1", "1"}, {"USD", "6", "5"}}}}};
}
Input e1(std::string amount = "1.20", std::string currency = "USD") {
    return {"r", {std::move(amount), std::move(currency)}, "EUR", "5",
            "6", SnapshotValuationInput{snapshot_s()}};
}
Input identity() { return {"r", {"1", "U"}, "U", "1", "1", IdentityValuationBasis{}}; }
Input manual(std::optional<std::int64_t> at = {}) {
    return {"r", {"1", "U"}, "V", "2", "1", ManualValuationBasis{"U", "V", "2", "d", "a", "x", at}};
}
ManualValuationBasis &manual_of(Input &in) { return std::get<ManualValuationBasis>(in.basis); }
EffectiveRateSnapshotInput &snap(Input &in) {
    return std::get<SnapshotValuationInput>(in.basis).snapshot;
}
Input rated(Input in, std::string n, std::string d) { // same value, other N/D
    in.effective_numerator = std::move(n);
    in.effective_denominator = std::move(d);
    return in;
}
template <typename Edit> Input edit(Input in, Edit change) { // one-row variant of a base
    change(in);
    return in;
}
Exact rate_of(const ExactRetainedValuation &value) {
    return Exact{Int{value.data().effective_numerator}} / Int{value.data().effective_denominator};
}
std::string power_of_two_8192(int offset) { // 2^8192 + offset, 2467 decimal digits.
    return ((Int{1} << 8192) + offset).str();
}

// ---- Documents (built from §5 primitives; the literals in the fixture pin them) --
std::string erv1_doc(std::string_view resolution, std::string_view money, std::string_view currency,
                     std::string_view comparison, std::string_view n, std::string_view d,
                     const std::string &basis, std::string_view magic = "ERV1") {
    return std::string(magic) + field(resolution) + field(money) + field(currency) +
           field(comparison) + field(n) + field(d) + basis;
}
const std::string manual_basis =
    byte(2) + field("U") + field("V") + field("2") + field("d") + field("a") + field("x") + byte(0);
std::string snapshot_basis() { return byte(1) + field(vec::rsv1_s); }
const std::string rsv1(vec::rsv1_s); // the supplied EVK1 snapshot document S
std::string e1_doc(std::string_view n = "5", std::string_view d = "6",
                   std::string_view currency = "USD") {
    return erv1_doc("r", "1.20", currency, "EUR", n, d, snapshot_basis());
}
ExactValuationDocument erv1(std::string document, std::string_view format = vec::erv1_format) {
    return {std::string(format), std::move(document)};
}
RetainedExactValuationDocument evk1(std::string value, std::optional<std::string> snapshot = {},
                                    std::string_view format = vec::evk1_format) {
    RetainedExactValuationDocument out{{std::string(format), std::move(value)}, {}};
    if (snapshot)
        out.snapshot = ExactValuationDocument{std::string(vec::rsv1_format), std::move(*snapshot)};
    return out;
}

template <typename Call>
void refuses(Error expected, Call call,
             std::source_location where = std::source_location::current()) {
    SCOPED_TRACE(testing::Message() << "line " << where.line());
    // The Stage 1 sentinel is std::logic_error, so every refusal row is red on the stub.
    EXPECT_THROW(
        {
            try {
                static_cast<void>(call());
            } catch (const ExactValuationFailure &failure) {
                EXPECT_EQ(failure.code(), expected);
                throw;
            }
        },
        ExactValuationFailure);
}
void refuses_make(Error expected, const Input &in,
                  std::source_location where = std::source_location::current()) {
    refuses(expected, [&] { return make_exact_retained_valuation(in); }, where);
}
void refuses_erv1(Error expected, std::string document, std::string_view format = vec::erv1_format,
                  std::source_location where = std::source_location::current()) {
    const auto envelope = erv1(std::move(document), format);
    refuses(expected, [&] { return decode_exact_retained_valuation(envelope); }, where);
}
void refuses_evk1(Error expected, const RetainedExactValuationDocument &document,
                  std::source_location where = std::source_location::current()) {
    refuses(
        expected, [&] { return subathon::server::decode_retained_exact_valuation(document); },
        where);
}

// ---- E1-E5: literal values and codecs -------------------------------------------
TEST(ExactValuation, E1SnapshotInverseIsFiveSixthsAndKeepsQuoteSpelling) {
    const auto value = make_exact_retained_valuation(e1());
    const auto &data = value.data();
    EXPECT_EQ(data.resolution_ref, "r");
    EXPECT_EQ(data.original_money, (ReceiptMoney{"1.20", "USD"}));
    EXPECT_EQ(data.comparison_currency, "EUR");
    EXPECT_EQ(data.effective_numerator, "5");
    EXPECT_EQ(data.effective_denominator, "6");
    const auto *basis = std::get_if<SnapshotValuationBasis>(&data.basis);
    ASSERT_NE(basis, nullptr);
    const auto &model = basis->snapshot.data();
    EXPECT_EQ(model.snapshot_ref, "S");
    ASSERT_EQ(model.sources.size(), 1U);
    ASSERT_EQ(model.sources[0].data().quotes.size(), 1U);
    const auto &quote = model.sources[0].data().quotes[0];
    EXPECT_EQ(quote.from_currency, "EUR");
    EXPECT_EQ(quote.to_currency, "USD");
    EXPECT_EQ(quote.rate.original(), "1.20");
    // 1.20 USD x 5/6 EUR/USD = 1 EUR exactly (LC EV01).
    EXPECT_EQ(make_rate_money(data.original_money).data().value * rate_of(value), Exact{1});
}

TEST(ExactValuation, E2FullAndRetainedCodecsRoundTripLiteralBytes) {
    const auto value = make_exact_retained_valuation(e1());
    const auto full = std::string(vec::erv1_e1_head) + std::string(vec::rsv1_s);
    EXPECT_EQ(e1_doc(), full);
    const auto encoded = encode_exact_retained_valuation(value);
    EXPECT_EQ(encoded.format_ref, vec::erv1_format);
    EXPECT_EQ(encoded.document, full);
    const auto decoded = decode_exact_retained_valuation(erv1(full));
    EXPECT_TRUE(decoded == value);
    EXPECT_EQ(decoded.data().effective_numerator, "5");
    EXPECT_EQ(decoded.data().effective_denominator, "6");
    EXPECT_EQ(encode_exact_retained_valuation(decoded).document, full);

    const auto retained = subathon::server::encode_retained_exact_valuation(value);
    EXPECT_EQ(retained.value.format_ref, vec::evk1_format);
    EXPECT_EQ(retained.value.document, vec::evk1_e1);
    ASSERT_TRUE(retained.snapshot);
    EXPECT_EQ(retained.snapshot->format_ref, vec::rsv1_format);
    EXPECT_EQ(retained.snapshot->document, vec::rsv1_s);
    const auto hydrated = subathon::server::decode_retained_exact_valuation(
        evk1(std::string(vec::evk1_e1), std::string(vec::rsv1_s)));
    EXPECT_TRUE(hydrated == value);
    EXPECT_TRUE(hydrated == decoded);
}

TEST(ExactValuation, E3IdentityIsThirtyFiveBytesInBothForms) {
    EXPECT_EQ(erv1_doc("r", "1", "U", "U", "1", "1", byte(0)), vec::erv1_identity);
    const auto value = make_exact_retained_valuation(identity());
    EXPECT_TRUE(std::holds_alternative<IdentityValuationBasis>(value.data().basis));
    EXPECT_EQ(encode_exact_retained_valuation(value).document, vec::erv1_identity);
    EXPECT_TRUE(decode_exact_retained_valuation(erv1(std::string(vec::erv1_identity))) == value);
    const auto retained = subathon::server::encode_retained_exact_valuation(value);
    EXPECT_EQ(retained.value.document, vec::evk1_identity);
    EXPECT_FALSE(retained.snapshot);
    EXPECT_TRUE(subathon::server::decode_retained_exact_valuation(retained) == value);
}

TEST(ExactValuation, E4ManualIsSixtySixBytesAndKnownUtcZeroAddsEight) {
    EXPECT_EQ(erv1_doc("r", "1", "U", "V", "2", "1", manual_basis), vec::erv1_manual);
    for (const auto &[at, literal] :
         {std::pair{std::optional<std::int64_t>{}, vec::erv1_manual},
          std::pair{std::optional<std::int64_t>{0}, vec::erv1_manual_utc0},
          std::pair{std::optional<std::int64_t>{-258}, vec::erv1_manual_m258},         // V553T-2
          std::pair{std::optional<std::int64_t>{4294967297}, vec::erv1_manual_2p32p1}, // V553T-3
          std::pair{std::optional<std::int64_t>{9007199254740993},
                    vec::erv1_manual_2p53p1},                                             // V553T-4
          std::pair{std::optional<std::int64_t>{I64::min()}, vec::erv1_manual_i64min},    // V553T-4
          std::pair{std::optional<std::int64_t>{distinct_utc}, vec::erv1_manual_b1to8},   // V553T-5
          std::pair{std::optional<std::int64_t>{I64::max()}, vec::erv1_manual_i64max}}) { // V553T-4
        SCOPED_TRACE(literal.size());
        const auto value = make_exact_retained_valuation(manual(at));
        EXPECT_EQ(encode_exact_retained_valuation(value).document, literal);
        const auto decoded = decode_exact_retained_valuation(erv1(std::string(literal)));
        EXPECT_TRUE(decoded == value);
        EXPECT_EQ(std::get<ManualValuationBasis>(decoded.data().basis).recorded_at_utc_ms, at);
    }
}

TEST(ExactValuation, E4ManualKeyIsTheSameFieldsUnderEvk1) { // T553A-6
    for (const auto &[at, literal] :
         {std::pair{std::optional<std::int64_t>{}, vec::evk1_manual},
          std::pair{std::optional<std::int64_t>{0}, vec::evk1_manual_utc0},
          std::pair{std::optional<std::int64_t>{-258}, vec::evk1_manual_m258},         // V553T-2
          std::pair{std::optional<std::int64_t>{4294967297}, vec::evk1_manual_2p32p1}, // V553T-3
          std::pair{std::optional<std::int64_t>{9007199254740993},
                    vec::evk1_manual_2p53p1},                                             // V553T-4
          std::pair{std::optional<std::int64_t>{I64::min()}, vec::evk1_manual_i64min},    // V553T-4
          std::pair{std::optional<std::int64_t>{distinct_utc}, vec::evk1_manual_b1to8},   // V553T-5
          std::pair{std::optional<std::int64_t>{I64::max()}, vec::evk1_manual_i64max}}) { // V553T-4
        SCOPED_TRACE(literal.size());
        const auto value = make_exact_retained_valuation(manual(at));
        const auto retained = subathon::server::encode_retained_exact_valuation(value);
        EXPECT_EQ(retained.value.format_ref, vec::evk1_format);
        EXPECT_EQ(retained.value.document, literal);
        EXPECT_FALSE(retained.snapshot);
        const auto decoded =
            subathon::server::decode_retained_exact_valuation(evk1(std::string(literal)));
        EXPECT_TRUE(decoded == value);
        const auto &basis = std::get<ManualValuationBasis>(decoded.data().basis);
        EXPECT_EQ(basis.decision_ref, "d");
        EXPECT_EQ(basis.actor_ref, "a");
        EXPECT_EQ(basis.recorded_at_utc_ms, at);
    }
}

TEST(ExactValuation, E5ManualBackwardEntryKeepsSpellingDirectionAndAudit) {
    Input in{"r",   {"1.20", "USD"},
             "EUR", "5",
             "6",   ManualValuationBasis{"EUR", "USD", "1.2000", "d", "a", "x", {}}};
    const auto value = make_exact_retained_valuation(in);
    EXPECT_EQ(value.data().effective_numerator, "5");
    EXPECT_EQ(value.data().effective_denominator, "6");
    const auto *basis = std::get_if<ManualValuationBasis>(&value.data().basis);
    ASSERT_NE(basis, nullptr);
    EXPECT_EQ(basis->entered_from_currency, "EUR");
    EXPECT_EQ(basis->entered_to_currency, "USD");
    EXPECT_EQ(basis->original_decimal, "1.2000");
    EXPECT_EQ(basis->decision_ref, "d");
    EXPECT_EQ(basis->actor_ref, "a");
    EXPECT_EQ(basis->reason, "x");
    EXPECT_EQ(basis->recorded_at_utc_ms, std::nullopt);
}

// Rich snapshot for unknown-metadata and leaf rows: USD and XYZ both 6/5, EUR and
// EUQ both 1/1 (EUQ through manual override m), so currencies can vary singly.
EffectiveRateSnapshotInput rich() {
    return {
        "S",
        "P",
        0,
        {{{"o", "p", "c", "r", "e", "ps", 0, {"t", {}}, {std::string{}, {}}},
          {{"EUR", "USD", "1.20"}, {"EUR", "XYZ", "1.20"}}}},
        {{"m", RateOverrideKind::temporary, "EUR", "EUQ", "1", "d", "a", "x", 0}},
        {FetchedRateConstraint{"o", 1}, FetchedRateConstraint{"o", 2}, ManualRateConstraint{"m"}},
        {{{{"EUQ", "1", "1"}, {"EUR", "1", "1"}, {"USD", "6", "5"}, {"XYZ", "6", "5"}}}}};
}
Input rich_value() {
    return {"r", {"1.20", "USD"}, "EUR", "5", "6", SnapshotValuationInput{rich()}};
}

TEST(ExactValuation, UnknownMetadataStaysUnknownThroughBothCodecs) {
    const auto value = make_exact_retained_valuation(rich_value());
    const auto full = decode_exact_retained_valuation(encode_exact_retained_valuation(value));
    const auto retained = subathon::server::decode_retained_exact_valuation(
        subathon::server::encode_retained_exact_valuation(value));
    for (const auto *decoded : {&full, &retained}) {
        EXPECT_TRUE(*decoded == value);
        const auto &model = std::get<SnapshotValuationBasis>(decoded->data().basis).snapshot.data();
        const auto &context = model.sources.at(0).data().context;
        EXPECT_EQ(context.fetched_at_utc_ms, std::optional<std::int64_t>{0}); // known zero
        EXPECT_EQ(context.source_rate_time.original_text, std::optional<std::string>{"t"});
        EXPECT_EQ(context.source_rate_time.utc_ms, std::nullopt); // no borrowed instant
        EXPECT_EQ(context.publication_time.original_text, std::optional<std::string>{""});
        EXPECT_EQ(context.publication_time.utc_ms, std::nullopt);
        EXPECT_EQ(model.constructed_at_utc_ms, std::optional<std::int64_t>{0});
    }
}

// ---- NUM-04 (E8-E11) through the RULES-005 explicit-valuation path ---------------
// Ruling 553.1 Q5: {N, D}, money and pair come from the admitted value's
// accessors. The legacy decimal 0.83 is a placeholder that the explicit
// valuation supersedes; a dropped valuation would convert at 0.83.
std::optional<rule_simulator::QuoteTrace> simulate_quote(const ExactRetainedValuation &value) {
    const auto &d = value.data();
    const auto config =
        validate_rule_configuration({"fx-cfg",
                                     {},
                                     {rules_005::rule("valued", RuleTriggerKind::payment_confirmed,
                                                      {rules_005::time("t", "1")})}});
    const auto root = rules_005::root("N");
    auto in = rules_005::inputs(10'000);
    rules_005::add_root(in, root);
    const HistoricalValuation legacy{
        d.resolution_ref, d.original_money, d.comparison_currency, "0.83", {}, "S", {}, {}, {}, {}};
    auto capture = rules_005::retain(
        root.event, config, RuleTriggerKind::payment_confirmed, "payment_confirmed",
        {RuleMoney{RuleMoneyField::source_amount, d.original_money}, PaymentEvidence::confirmed},
        legacy, d.original_money);
    capture.explicit_valuations.push_back({d.resolution_ref,
                                           root.event.event,
                                           {RuleMoneyField::source_amount, d.original_money},
                                           d.comparison_currency,
                                           d.effective_numerator,
                                           d.effective_denominator});
    in.captures.push_back(std::move(capture));
    rules_005::turn(in, "convert", rules_005::event(root.event));
    const auto result = rule_simulator::inspect_simulation(
        rules_005::replay("num-04", std::move(in)), rules_005::limits);
    EXPECT_EQ(result.completion, rule_simulator::Completion::complete);
    if (result.trace.size() != 1U)
        return {};
    return result.trace.front().quote;
}

TEST(ExactValuationNum04, E8E10ConvertExactlyThenRoundOnceHalfEven) {
    struct Row {
        const char *amount;
        Exact converted;
        std::int64_t units;
        Exact residual;
    };
    for (const auto &row : {Row{"1.20", Exact{1}, 1, Exact{0}},         // E1
                            Row{"0.60", Exact{1, 2}, 0, Exact{1, 2}},   // E8
                            Row{"1.80", Exact{3, 2}, 2, Exact{-1, 2}},  // E8
                            Row{"3.00", Exact{5, 2}, 2, Exact{1, 2}},   // E8
                            Row{"3", Exact{5, 2}, 2, Exact{1, 2}},      // E10
                            Row{"9", Exact{15, 2}, 8, Exact{-1, 2}}}) { // E10
        SCOPED_TRACE(row.amount);
        const auto value = make_exact_retained_valuation(e1(row.amount));
        const auto quote = simulate_quote(value);
        ASSERT_TRUE(quote);
        EXPECT_EQ(quote->rate, Exact(5, 6));
        EXPECT_EQ(quote->converted, row.converted);
        const auto requested = quote->converted * Exact{1}; // 1 ms per EUR
        const auto units = round_effect_units(requested);
        EXPECT_EQ(units, row.units);
        EXPECT_EQ(requested - units, row.residual);
    }
}

TEST(ExactValuationNum04, E9FactorAppliesBeforeTheOnlyRounding) {
    const auto quote = simulate_quote(make_exact_retained_valuation(e1("0.60")));
    ASSERT_TRUE(quote);
    EXPECT_EQ(quote->converted, Exact(1, 2));
    EXPECT_EQ(round_effect_units(quote->converted * 3), 2);
    EXPECT_EQ(round_effect_units(quote->converted) * 3, 0); // the forbidden early rounding
}

TEST(ExactValuationNum04, E11HalfEvenAboveInt64MaxIsRangeOverflowNotResource) {
    const auto quote = simulate_quote(make_exact_retained_valuation(e1("11068046444225730969")));
    ASSERT_TRUE(quote);
    EXPECT_EQ(quote->converted, Exact(Int{"18446744073709551615"}, Int{2})); // ...807.5
    // CORE-001 range overflow is the signal the reviewed workflow turns into a
    // whole-input numeric hold (rule_simulator.cpp l.677-678); not length_error.
    EXPECT_THROW(static_cast<void>(round_effect_units(quote->converted)), std::overflow_error);
}

// ---- Refusal sweep: one invalid input per row, every ExactValuationError -------
// allocation_failure has no deterministic pure row (SC §8 l.671: no allocator tautologies).
TEST(ExactValuationRefusalSweep, FactoryOneFaultPerReason) {
    using V = Input &;
    refuses_make(Error::resource_limit,
                 edit(identity(), [](V v) { v.resolution_ref = std::string(257, 'r'); }));
    refuses_make(Error::invalid_reference, edit(identity(), [](V v) { v.resolution_ref.clear(); }));
    refuses_make(Error::invalid_money,
                 edit(identity(), [](V v) { v.original_money.original_decimal = "x"; }));
    refuses_make(Error::invalid_rate, edit(manual(), [](V v) { v.effective_numerator = "02"; }));
    refuses_make(Error::invalid_basis, edit(identity(), [](V v) { v.comparison_currency = "V"; }));
    refuses_make(Error::missing_pair, e1("1.20", "CHF")); // never identity or zero
    refuses_make(Error::inconsistent_rate, rated(e1(), "6", "5"));
    refuses_make(Error::inconsistent_rate, rated(manual(), "1", "2"));
}

TEST(ExactValuationRefusalSweep, Erv1DecodeOneFaultPerReason) {
    // resource_limit and malformed_document rows: O1CodecOrder (format 257, trailing byte).
    const std::string identity_doc(vec::erv1_identity);
    refuses_erv1(Error::unsupported_format, identity_doc, "subathon.internal.exact-valuation.v2");
    refuses_erv1(Error::invalid_reference, erv1_doc("", "1", "U", "U", "1", "1", byte(0)));
    refuses_erv1(Error::invalid_money, erv1_doc("r", "x", "U", "U", "1", "1", byte(0)));
    refuses_erv1(Error::invalid_rate, erv1_doc("r", "1", "U", "U", "1", "0", byte(0)));
    refuses_erv1(Error::invalid_basis, erv1_doc("r", "1", "U", "V", "1", "1", byte(0)));
    refuses_erv1(Error::missing_pair, e1_doc("5", "6", "CHF"));
    refuses_erv1(Error::inconsistent_rate, e1_doc("6", "5"));
}

TEST(ExactValuationRefusalSweep, Evk1DecodeOneFaultPerReason) {
    // EVK1 resource/unsupported/malformed rows: ExactValuationBudgets and O1CodecOrder.
    const std::string key(vec::evk1_e1);
    const auto other = "RSV1" + field("T") + byte(0) + byte(0) + u32(0) + u32(0) + u32(0) + u32(0);
    refuses_evk1(Error::missing_target, evk1(key));
    refuses_evk1(Error::identity_conflict, evk1(key, other));
    // T553A-5(a), ruling 553.3: a supplied snapshot under an identity or manual key.
    refuses_evk1(Error::identity_conflict, evk1(std::string(vec::evk1_identity), rsv1));
    refuses_evk1(Error::identity_conflict, evk1(std::string(vec::evk1_manual), rsv1));
    // V553T-1 (SC l.202): matching identity S, but 6/5 contradicts S's USD->EUR 5/6.
    const auto inverted =
        erv1_doc("r", "1.20", "USD", "EUR", "6", "5", byte(1) + field("S"), "EVK1");
    refuses_evk1(Error::inconsistent_rate, evk1(inverted, rsv1));
}

// SC l.525-526: presence checks follow the fitting scan AND common semantics.
TEST(ExactValuationGates, Evk1CommonSemanticsBeforePresenceChecks) {
    const auto snapshot_key =
        erv1_doc("", "1.20", "USD", "EUR", "5", "6", byte(1) + field("S"), "EVK1");
    refuses_evk1(Error::invalid_reference, evk1(snapshot_key)); // T553A-4: not missing_target
    const auto identity_key = erv1_doc("", "1", "U", "U", "1", "1", byte(0), "EVK1");
    refuses_evk1(Error::invalid_reference,
                 evk1(identity_key, rsv1)); // T553A-5(a): not identity_conflict
}

TEST(ExactValuationRefusalSweep, LegacyAdapterOneFaultPerReason) {
    HistoricalValuation legacy{"r", {"1.20", "USD"}, "EUR", "unparsed", {}, "S", {}, {}, {}, {}};
    refuses(Error::unusable_legacy_valuation,
            [&] { return interpret_legacy_effective_rate(legacy); });
    legacy.effective_rate_decimal = "1" + std::string(256, '0'); // 257 digits
    refuses(Error::resource_limit, [&] { return interpret_legacy_effective_rate(legacy); });
}

// ---- E13/E14 invalid rationals, factory and fitting decode --------------------
TEST(ExactValuation, E13NoncanonicalOrNonpositiveRationalsAreInvalidRate) {
    const std::pair<const char *, const char *> rows[] = {{"05", "6"}, {"5", "06"}, {"10", "12"},
                                                          {"0", "1"},  {"1", "0"},  {"+5", "6"},
                                                          {"-5", "6"}, {"5", "-6"}};
    for (const auto &[n, d] : rows) {
        SCOPED_TRACE(std::string(n) + "/" + d);
        refuses_make(Error::invalid_rate, rated(e1(), n, d));
        refuses_erv1(Error::invalid_rate, e1_doc(n, d)); // O1 item 4
    }
}

TEST(ExactValuation, E14ComponentBoundsRefuseBeforeGcd) {
    const auto at_limit = power_of_two_8192(-1); // 2467 bytes, 8192 bits
    const auto over_bits = power_of_two_8192(0); // 2467 bytes, 8193 bits
    ASSERT_EQ(at_limit.size(), 2467U);
    ASSERT_EQ(over_bits.size(), 2467U);
    const std::string over_bytes = "1" + std::string(2467, '0');
    for (const bool numerator : {true, false}) {
        SCOPED_TRACE(numerator ? "numerator" : "denominator");
        const auto with = [&](const std::string &component, std::string other) {
            auto in = manual();
            in.effective_numerator = numerator ? component : other;
            in.effective_denominator = numerator ? other : component;
            return in;
        };
        refuses_make(Error::inconsistent_rate, with(at_limit, "2")); // fits; 2/1 differs
        refuses_make(Error::resource_limit, with(over_bits, "2"));   // gcd 2 never reached
        refuses_make(Error::resource_limit, with(over_bytes, "2"));
        refuses_erv1(Error::resource_limit,
                     erv1_doc("r", "1", "U", "V", numerator ? over_bits : "2",
                              numerator ? "2" : over_bits, manual_basis));
    }
}

// ---- O1 codec order (SC §7 l.509-522) -------------------------------------------
TEST(ExactValuationGates, O1CodecOrder) {
    const std::string identity_doc(vec::erv1_identity);
    const std::string unknown = "subathon.internal.exact-valuation.v2";
    // 1: outer ceilings precede identity.
    refuses_erv1(Error::resource_limit, identity_doc, std::string(257, 'u'));
    refuses_erv1(Error::resource_limit, std::string(65537, 'x'), unknown);
    // 2: unknown identity; truncated over-limit body not inspected.
    refuses_erv1(Error::unsupported_format, "ERV1" + u32(0xffffffffU), unknown);
    // 3a: fixed token absent.
    refuses_erv1(Error::malformed_document, "");
    refuses_erv1(Error::malformed_document, "ERV");
    refuses_erv1(Error::malformed_document, "ERV1" + std::string(2, '\0'));
    // 3b: over-limit length before its absent body.
    refuses_erv1(Error::resource_limit, "ERV1" + u32(257));
    // 3c: bad magic, unknown tag, trailing byte.
    refuses_erv1(Error::malformed_document, "ERV2" + identity_doc.substr(4));
    refuses_erv1(Error::malformed_document, std::string(vec::evk1_identity));
    refuses_erv1(Error::malformed_document, erv1_doc("r", "1", "U", "U", "1", "1", byte(3)));
    auto bad_optional = std::string(vec::erv1_manual);
    bad_optional.back() = '\x02';
    refuses_erv1(Error::malformed_document, bad_optional);
    refuses_erv1(Error::malformed_document, identity_doc + byte(0));
    refuses_evk1(Error::malformed_document,
                 evk1(erv1_doc("r", "1", "U", "U", "1", "1", byte(3), "EVK1")));
}

// ---- O2 factory stage order: two faults, the earlier stage wins ----------------
TEST(ExactValuationGates, O2FactoryStagePairs) {
    auto preflight = identity(); // (1) beats (2): a later field's length beats an earlier reference
    preflight.resolution_ref.clear();
    preflight.comparison_currency = std::string(65, 'U');
    refuses_make(Error::resource_limit, preflight);
    auto reference = identity(); // reference beats money
    reference.resolution_ref.clear();
    reference.original_money.original_decimal = "x";
    refuses_make(Error::invalid_reference, reference);
    auto money = manual(); // money beats rational
    money.original_money.original_decimal = "x";
    money.effective_numerator = "02";
    refuses_make(Error::invalid_money, money);
    auto rational = identity(); // (2) rational beats (3) basis shape
    rational.comparison_currency = "V";
    rational.effective_numerator = "01";
    refuses_make(Error::invalid_rate, rational);
    auto shape = rated(e1(), "7", "1"); // (3) shape beats (4) consistency
    shape.original_money.currency = "EUR";
    refuses_make(Error::invalid_basis, shape);
}

// ---- Byte budgets ---------------------------------------------------------------
// Each declared length at its ceiling is admitted (body then absent: malformed);
// ceiling + 1 is resource_limit before the body (SC §7 item 3).
TEST(ExactValuationBudgets, DecodeChargesEveryDeclaredLength) {
    struct Charge {
        std::string name, prefix;
        std::uint32_t limit;
    };
    struct Field {
        const char *name;
        std::uint32_t limit;
        const char *value;
    };
    const Field common[] = {{"resolution", 256, "r"}, {"money", 512, "1"}, {"currency", 64, "U"},
                            {"comparison", 64, "V"},  {"N", 2467, "2"},    {"D", 2467, "1"}};
    const Field entered[] = {{"from", 64, "U"},      {"to", 64, "V"},     {"decimal", 512, "2"},
                             {"decision", 256, "d"}, {"actor", 256, "a"}, {"reason", 4096, "x"}};
    for (const std::string magic : {"ERV1", "EVK1"}) {
        std::vector<Charge> charges;
        auto prefix = magic;
        for (const auto &f : common) {
            charges.push_back({f.name, prefix, f.limit});
            prefix += field(f.value);
        }
        charges.push_back({"snapshot", prefix + byte(1), magic == "ERV1" ? 32768U : 256U});
        prefix += byte(2);
        for (const auto &f : entered) {
            charges.push_back({f.name, prefix, f.limit});
            prefix += field(f.value);
        }
        for (const auto &charge : charges) {
            SCOPED_TRACE(magic + " " + charge.name);
            const auto at = charge.prefix + u32(charge.limit);
            const auto over = charge.prefix + u32(charge.limit + 1);
            if (magic == "ERV1") {
                refuses_erv1(Error::malformed_document, at);
                refuses_erv1(Error::resource_limit, over);
            } else {
                refuses_evk1(Error::malformed_document, evk1(at));
                refuses_evk1(Error::resource_limit, evk1(over));
            }
        }
    }
}

TEST(ExactValuationBudgets, OuterCeilingsAtAndOverTheLimit) {
    const auto padded = [](std::string_view doc, std::size_t size) {
        return std::string(doc) + std::string(size - doc.size(), '\0');
    };
    refuses_erv1(Error::unsupported_format, std::string(vec::erv1_identity), std::string(256, 'u'));
    refuses_erv1(Error::malformed_document, padded(vec::erv1_identity, 65536));
    refuses_erv1(Error::resource_limit, padded(vec::erv1_identity, 65537));
    refuses_evk1(Error::unsupported_format,
                 evk1(std::string(vec::evk1_identity), {}, std::string(256, 'u')));
    refuses_evk1(Error::malformed_document, evk1(padded(vec::evk1_identity, 65536)));
    refuses_evk1(Error::resource_limit, evk1(padded(vec::evk1_identity, 65537)));
    const std::string key(vec::evk1_e1);
    refuses_evk1(Error::malformed_document, evk1(key, padded(vec::rsv1_s, 32768)));
    refuses_evk1(Error::resource_limit, evk1(key, padded(vec::rsv1_s, 32769)));
    for (const std::size_t size : {256U, 257U}) { // T553A-5(b): supplied format_ref (SC l.270)
        SCOPED_TRACE(size);
        auto document = evk1(key, rsv1);
        document.snapshot->format_ref = std::string(size, 'u');
        refuses_evk1(size == 256 ? Error::unsupported_format : Error::resource_limit, document);
    }
}

// T553A-1: stage-1 preflight order of each borrowed field (SC §3 l.173/l.177, §4
// l.233-235, §7 l.504). At the ceiling the field passes preflight and the stage-2 fault
// decides (empty resolution_ref; money "x" for the resolution row); ceiling + 1 is
// resource_limit. FactoryAdmitsEveryFieldAtItsCeiling pins admission (T553A-10).
TEST(ExactValuationBudgets, FactoryChargesEveryBorrowedField) {
    struct Field {
        const char *name;
        std::size_t limit;
        Error at_limit;
        void (*set)(Input &, std::string);
    };
    const Field fields[] = {
        {"resolution", 256, Error::invalid_money,
         [](Input &v, std::string s) {
             v.resolution_ref = std::move(s);
             v.original_money.original_decimal = "x";
         }},
        {"money", 512, Error::invalid_reference,
         [](Input &v, std::string s) { v.original_money.original_decimal = std::move(s); }},
        {"currency", 64, Error::invalid_reference,
         [](Input &v, std::string s) { v.original_money.currency = std::move(s); }},
        {"comparison", 64, Error::invalid_reference,
         [](Input &v, std::string s) { v.comparison_currency = std::move(s); }},
        {"from", 64, Error::invalid_reference,
         [](Input &v, std::string s) { manual_of(v).entered_from_currency = std::move(s); }},
        {"to", 64, Error::invalid_reference,
         [](Input &v, std::string s) { manual_of(v).entered_to_currency = std::move(s); }},
        {"decimal", 512, Error::invalid_reference,
         [](Input &v, std::string s) { manual_of(v).original_decimal = std::move(s); }},
        {"decision", 256, Error::invalid_reference,
         [](Input &v, std::string s) { manual_of(v).decision_ref = std::move(s); }},
        {"actor", 256, Error::invalid_reference,
         [](Input &v, std::string s) { manual_of(v).actor_ref = std::move(s); }},
        {"reason", 4096, Error::invalid_reference,
         [](Input &v, std::string s) { manual_of(v).reason = std::move(s); }},
    };
    for (const auto &f : fields) {
        for (const std::size_t size : {f.limit, f.limit + 1}) {
            SCOPED_TRACE(std::string(f.name) + " " + std::to_string(size));
            auto in = manual();
            in.resolution_ref.clear();
            f.set(in, std::string(size, '1'));
            refuses_make(size == f.limit ? f.at_limit : Error::resource_limit, in);
        }
    }
}

// T553A-10: one valid manual input with all ten fields AT their ceilings is admitted
// (SC §4 l.233-235, §3 l.177). "1e"/"2e" + 510 zeros spell 1 and 2 in 512 bytes: the
// parser (SC l.175) limits exponent magnitude, not leading exponent zeros.
TEST(ExactValuationBudgets, FactoryAdmitsEveryFieldAtItsCeiling) {
    const std::string u(64, 'U'), v(64, 'V'), r(256, 'r'), d(256, 'd'), a(256, 'a');
    const std::string x(4096, 'x'), money = "1e" + std::string(510, '0');
    const std::string rate = "2e" + std::string(510, '0');
    const auto value = make_exact_retained_valuation(
        Input{r, {money, u}, v, "2", "1", ManualValuationBasis{u, v, rate, d, a, x, {}}});
    EXPECT_EQ(value.data().original_money.original_decimal, money);
    EXPECT_EQ(std::get<ManualValuationBasis>(value.data().basis).reason, x);
    const auto encoded = encode_exact_retained_valuation(value); // 6200 bytes
    EXPECT_EQ(encoded.document, erv1_doc(r, money, u, v, "2", "1",
                                         byte(2) + field(u) + field(v) + field(rate) + field(d) +
                                             field(a) + field(x) + byte(0)));
    EXPECT_TRUE(decode_exact_retained_valuation(encoded) == value);
    EXPECT_TRUE(subathon::server::decode_retained_exact_valuation(
                    subathon::server::encode_retained_exact_valuation(value)) == value);
}

// 24 KiB factory site, RSV1 reason shape: raw B = 55 + 5*4096 + L, parsed B = raw + 12.
Input reason_input(std::size_t last, std::string first = "1") {
    EffectiveRateSnapshotInput s{"S", {}, {}, {}, {}, {}, {{{{"A", "1", "1"}, {"B", "1", "1"}}}}};
    for (const char key : std::string_view("abcdef")) {
        const std::string ref(1, key);
        s.overrides.push_back({ref,
                               RateOverrideKind::temporary,
                               "A",
                               "B",
                               key == 'a' ? first : "1",
                               "d",
                               {},
                               std::string(key == 'f' ? last : 4096, 'x'),
                               {}});
        s.constraints.push_back(ManualRateConstraint{ref});
    }
    return {"r", {"1", "A"}, "B", "1", "1", SnapshotValuationInput{std::move(s)}};
}

TEST(ExactValuationBudgets, FactorySnapshotModelCeiling) {
    const auto fitting = make_exact_retained_valuation(reason_input(4029)); // parsed 24576
    EXPECT_EQ(std::get<SnapshotValuationBasis>(fitting.data().basis)
                  .snapshot.data()
                  .overrides.back()
                  .reason,
              std::string(4029, 'x'));
    refuses_make(Error::resource_limit, reason_input(4030));      // parsed 24577
    refuses_make(Error::invalid_rate, reason_input(4041, "0"));   // raw 24576 admitted
    refuses_make(Error::resource_limit, reason_input(4042, "0")); // raw 24577
    auto raw_first = reason_input(4042); // T553A-3: raw B 24577 is stage 1 (SC l.504, l.267)
    raw_first.resolution_ref.clear();    // so it beats the stage-2 reference fault
    refuses_make(Error::resource_limit, raw_first);
}

// 32 KiB encode site, RSV1 framed shape: request 4 encodes to 32768 bytes, 5 to 32769.
Input framed_input(std::size_t request_bytes, std::size_t quotes = 2177) {
    const std::string request(request_bytes, 'r');
    FetchedRateObservationInput source{{"o", "p", "c", request, "e", {}, {}, {}, {}},
                                       {{"A", "B", "1"}}};
    for (unsigned key = 0; source.quotes.size() < quotes; ++key) {
        const auto from = byte(static_cast<unsigned char>(key >> 8));
        const auto to = byte(static_cast<unsigned char>(key & 0xff));
        if (from == "A" && to == "B")
            continue;
        source.quotes.push_back({from, to, "1"});
    }
    EffectiveRateSnapshotInput s{"S",
                                 {},
                                 {},
                                 {std::move(source)},
                                 {},
                                 {FetchedRateConstraint{"o", 1}},
                                 {{{{"A", "1", "1"}, {"B", "1", "1"}}}}};
    return {"r", {"1", "A"}, "B", "1", "1", SnapshotValuationInput{std::move(s)}};
}

TEST(ExactValuationBudgets, EncodeSnapshotDocumentCeiling) {
    const auto fitting = make_exact_retained_valuation(framed_input(4));
    const auto encoded = encode_exact_retained_valuation(fitting);
    EXPECT_EQ(encoded.document.size(), 32807U); // 4 + 6*5 + 1 + 4 + 32768
    EXPECT_TRUE(decode_exact_retained_valuation(encoded) == fitting);
    const auto retained = subathon::server::encode_retained_exact_valuation(fitting);
    ASSERT_TRUE(retained.snapshot);
    EXPECT_EQ(retained.snapshot->document.size(), 32768U);
    const auto oversized = make_exact_retained_valuation(framed_input(5)); // model still fits
    refuses(Error::resource_limit, [&] { return encode_exact_retained_valuation(oversized); });
    refuses(Error::resource_limit,
            [&] { return subathon::server::encode_retained_exact_valuation(oversized); });
}

// T553A-2: valuation I <= 4096 (SC §4 l.235), refused by the factory in stage 1. I
// counts vector lengths only (rate-snapshots-api-v1 l.306-312; Exact adds none):
// 1 observation + Q quotes + 1 constraint + 1 component + 2 members = Q + 5. Raw B is
// about 3 bytes per quote, well under 24576, and the 32 KiB encode limit is not used.
TEST(ExactValuationBudgets, FactoryValuationItemCeiling) {
    const auto fitting = make_exact_retained_valuation(framed_input(1, 4091)); // I = 4096
    const auto &model = std::get<SnapshotValuationBasis>(fitting.data().basis).snapshot.data();
    EXPECT_EQ(model.sources.at(0).data().quotes.size(), 4091U);
    refuses_make(Error::resource_limit, framed_input(1, 4092)); // I = 4097
    auto items_first = framed_input(1, 4092); // T553A-11: I is stage 1 (SC l.504), so
    items_first.resolution_ref.clear();       // it beats the stage-2 reference fault
    refuses_make(Error::resource_limit, items_first);
}

// ---- Comparison leaf table (SC §2 operator==) ----------------------------------
struct Leaf {
    const char *name;
    void (*mutate)(Input &);
};
void expect_leaf_mismatches(const Input &base, std::initializer_list<Leaf> leaves) {
    const auto a = make_exact_retained_valuation(base);
    const auto b = make_exact_retained_valuation(base);
    EXPECT_TRUE(a == b);
    for (const auto &leaf : leaves) {
        SCOPED_TRACE(leaf.name);
        auto changed = base;
        leaf.mutate(changed);
        const auto c = make_exact_retained_valuation(changed);
        EXPECT_FALSE(a == c);
        EXPECT_FALSE(c == a);
    }
}
RateObservationContext &ctx(Input &v) { return snap(v).sources[0].context; }
ManualRateOverrideInput &ovr(Input &v) { return snap(v).overrides[0]; }

TEST(ExactValuationEquality, EverySnapshotValuationLeafIsCompared) {
    expect_leaf_mismatches(
        rich_value(),
        {
            {"resolution_ref", [](Input &v) { v.resolution_ref = "q"; }},
            {"money.original_decimal", [](Input &v) { v.original_money.original_decimal = "1.2"; }},
            {"money.currency", [](Input &v) { v.original_money.currency = "XYZ"; }},
            {"comparison_currency", [](Input &v) { v.comparison_currency = "EUQ"; }},
            {"snapshot_ref", [](Input &v) { snap(v).snapshot_ref = "T"; }},
            {"parent absent", [](Input &v) { snap(v).parent_snapshot_ref.reset(); }},
            {"parent value", [](Input &v) { snap(v).parent_snapshot_ref = "Q"; }},
            {"constructed absent", [](Input &v) { snap(v).constructed_at_utc_ms.reset(); }},
            {"constructed value", [](Input &v) { snap(v).constructed_at_utc_ms = 1; }},
            {"provider_ref", [](Input &v) { ctx(v).provider_ref = "q"; }},
            {"configuration_ref", [](Input &v) { ctx(v).configuration_ref = "q"; }},
            {"request_ref", [](Input &v) { ctx(v).request_ref = "q"; }},
            {"source_evidence_ref", [](Input &v) { ctx(v).source_evidence_ref = "q"; }},
            {"provider_snapshot absent", [](Input &v) { ctx(v).provider_snapshot_ref.reset(); }},
            {"provider_snapshot value", [](Input &v) { ctx(v).provider_snapshot_ref = "pt"; }},
            {"fetched absent", [](Input &v) { ctx(v).fetched_at_utc_ms.reset(); }},
            {"fetched value", [](Input &v) { ctx(v).fetched_at_utc_ms = 1; }},
            {"source text absent", [](Input &v) { ctx(v).source_rate_time.original_text.reset(); }},
            {"source text value", [](Input &v) { ctx(v).source_rate_time.original_text = "u"; }},
            {"source utc present", [](Input &v) { ctx(v).source_rate_time.utc_ms = 0; }},
            {"publication text absent",
             [](Input &v) { ctx(v).publication_time.original_text.reset(); }},
            {"publication text value",
             [](Input &v) { ctx(v).publication_time.original_text = "u"; }},
            {"publication utc present", [](Input &v) { ctx(v).publication_time.utc_ms = 0; }},
            {"quote spelling",
             [](Input &v) { snap(v).sources[0].quotes[0].original_decimal = "1.2"; }},
            {"override kind", [](Input &v) { ovr(v).kind = RateOverrideKind::pinned; }},
            {"override spelling", [](Input &v) { ovr(v).original_decimal = "1.0"; }},
            {"override decision", [](Input &v) { ovr(v).decision_ref = "q"; }},
            {"override actor absent", [](Input &v) { ovr(v).actor_ref.reset(); }},
            {"override actor value", [](Input &v) { ovr(v).actor_ref = "q"; }},
            {"override reason", [](Input &v) { ovr(v).reason = "q"; }},
            {"override recorded absent", [](Input &v) { ovr(v).recorded_at_utc_ms.reset(); }},
            {"override recorded value", [](Input &v) { ovr(v).recorded_at_utc_ms = 1; }},
            // Coupled leaves: an identity referenced elsewhere changes with its reference.
            {"observation_ref + constraints",
             [](Input &v) {
                 ctx(v).observation_ref = "q";
                 std::get<FetchedRateConstraint>(snap(v).constraints[0]).observation_ref = "q";
                 std::get<FetchedRateConstraint>(snap(v).constraints[1]).observation_ref = "q";
             }},
            {"override_ref + constraint",
             [](Input &v) {
                 ovr(v).override_ref = "n";
                 std::get<ManualRateConstraint>(snap(v).constraints[2]).override_ref = "n";
             }},
            {"unselected XYZ weight + quote",
             [](Input &v) {
                 snap(v).sources[0].quotes[1].original_decimal = "1.25";
                 snap(v).components[0].members[3] = {"XYZ", "5", "4"};
             }},
        });
}

TEST(ExactValuationEquality, EveryManualAndIdentityLeafIsCompared) {
    expect_leaf_mismatches(
        manual(), {
                      {"entered decimal", [](Input &v) { manual_of(v).original_decimal = "2.0"; }},
                      {"decision_ref", [](Input &v) { manual_of(v).decision_ref = "q"; }},
                      {"actor_ref", [](Input &v) { manual_of(v).actor_ref = "q"; }},
                      {"reason", [](Input &v) { manual_of(v).reason = "q"; }},
                      {"recorded present", [](Input &v) { manual_of(v).recorded_at_utc_ms = 0; }},
                      {"entered direction + spelling",
                       [](Input &v) {
                           manual_of(v).entered_from_currency = "V";
                           manual_of(v).entered_to_currency = "U";
                           manual_of(v).original_decimal = "0.5";
                       }},
                  });
    expect_leaf_mismatches(
        identity(), {
                        {"identity resolution_ref", [](Input &v) { v.resolution_ref = "q"; }},
                        {"identity money spelling",
                         [](Input &v) { v.original_money.original_decimal = "1.0"; }},
                        {"identity currencies",
                         [](Input &v) { v.original_money.currency = v.comparison_currency = "W"; }},
                    });
    auto recorded = manual(0);
    const auto zero = make_exact_retained_valuation(recorded);
    manual_of(recorded).recorded_at_utc_ms = 1;
    EXPECT_FALSE(zero == make_exact_retained_valuation(recorded)); // recorded value leaf
}

// T553A-7: leaves that DO change alone. Wide base = rich() plus both UTC values known
// (0), quotes 3 EUR->GBP and 4 EUQ->XYZ that no constraint uses, observation oo whose
// (oo,3) backs USD again and whose (oo,4)/(oo,5) back new anchor EUP 1/1 and EUQ, so
// override m is a redundant rate-1 edge, and a singleton component ZZZ 1/1
// (rate-snapshots-api-v1 l.119-120, l.218-222, l.402-406, l.465).
EffectiveRateSnapshotInput wide() {
    auto s = rich();
    auto &context = s.sources[0].context;
    context.source_rate_time.utc_ms = context.publication_time.utc_ms = 0;
    s.sources[0].quotes.push_back({"EUR", "GBP", "0.90"});
    s.sources[0].quotes.push_back({"EUQ", "XYZ", "1.20"});
    s.sources.push_back({{"oo", "p", "c", "r", "e", {}, {}, {}, {}},
                         {{"EUR", "GBP", "0.90"},
                          {"EUR", "XYZ", "1.20"},
                          {"EUR", "USD", "1.20"},
                          {"EUR", "EUP", "1"},
                          {"EUR", "EUQ", "1"}}});
    s.constraints.insert(s.constraints.begin() + 2,
                         {FetchedRateConstraint{"oo", 3}, FetchedRateConstraint{"oo", 4},
                          FetchedRateConstraint{"oo", 5}});
    s.components[0].members.insert(s.components[0].members.begin(), {"EUP", "1", "1"});
    s.components.push_back({{{"ZZZ", "1", "1"}}});
    return s;
}
FetchedRateConstraint &fetched(Input &v) {
    return std::get<FetchedRateConstraint>(snap(v).constraints[1]);
}

TEST(ExactValuationEquality, LeavesThatChangeAloneAreCompared) {
    expect_leaf_mismatches(
        {"r", {"1.20", "USD"}, "EUR", "5", "6", SnapshotValuationInput{wide()}},
        {
            {"source utc value", [](Input &v) { ctx(v).source_rate_time.utc_ms = 1; }},
            {"publication utc value", [](Input &v) { ctx(v).publication_time.utc_ms = 1; }},
            {"unused quote from",
             [](Input &v) { snap(v).sources[0].quotes[2].from_currency = "CHF"; }},
            {"unused quote to", [](Input &v) { snap(v).sources[0].quotes[2].to_currency = "CHF"; }},
            {"override direction",
             [](Input &v) { std::swap(ovr(v).from_currency, ovr(v).to_currency); }},
            {"override from", [](Input &v) { ovr(v).from_currency = "EUP"; }},
            {"override to", [](Input &v) { ovr(v).to_currency = "EUP"; }},
            {"constraint ordinal (o,2)->(o,4)", [](Input &v) { fetched(v).quote_ordinal = 4; }},
            {"constraint observation (o,2)->(oo,2)",
             [](Input &v) { fetched(v).observation_ref = "oo"; }},
            {"singleton member currency",
             [](Input &v) { snap(v).components[1].members[0].currency = "ZZQ"; }},
        });
    // Manual at N/D 1/1: the entered direction alone (SC l.181-183; 1 is its own inverse).
    expect_leaf_mismatches(
        {"r", {"1", "U"}, "V", "1", "1", ManualValuationBasis{"U", "V", "1", "d", "a", "x", {}}},
        {{"entered direction", [](Input &v) {
              std::swap(manual_of(v).entered_from_currency, manual_of(v).entered_to_currency);
          }}});
    // The basis alternative alone: E1's snapshot vs a manual EUR->USD 1.20 (inverse 5/6).
    const auto snapshot = make_exact_retained_valuation(e1());
    const auto entered = make_exact_retained_valuation(edit(e1(), [](Input &v) {
        v.basis = ManualValuationBasis{"EUR", "USD", "1.20", "d", "a", "x", {}};
    }));
    EXPECT_FALSE(snapshot == entered);
    EXPECT_FALSE(entered == snapshot);
}

// ---- E20 legacy adapter -----------------------------------------------------------
TEST(ExactValuation, E20LegacyAdapterInterpretsOnlyPositiveDecimalsAndMutatesNothing) {
    HistoricalValuation legacy{"r", {"1.20", "USD"}, "EUR", "1.2000", "1.20", "S", {}, {}, {}, {}};
    const auto before = legacy;
    EXPECT_EQ(interpret_legacy_effective_rate(legacy), Exact(6, 5));
    EXPECT_EQ(legacy, before);
    for (const char *spelling : {"unparsed", "0", "-1.2"}) {
        SCOPED_TRACE(spelling);
        legacy.effective_rate_decimal = spelling;
        const auto kept = legacy;
        refuses(Error::unusable_legacy_valuation,
                [&] { return interpret_legacy_effective_rate(legacy); });
        EXPECT_EQ(legacy, kept);
    }
    legacy.effective_rate_decimal = "1" + std::string(255, '0'); // 256 digits, admitted
    const Int power = boost::multiprecision::pow(Int{10}, 255);
    EXPECT_EQ(interpret_legacy_effective_rate(legacy), Exact{power});
}

// ---- r8 (553.13): O(I64) and basis-tag framing, fix-r8/grammar-tables.md ----------
// Manual value through both codecs, encode and decode asserted separately as in E4.
void manual_codecs(const Input &in, const std::string &full, const std::string &key) {
    const auto &entered = std::get<ManualValuationBasis>(in.basis);
    const auto value = make_exact_retained_valuation(in);
    EXPECT_EQ(encode_exact_retained_valuation(value).document, full);
    const auto decoded = decode_exact_retained_valuation(erv1(full));
    EXPECT_TRUE(decoded == value);
    EXPECT_EQ(std::get<ManualValuationBasis>(decoded.data().basis).reason, entered.reason);
    EXPECT_EQ(std::get<ManualValuationBasis>(decoded.data().basis).recorded_at_utc_ms,
              entered.recorded_at_utc_ms);
    const auto retained = subathon::server::encode_retained_exact_valuation(value);
    EXPECT_EQ(retained.value.format_ref, vec::evk1_format);
    EXPECT_EQ(retained.value.document, key);
    EXPECT_FALSE(retained.snapshot);
    const auto hydrated = subathon::server::decode_retained_exact_valuation(evk1(key));
    EXPECT_TRUE(hydrated == value);
    const auto &basis = std::get<ManualValuationBasis>(hydrated.data().basis);
    EXPECT_EQ(basis.decision_ref, "d");
    EXPECT_EQ(basis.actor_ref, "a");
    EXPECT_EQ(basis.reason, entered.reason);
    EXPECT_EQ(basis.recorded_at_utc_ms, entered.recorded_at_utc_ms);
}

// Accept cells 01+8 (Tables 1-2). Pk sets bit p iff bit k of p is 0; ~Pk is its
// complement. Each of the 64 bit positions gets its own 12-row signature and every
// two positions differ both ways (V553T-6). Then 2^31, 127 and 128 (V553T-7).
// Values and big-endian I64 bytes (SC l.303-304) are hand-derived in fix-r8/README.md.
struct PresentRow {
    std::int64_t at;
    std::string_view payload;
};
constexpr PresentRow present_rows[] = {
    {6148914691236517205, vec::bytes("\x55\x55\x55\x55\x55\x55\x55\x55")},  // P0
    {-6148914691236517206, vec::bytes("\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa")}, // ~P0
    {3689348814741910323, vec::bytes("\x33\x33\x33\x33\x33\x33\x33\x33")},  // P1
    {-3689348814741910324, vec::bytes("\xcc\xcc\xcc\xcc\xcc\xcc\xcc\xcc")}, // ~P1
    {1085102592571150095, vec::bytes("\x0f\x0f\x0f\x0f\x0f\x0f\x0f\x0f")},  // P2
    {-1085102592571150096, vec::bytes("\xf0\xf0\xf0\xf0\xf0\xf0\xf0\xf0")}, // ~P2
    {71777214294589695, vec::bytes("\x00\xff\x00\xff\x00\xff\x00\xff")},    // P3
    {-71777214294589696, vec::bytes("\xff\x00\xff\x00\xff\x00\xff\x00")},   // ~P3
    {281470681808895, vec::bytes("\x00\x00\xff\xff\x00\x00\xff\xff")},      // P4
    {-281470681808896, vec::bytes("\xff\xff\x00\x00\xff\xff\x00\x00")},     // ~P4
    {4294967295, vec::bytes("\x00\x00\x00\x00\xff\xff\xff\xff")},           // P5
    {-4294967296, vec::bytes("\xff\xff\xff\xff\x00\x00\x00\x00")},          // ~P5
    {2147483648, vec::bytes("\x00\x00\x00\x00\x80\x00\x00\x00")},           // 2^31
    {127, vec::bytes("\x00\x00\x00\x00\x00\x00\x00\x7f")},                  // 127
    {128, vec::bytes("\x00\x00\x00\x00\x00\x00\x00\x80")}};                 // 128

TEST(ExactValuationFraming, PresentI64BitSignaturesAndWidthsInBothFormats) {
    for (const auto &row : present_rows) {
        SCOPED_TRACE(row.at);
        const auto tail = "\x01" + std::string(row.payload);
        manual_codecs(manual(row.at), std::string(vec::erv1_manual_head) + tail,
                      std::string(vec::evk1_manual_head) + tail);
    }
}

// V553T-8: reason "xy" moves the present field one byte (presence 66, payload 67-74).
TEST(ExactValuationFraming, LongReasonMovesThePresentFieldInBothFormats) {
    const auto tail = std::string(vec::bytes("\x01\x01\x02\x03\x04\x05\x06\x07\x08"));
    manual_codecs(edit(manual(distinct_utc), [](Input &v) { manual_of(v).reason = "xy"; }),
                  std::string(vec::erv1_manual_xy_head) + tail,
                  std::string(vec::evk1_manual_xy_head) + tail);
}

// Refuse cells of Tables 1-2 at both read positions (V553T-8 to -11).
TEST(ExactValuationFraming, ManualPresenceRefusalsAtBothReadPositions) {
    const std::pair<std::string_view, std::string_view> heads[] = {
        {vec::erv1_manual_head, vec::evk1_manual_head},
        {vec::erv1_manual_xy_head, vec::evk1_manual_xy_head}};
    for (const auto &[full, key] : heads) {
        for (const auto suffix : vec::presence_refusals) {
            SCOPED_TRACE(testing::Message()
                         << full.size() << " + " << testing::PrintToString(std::string(suffix)));
            refuses_erv1(Error::malformed_document, std::string(full) + std::string(suffix));
            refuses_evk1(Error::malformed_document, evk1(std::string(key) + std::string(suffix)));
        }
    }
}

// Refuse cells of Tables 3-4 on the identity fields.
TEST(ExactValuationFraming, BasisTagRefusalsInBothFormats) {
    for (const auto suffix : vec::basis_refusals) {
        SCOPED_TRACE(testing::PrintToString(std::string(suffix)));
        refuses_erv1(Error::malformed_document,
                     std::string(vec::erv1_identity_head) + std::string(suffix));
        refuses_evk1(Error::malformed_document,
                     evk1(std::string(vec::evk1_identity_head) + std::string(suffix)));
    }
}

// ---- r9 (553.14): fix-r9 grammar v2 Table D. -1, -128 (R553T8-4) and six popcount rows (r10).
// R553T9-2: bit p (p < 63) of Pj is bit j of popcount(p), j = 0..2; rows Pj and ~Pj = -(Pj + 1).
constexpr PresentRow present_rows_v2[] = {
    {-1, vec::bytes("\xff\xff\xff\xff\xff\xff\xff\xff")},
    {-128, vec::bytes("\xff\xff\xff\xff\xff\xff\xff\x80")},
    {0x6996966996696996, vec::bytes("\x69\x96\x96\x69\x96\x69\x69\x96")},
    {-0x6996966996696997, vec::bytes("\x96\x69\x69\x96\x69\x96\x96\x69")},
    {0x0117177e177e7ee8, vec::bytes("\x01\x17\x17\x7e\x17\x7e\x7e\xe8")},
    {-0x0117177e177e7ee9, vec::bytes("\xfe\xe8\xe8\x81\xe8\x81\x81\x17")},
    {0x7ee8e880e8808000, vec::bytes("\x7e\xe8\xe8\x80\xe8\x80\x80\x00")},
    {-0x7ee8e880e8808001, vec::bytes("\x81\x17\x17\x7f\x17\x7f\x7f\xff")}};

TEST(ExactValuationFraming, PresentSmallNegativeAndPopcountTimesInBothFormats) {
    for (const auto &row : present_rows_v2) {
        SCOPED_TRACE(row.at);
        const auto tail = "\x01" + std::string(row.payload);
        manual_codecs(manual(row.at), std::string(vec::erv1_manual_head) + tail,
                      std::string(vec::evk1_manual_head) + tail);
    }
}

// R553T8-3 (offset-sweep.md): rows A and B move every one of the twelve prefix fields.
void manual_documents(const Input &in, std::string_view full, std::string_view key) {
    const auto at = std::get<ManualValuationBasis>(in.basis).recorded_at_utc_ms;
    const auto value = make_exact_retained_valuation(in);
    EXPECT_EQ(encode_exact_retained_valuation(value).document, full);
    const auto decoded = decode_exact_retained_valuation(erv1(std::string(full)));
    EXPECT_TRUE(decoded == value);
    EXPECT_EQ(std::get<ManualValuationBasis>(decoded.data().basis).recorded_at_utc_ms, at);
    const auto retained = subathon::server::encode_retained_exact_valuation(value);
    EXPECT_EQ(retained.value.format_ref, vec::evk1_format);
    EXPECT_EQ(retained.value.document, key);
    EXPECT_FALSE(retained.snapshot);
    const auto hydrated = subathon::server::decode_retained_exact_valuation(evk1(std::string(key)));
    EXPECT_TRUE(hydrated == value);
    EXPECT_EQ(std::get<ManualValuationBasis>(hydrated.data().basis).recorded_at_utc_ms, at);
}

TEST(ExactValuationFraming, EveryPrefixLengthMovesThePresentFieldInBothFormats) {
    manual_documents({"rrrrr",
                      {"1.25000", "UUU"},
                      "VVVV",
                      "3",
                      "16",
                      ManualValuationBasis{"UUU", "VVVV", "0.1875000", "dddddd", "aaaaaaaa",
                                           "xxxxxxxxxx", 0x0102030405060708}},
                     vec::erv1_offset_a, vec::evk1_offset_a);
    manual_documents({"rrrrrr",
                      {"1.250000", "UUUU"},
                      "VVV",
                      "25",
                      "3",
                      ManualValuationBasis{"VVV", "UUUU", "0.12000000", "ddddd", "aaaaaaa",
                                           "xxxxxxxxxxx", 0x0807060504030201}},
                     vec::erv1_offset_b, vec::evk1_offset_b);
}

// R553T8-1, Tables A-B `01` complete + trailing: E1 plus one byte; EVK1 without and with S.
TEST(ExactValuationFraming, TrailingByteAfterTheSnapshotAlternative) {
    refuses_erv1(Error::malformed_document,
                 std::string(vec::erv1_e1_head) + std::string(vec::rsv1_s) + std::string(1, '\0'));
    const auto key = std::string(vec::evk1_e1) + std::string(1, '\0');
    refuses_evk1(Error::malformed_document, evk1(key));
    refuses_evk1(Error::malformed_document, evk1(key, rsv1));
}

// R553T8-2: tag 03/ff before a complete manual or snapshot body (EVK1 with S), +/- trailing.
TEST(ExactValuationFraming, UndefinedBasisTagBeforeACompleteBody) {
    // R553T9-1: identity tag 00 too; the same bodies are then trailing bytes (v3 Tables A-B).
    for (const auto tag : {vec::bytes("\x00"), vec::bytes("\x03"), vec::bytes("\xff")}) {
        for (const auto trailing : {vec::bytes(""), vec::bytes("\x00")}) {
            SCOPED_TRACE(testing::PrintToString(std::string(tag) + std::string(trailing)));
            const auto manual_tail =
                std::string(tag) + std::string(vec::e4_manual_body) + std::string(trailing);
            refuses_erv1(Error::malformed_document, std::string(vec::erv1_e4_common) + manual_tail);
            refuses_evk1(Error::malformed_document,
                         evk1(std::string(vec::evk1_e4_common) + manual_tail));
            refuses_erv1(Error::malformed_document,
                         std::string(vec::erv1_e1_common) + std::string(tag) +
                             std::string(vec::bytes("\x00\x00\x00\x88")) + rsv1 +
                             std::string(trailing));
            refuses_evk1(Error::malformed_document,
                         evk1(std::string(vec::evk1_e1_common) + std::string(tag) +
                                  std::string(vec::bytes("\x00\x00\x00\x01S")) +
                                  std::string(trailing),
                              rsv1));
        }
    }
}

// Table C: presence byte 03 absent, truncated, complete, + trailing; both read positions.
TEST(ExactValuationFraming, PresenceTagThreeInEveryBodyState) {
    for (const auto suffix : {vec::bytes("\x03"), vec::bytes("\x03\x01\x02\x03\x04"),
                              vec::bytes("\x03\x01\x02\x03\x04\x05\x06\x07\x08"),
                              vec::bytes("\x03\x01\x02\x03\x04\x05\x06\x07\x08\x09")}) {
        for (const auto &[full, key] :
             {std::pair{vec::erv1_manual_head, vec::evk1_manual_head},
              std::pair{vec::erv1_manual_xy_head, vec::evk1_manual_xy_head}}) {
            SCOPED_TRACE(testing::Message()
                         << full.size() << " + " << testing::PrintToString(std::string(suffix)));
            refuses_erv1(Error::malformed_document, std::string(full) + std::string(suffix));
            refuses_evk1(Error::malformed_document, evk1(std::string(key) + std::string(suffix)));
        }
    }
}
// ---- r11 (553.17, LL = A): fix-r11-table-v3/case-table-v3.md, sections 1-7 ----
// The decode error, or nullopt on success. The Stage 1 logic_error propagates.
template <typename Call> std::optional<Error> error_of(Call call) {
    try {
        static_cast<void>(call());
    } catch (const ExactValuationFailure &failure) {
        return failure.code();
    }
    return std::nullopt;
}
// Every input must refuse with `expected` under `decode`; reports mismatches once.
template <typename Decode>
void sweep_with(Error expected, const std::vector<std::string> &inputs, Decode decode) {
    std::vector<std::string> wrong;
    for (const auto &input : inputs)
        if (error_of([&] { return decode(input); }) != expected)
            wrong.push_back(testing::PrintToString(input));
    EXPECT_TRUE(wrong.empty()) << wrong.size() << " of " << inputs.size() << " wrong, first "
                               << (wrong.empty() ? std::string() : wrong.front());
}
// Documents decoded as ERV1, or as EVK1 (`key`) with `snapshot` supplied.
void sweep(Error expected, const std::vector<std::string> &documents, bool key,
           const std::optional<std::string> &snapshot = {}) {
    if (key)
        sweep_with(expected, documents, [&](const std::string &document) {
            return subathon::server::decode_retained_exact_valuation(evk1(document, snapshot));
        });
    else
        sweep_with(expected, documents, [](const std::string &document) {
            return decode_exact_retained_valuation(erv1(document));
        });
}
// One fitting EVK1 key with each RSV1 document supplied (an empty one is still engaged).
void sweep_supplies(Error expected, const std::string &key,
                    const std::vector<std::string> &supplies) {
    sweep_with(expected, supplies, [&](const std::string &supply) {
        return subathon::server::decode_retained_exact_valuation(evk1(key, supply));
    });
}
// Every proper prefix of each document, and each document + 1 / + 2 zero bytes.
std::vector<std::string> prefixes_and_tails(const std::vector<std::string> &documents) {
    std::vector<std::string> out;
    for (const auto &document : documents) {
        for (std::size_t n = 0; n < document.size(); ++n)
            out.push_back(document.substr(0, n));
        out.push_back(document + std::string(1, '\0'));
        out.push_back(document + std::string(2, '\0'));
    }
    return out;
}
// Each document with one magic byte (positions 0-3) replaced by every other value.
std::vector<std::string> magic_swaps(const std::vector<std::string> &documents) {
    std::vector<std::string> out;
    for (const auto &document : documents)
        for (std::size_t at = 0; at < 4; ++at)
            for (int value = 0; value < 256; ++value)
                if (static_cast<char>(value) != document[at]) {
                    auto swapped = document;
                    swapped[at] = static_cast<char>(value);
                    out.push_back(swapped);
                }
    return out;
}
Input offset_row(bool b) { // offset rows A and B (t:1051) with time absent
    return b ? Input{"rrrrrr",
                     {"1.250000", "UUUU"},
                     "VVV",
                     "25",
                     "3",
                     ManualValuationBasis{"VVV", "UUUU", "0.12000000", "ddddd", "aaaaaaa", "xxxxxxxxxxx", {}}}
             : Input{
                   "rrrrr",
                   {"1.25000", "UUU"},
                   "VVVV",
                   "3",
                   "16",
                   ManualValuationBasis{"UUU", "VVVV", "0.1875000", "dddddd", "aaaaaaaa", "xxxxxxxxxx", {}}};
}
struct Moved { // a manual value and its two documents up to the presence byte
    Input base;
    std::string full, key;
};
const std::string r256(256, 'x');
std::vector<Moved> moved_heads() { // presence at 65, 66, 115, 117 and 320 (section 5)
    return {{manual(), std::string(vec::erv1_manual_head), std::string(vec::evk1_manual_head)},
            {edit(manual(), [](Input &v) { manual_of(v).reason = "xy"; }),
             std::string(vec::erv1_manual_xy_head), std::string(vec::evk1_manual_xy_head)},
            {offset_row(false), std::string(vec::erv1_offset_a).substr(0, 115),
             std::string(vec::evk1_offset_a).substr(0, 115)},
            {offset_row(true), std::string(vec::erv1_offset_b).substr(0, 117),
             std::string(vec::evk1_offset_b).substr(0, 117)},
            {edit(manual(), [](Input &v) { manual_of(v).reason = r256; }),
             std::string(vec::erv1_r256_head) + r256, std::string(vec::evk1_r256_head) + r256}};
}
// Section 5a: 2 (bit 1 only), 32768 and 65535 (V553T-15) join the r8-r10 rows.
constexpr PresentRow present_rows_v3[] = {{2, vec::bytes("\x00\x00\x00\x00\x00\x00\x00\x02")},
                                          {32768, vec::bytes("\x00\x00\x00\x00\x00\x00\x80\x00")},
                                          {65535, vec::bytes("\x00\x00\x00\x00\x00\x00\xff\xff")}};
// Section 7: the RSV1 document, ERV1 document and EVK1 key whose snapshot_ref is SKEY.
const std::string rsv1_skey = std::string(vec::rsv1_skey_head) + rsv1.substr(9); // 139 bytes
const std::string erv1_skey =
    std::string(vec::erv1_e1_common) + std::string(vec::bytes("\x01\x00\x00\x00\x8b")) + rsv1_skey;
const std::string evk1_skey =
    std::string(vec::evk1_e1_common) + std::string(vec::bytes("\x01\x00\x00\x00\x04")) + "SKEY";
const std::string evk1_s(vec::evk1_e1); // K_S
// Section 2b/2c/6b: RSV1 bytes p inside a resized E1 ERV1 frame, E1 common + 01 + B(p).
std::string rsv1_frame(const std::string &p) {
    return std::string(vec::erv1_e1_common) + "\x01" + u32(static_cast<std::uint32_t>(p.size())) +
           p;
}

TEST(ExactValuationFraming, EveryPresenceOffsetTakesEveryTimeRowInBothFormats) {
    std::vector<PresentRow> rows(std::begin(present_rows), std::end(present_rows));
    rows.insert(rows.end(), std::begin(present_rows_v2), std::end(present_rows_v2));
    rows.insert(rows.end(), std::begin(present_rows_v3), std::end(present_rows_v3));
    for (const auto &head : moved_heads()) {
        SCOPED_TRACE(head.full.size());
        manual_documents(head.base, head.full + std::string(1, '\0'),
                         head.key + std::string(1, '\0'));
        for (const auto &row : rows) {
            SCOPED_TRACE(row.at);
            const auto tail = "\x01" + std::string(row.payload);
            manual_documents(
                edit(head.base, [&](Input &v) { manual_of(v).recorded_at_utc_ms = row.at; }),
                head.full + tail, head.key + tail);
        }
    }
}

// Section 5b: r8 presence refusals, tags 03..fe + 0..9 bytes, and 00 / 01 + I64 followed by
// one or two zero bytes (V553T-20), at every offset.
TEST(ExactValuationFraming, EveryPresenceTagAndLengthAtEveryOffsetInBothFormats) {
    const std::string fill(vec::bytes("\x01\x02\x03\x04\x05\x06\x07\x08\x09"));
    for (const auto &head : moved_heads()) {
        std::vector<std::string> full, key;
        const auto add = [&](const std::string &suffix) {
            full.push_back(head.full + suffix);
            key.push_back(head.key + suffix);
        };
        for (const auto suffix : vec::presence_refusals)
            add(std::string(suffix));
        for (int tag = 3; tag < 255; ++tag)
            for (std::size_t n = 0; n <= fill.size(); ++n)
                add(std::string(1, static_cast<char>(tag)) + fill.substr(0, n));
        for (const std::size_t zeros : {1U, 2U}) {
            add(std::string(1 + zeros, '\0'));
            add("\x01" + fill.substr(0, 8) + std::string(zeros, '\0'));
        }
        sweep(Error::malformed_document, full, false);
        sweep(Error::malformed_document, key, true);
    }
}

// Section 1a: tags 00 and 03..ff before every body, and 01/02 before the other alternative
// (V553T-12, W.fb01fit/W.fb02fit), each + 0, 1 and 2 bytes; EVK1 with and without the
// matching RSV1 (V553T-25).
TEST(ExactValuationFraming, EveryBasisTagBeforeEveryBodyInBothFormats) {
    const std::string manual_body(vec::e4_manual_body);
    const std::string e4_full(vec::erv1_e4_common), e4_key(vec::evk1_e4_common);
    const std::string e1_full(vec::erv1_e1_common), e1_key(vec::evk1_e1_common);
    struct Snapshot { // ERV1 B(RSV1), EVK1 B(snapshot_ref) and the matching RSV1
        std::string full, key, document;
    };
    const Snapshot snapshots[] = {{std::string(vec::bytes("\x00\x00\x00\x88")) + rsv1,
                                   std::string(vec::bytes("\x00\x00\x00\x01S")), rsv1},
                                  {std::string(vec::bytes("\x00\x00\x00\x8b")) + rsv1_skey,
                                   std::string(vec::bytes("\x00\x00\x00\x04SKEY")), rsv1_skey}};
    std::vector<std::string> full, full_rl, key, key_snapshot[2];
    for (const auto trailing : {vec::bytes(""), vec::bytes("\x00"), vec::bytes("\x00\x00")}) {
        const std::string tail(trailing);
        for (int tag = 0; tag < 256; ++tag) {
            if (tag == 1 || tag == 2)
                continue;
            const std::string t(1, static_cast<char>(tag));
            if (tag >= 3) {
                full.push_back(e4_full + t + tail);
                key.push_back(e4_key + t + tail);
            }
            full.push_back(e4_full + t + manual_body + tail);
            key.push_back(e4_key + t + manual_body + tail);
            for (int s = 0; s < 2; ++s) {
                full.push_back(e1_full + t + snapshots[s].full + tail);
                key_snapshot[s].push_back(e1_key + t + snapshots[s].key + tail);
            }
        }
        full.push_back(e4_full + "\x01" + manual_body + tail);
        key.push_back(e4_key + "\x01" + manual_body + tail);
        for (int s = 0; s < 2; ++s) {
            full_rl.push_back(e1_full + "\x02" + snapshots[s].full +
                              tail); // 136/139 > 64 at B(from)
            key_snapshot[s].push_back(e1_key + "\x02" + snapshots[s].key + tail);
        }
    }
    sweep(Error::malformed_document, full, false);
    sweep(Error::resource_limit, full_rl, false);
    sweep(Error::malformed_document, key, true);
    sweep(Error::malformed_document, key, true, rsv1);
    for (int s = 0; s < 2; ++s) {
        sweep(Error::malformed_document, key_snapshot[s], true);
        sweep(Error::malformed_document, key_snapshot[s], true, snapshots[s].document);
    }
}

// Section 1b: every tag before every nonempty proper prefix of each body (V553T-17).
TEST(ExactValuationFraming, EveryBasisTagBeforeEveryBodyPrefixInBothFormats) {
    const std::string manual_body(vec::e4_manual_body);
    const std::string e4_full(vec::erv1_e4_common), e4_key(vec::evk1_e4_common);
    const std::string e1_full(vec::erv1_e1_common), e1_key(vec::evk1_e1_common);
    const std::string full_bodies[] = {std::string(vec::bytes("\x00\x00\x00\x88")) + rsv1,
                                       std::string(vec::bytes("\x00\x00\x00\x8b")) + rsv1_skey};
    const std::string key_s(vec::bytes("\x00\x00\x00\x01S")),
        key_skey(vec::bytes("\x00\x00\x00\x04SKEY"));
    std::vector<std::string> full, full_rl, key, key_s_rows, key_skey_rows;
    for (int tag = 0; tag < 256; ++tag) {
        const std::string t(1, static_cast<char>(tag));
        for (std::size_t n = 1; n < manual_body.size(); ++n) {
            full.push_back(e4_full + t + manual_body.substr(0, n));
            if (tag != 1 || n != 5)
                key.push_back(e4_key + t + manual_body.substr(0, n));
        }
        for (const auto &body : full_bodies)
            for (std::size_t n = 1; n < body.size(); ++n) // 02: B(from) declares 136 / 139 > 64
                (tag == 2 && n >= 4 ? full_rl : full).push_back(e1_full + t + body.substr(0, n));
        for (std::size_t n = 1; n < key_s.size(); ++n)
            key_s_rows.push_back(e1_key + t + key_s.substr(0, n));
        for (std::size_t n = 1; n < key_skey.size(); ++n)
            key_skey_rows.push_back(e1_key + t + key_skey.substr(0, n));
    }
    sweep(Error::malformed_document, full, false);
    sweep(Error::resource_limit, full_rl, false);
    sweep(Error::malformed_document, key, true);
    sweep(Error::malformed_document, key, true, rsv1);
    sweep(Error::malformed_document, key_s_rows, true);
    sweep(Error::malformed_document, key_s_rows, true, rsv1);
    sweep(Error::malformed_document, key_skey_rows, true);
    sweep(Error::malformed_document, key_skey_rows, true, rsv1_skey);
    // 01 + B(U) fits as snapshot_ref U under a valid E4 common (SC l.378-380, l.525-526).
    const auto ref_u = e4_key + "\x01" + manual_body.substr(0, 5);
    refuses_evk1(Error::missing_target, evk1(ref_u));
    refuses_evk1(Error::identity_conflict, evk1(ref_u, rsv1));
    refuses_evk1(Error::identity_conflict, evk1(ref_u, rsv1_skey));
}

// Section 2a: each length token that A, B and E1 move (V553T-26), at and over its ceiling
// with no body (SC l.173, l.177, l.233-234, l.515-516). Resolution at 4 is pinned above.
TEST(ExactValuationBudgets, MovedLengthTokensAtAndOverTheirCeilings) {
    struct Cut {
        std::size_t at;
        std::uint32_t limit;
    };
    const Cut a[] = {{13, 512}, {24, 64},  {31, 64},  {39, 2467}, {44, 2467}, {51, 64},
                     {58, 64},  {66, 512}, {79, 256}, {89, 256},  {101, 4096}};
    const Cut b[] = {{14, 512}, {26, 64},  {34, 64},  {41, 2467}, {47, 2467}, {53, 64},
                     {60, 64},  {68, 512}, {82, 256}, {91, 256},  {102, 4096}};
    const Cut e1_cuts[] = {{17, 64}, {24, 64}, {31, 2467}, {36, 2467}, {42, 0}}; // 0: snapshot
    const auto check = [](const std::string &document, Cut cut, bool key) {
        SCOPED_TRACE(testing::Message() << document.substr(0, 4) << " " << cut.at);
        sweep(Error::malformed_document, {document.substr(0, cut.at) + u32(cut.limit)}, key);
        sweep(Error::resource_limit, {document.substr(0, cut.at) + u32(cut.limit + 1)}, key);
    };
    for (const auto cut : a) {
        check(std::string(vec::erv1_offset_a), cut, false);
        check(std::string(vec::evk1_offset_a), cut, true);
    }
    for (const auto cut : b) {
        check(std::string(vec::erv1_offset_b), cut, false);
        check(std::string(vec::evk1_offset_b), cut, true);
    }
    for (const auto cut : e1_cuts) {
        check(std::string(vec::erv1_e1_head) + rsv1, {cut.at, cut.limit ? cut.limit : 32768U},
              false);
        check(evk1_s, {cut.at, cut.limit ? cut.limit : 256U}, true);
    }
}

// Section 2c (V553T-24; 553.19 Q2; 553.20 reading, SC l.220-226, l.235, l.267, l.270,
// l.513-521): an RSV1 count or length with no body, inside both wrappers. It is rl when
// over its RSV1 ceiling or when the running valuation I (every vector count so far) goes
// over 4096; otherwise malformed.
TEST(ExactValuationBudgets, NestedDeclarationsInsideBothWrappers) {
    struct Row {
        std::string head;
        std::uint32_t fits;
        std::vector<std::uint32_t> refused;
        bool skey;
    };
    struct Cut {
        std::size_t at; // in rsv1_s; RSV1(SKEY) is 3 bytes longer from offset 9
        std::uint32_t fits;
        std::vector<std::uint32_t> refused;
    };
    // I before: 0 up to 11, 1 up to 46, 2 up to 76, 3 up to 94, 4 at 98, 6 after 98.
    const Cut cuts[] = {{4, 256, {257}},
                        {11, 16, {17}},
                        {15, 256, {257}},
                        {20, 256, {257}},
                        {25, 256, {257}},
                        {30, 256, {257}},
                        {35, 256, {257}},
                        {46, 4095, {4096, 4097}},
                        {50, 64, {65}},
                        {57, 64, {65}},
                        {64, 512, {513}},
                        {72, 1024, {1025}},
                        {76, 4094, {4095, 4096, 4097}},
                        {81, 256, {257}},
                        {94, 4093, {4094, 32765, 32766}},
                        {98, 256, {257}},
                        {102, 64, {65}},
                        {109, 1234, {1235}},
                        {114, 1234, {1235}},
                        {119, 64, {65}},
                        {126, 1234, {1235}},
                        {131, 1234, {1235}}};
    std::vector<Row> rows;
    for (const auto &cut : cuts) {
        rows.push_back({rsv1.substr(0, cut.at), cut.fits, cut.refused, false});
        rows.push_back(
            {rsv1_skey.substr(0, cut.at + (cut.at >= 9 ? 3 : 0)), cut.fits, cut.refused, true});
    }
    // The standalone prefixes of valuation_snapshot_codec_tests.cpp:548, plus the override
    // decimal (553.19 Q2); I before: 0, 0, 1, 3, 1, 1, 1.
    const auto base = wire::base_prefix(), source = base + u32(1) + wire::context("o");
    const auto override = base + u32(0) + u32(1) + field("m") + byte(0);
    rows.push_back({base + u32(0), 1024, {1025}, false});
    rows.push_back({base + std::string(8, '\0'), 4096, {4097}, false});
    rows.push_back({source + std::string(12, '\0'), 4095, {4096, 32767, 32768}, false});
    rows.push_back(
        {base + std::string(12, '\0') + u32(2) + u32(1) + wire::member("A"), 255, {256}, false});
    rows.push_back({base + u32(1) + wire::context("o").substr(0, 27) + byte(1), 512, {513}, false});
    rows.push_back(
        {override + wire::quote("A", "B", "1") + field("d") + byte(0), 4096, {4097}, false});
    rows.push_back({override + field("A") + field("B"), 512, {513}, false});
    std::vector<std::string> frames[2], supplies[2][2]; // [refused][skey]
    for (const auto &row : rows) {
        const auto add = [&](std::uint32_t n, bool refused) {
            frames[refused].push_back(rsv1_frame(row.head + u32(n)));
            supplies[refused][row.skey].push_back(row.head + u32(n));
        };
        add(row.fits, false);
        for (const auto n : row.refused)
            add(n, true);
    }
    sweep(Error::malformed_document, frames[0], false);
    sweep(Error::resource_limit, frames[1], false);
    for (const bool skey : {false, true}) {
        sweep_supplies(Error::malformed_document, skey ? evk1_skey : evk1_s, supplies[0][skey]);
        sweep_supplies(Error::resource_limit, skey ? evk1_skey : evk1_s, supplies[1][skey]);
    }
}

// Sections 2b and 6b: every proper prefix of each RSV1 document (an empty one is an engaged
// supply, V553T-25), the document without its magic, and each wrong magic byte, inside a
// fitting ERV1 frame and supplied behind its fitting key.
TEST(ExactValuationFraming, Rsv1PrefixesAndMagicInsideBothWrappers) {
    for (const auto &[document, key] : {std::pair{rsv1, evk1_s}, std::pair{rsv1_skey, evk1_skey}}) {
        auto bad = magic_swaps({document});
        bad.push_back(document.substr(4));
        for (std::size_t n = 0; n < document.size(); ++n)
            bad.push_back(document.substr(0, n));
        std::vector<std::string> frames;
        for (const auto &p : bad)
            frames.push_back(rsv1_frame(p));
        sweep(Error::malformed_document, frames, false);
        sweep_supplies(Error::malformed_document, key, bad);
    }
}

// Section 3: K_S and K_SKEY against matching, absent and other supplies (V553T-19).
TEST(ExactValuationFraming, SnapshotKeyLookupOrderInBothKeyLengths) {
    const auto rsv1_t = "RSV1" + field("T") + byte(0) + byte(0) + std::string(16, '\0'); // t:406
    refuses_evk1(Error::missing_target, evk1(evk1_skey));
    sweep_supplies(Error::identity_conflict, evk1_s, {rsv1_skey});
    sweep_supplies(Error::identity_conflict, evk1_skey, {rsv1, rsv1_t});
    for (const auto &[key, matching] : {std::pair{evk1_s, rsv1}, std::pair{evk1_skey, rsv1_skey}}) {
        auto malformed = prefixes_and_tails({key});
        malformed.push_back(key.substr(0, 42) + u32(256)); // snapshot_ref at its ceiling, no body
        for (const auto &supply :
             {std::optional<std::string>{}, std::optional<std::string>{matching},
              std::optional<std::string>{rsv1_t}}) {
            sweep(Error::malformed_document, malformed, true, supply);
            sweep(Error::resource_limit, {key.substr(0, 42) + u32(257)}, true, supply);
        }
    }
    const std::vector<std::string> others = {std::string(vec::evk1_identity),
                                             std::string(vec::evk1_manual)};
    sweep(Error::malformed_document, prefixes_and_tails(others), true, rsv1);
}

// Section 7: a four-byte snapshot key in both formats (V553T-16).
TEST(ExactValuationFraming, FourByteSnapshotKeyInBothFormats) {
    const auto value =
        make_exact_retained_valuation(edit(e1(), [](Input &v) { snap(v).snapshot_ref = "SKEY"; }));
    EXPECT_EQ(encode_exact_retained_valuation(value).document, erv1_skey);
    EXPECT_TRUE(decode_exact_retained_valuation(erv1(erv1_skey)) == value);
    const auto retained = subathon::server::encode_retained_exact_valuation(value);
    EXPECT_EQ(retained.value.document, evk1_skey);
    ASSERT_TRUE(retained.snapshot);
    EXPECT_EQ(retained.snapshot->document, rsv1_skey);
    EXPECT_TRUE(subathon::server::decode_retained_exact_valuation(evk1(evk1_skey, rsv1_skey)) ==
                value);
}

// Section 4: every proper prefix and + 1 / + 2 bytes of every valid document (the keys
// K_S and K_SKEY with each supply are in section 3).
TEST(ExactValuationFraming, EveryPrefixAndTrailingBytesOfValidDocumentsInBothFormats) {
    const std::string none(1, '\0');
    const auto present = "\x01" + std::string(vec::bytes("\x01\x02\x03\x04\x05\x06\x07\x08"));
    const auto r256_full = std::string(vec::erv1_r256_head) + r256;
    const auto r256_key = std::string(vec::evk1_r256_head) + r256;
    const auto xy_full = std::string(vec::erv1_manual_xy_head),
               xy_key = std::string(vec::evk1_manual_xy_head);
    const std::vector<std::string> fulls = {std::string(vec::erv1_identity),
                                            std::string(vec::erv1_manual),
                                            std::string(vec::erv1_manual_utc0),
                                            xy_full + none,
                                            xy_full + present,
                                            std::string(vec::erv1_offset_a),
                                            std::string(vec::erv1_offset_b),
                                            r256_full + none,
                                            r256_full + present,
                                            std::string(vec::erv1_e1_head) + rsv1,
                                            erv1_skey};
    const std::vector<std::string> keys = {std::string(vec::evk1_identity),
                                           std::string(vec::evk1_manual),
                                           std::string(vec::evk1_manual_utc0),
                                           xy_key + none,
                                           xy_key + present,
                                           std::string(vec::evk1_offset_a),
                                           std::string(vec::evk1_offset_b),
                                           r256_key + none,
                                           r256_key + present};
    sweep(Error::malformed_document, prefixes_and_tails(fulls), false);
    sweep(Error::malformed_document, prefixes_and_tails(keys), true);
}

// Section 6a: each magic byte wrong, and the other format's magic, in both formats
// (V553T-16, V553T-21); the snapshot keys with their matching RSV1.
TEST(ExactValuationFraming, WrongMagicInEitherFormat) {
    const auto wrong = [](const std::vector<std::string> &documents, const std::string &other) {
        auto out = magic_swaps(documents);
        for (const auto &document : documents)
            out.push_back(other + document.substr(4));
        return out;
    };
    sweep(Error::malformed_document,
          wrong({std::string(vec::erv1_identity), std::string(vec::erv1_manual),
                 std::string(vec::erv1_e1_head) + rsv1, erv1_skey},
                "EVK1"),
          false);
    sweep(Error::malformed_document,
          wrong({std::string(vec::evk1_identity), std::string(vec::evk1_manual)}, "ERV1"), true);
    sweep(Error::malformed_document, wrong({evk1_s}, "ERV1"), true, rsv1);
    sweep(Error::malformed_document, wrong({evk1_skey}, "ERV1"), true, rsv1_skey);
}
// ---- r12 (553.23): fix-r12-draft/order-table-r12.md, R553T11-1..-3 ----
// The nested RSV1 bytes p must refuse with `expected` in both wrappers: a fitting E1 ERV1
// frame, and supplied behind K_S.
void refuses_nested(Error expected, const std::string &p) {
    sweep(expected, {rsv1_frame(p)}, false);
    sweep_supplies(expected, evk1_s, {p});
}
// The override m (A -> B, 1, decision d, reason r) with the given kind, actor and recorded tags.
std::string override_with(unsigned char kind, unsigned char actor, unsigned char recorded) {
    return field("m") + byte(kind) + wire::quote("A", "B", "1") + field("d") + byte(actor) +
           field("r") + byte(recorded);
}

// Table section 3 (R553T11-1, R553T11-2; 553.20 reading, SC l.220-226, l.230, l.235,
// l.520-521): an override count and member counts in the running I, and the RSV1 owned
// bytes (24576, pin valuation_snapshot_codec_tests.cpp:413), in both wrappers.
TEST(ExactValuationBudgets, OverrideMemberAndOwnedBytesInsideBothWrappers) {
    const auto base = wire::base_prefix();
    const auto p1 = base + u32(0) + u32(1) + override_with(0, 0, 0);      // V(Constraint) next
    refuses_nested(Error::malformed_document, p1 + u32(4095));            // I 4096
    refuses_nested(Error::resource_limit, p1 + u32(4096));                // I 4097
    const auto p2 = base + std::string(12, '\0');                         // V(Component) next
    refuses_nested(Error::malformed_document, p2 + u32(3840) + u32(256)); // I 4096
    refuses_nested(Error::resource_limit, p2 + u32(3841) + u32(256));     // I 4097
    const auto owned = [&](std::size_t last) { // six overrides, the last reason `last` bytes
        auto p = base + u32(0) + u32(6);
        for (const char key : std::string_view("abcdef"))
            p += wire::temporary_override(std::string(1, key), "1",
                                          std::string(key == 'f' ? last : 4096, 'x'));
        p.back() = '\x01'; // the last recorded_at present
        return p + wire::u64(0);
    };
    refuses_nested(Error::resource_limit, owned(4052));
    refuses_nested(Error::malformed_document, owned(4051));
}

// Table section 2 (R553T11-3, 553.23): first fault in byte order across the nested scan.
TEST(ExactValuationFraming, NestedFaultOrderInsideBothWrappers) {
    const auto q46 = rsv1.substr(0, 46); // V(Quote) after one observation comes next
    const auto with = [](std::string p, std::size_t at, char value) {
        p[at] = value;
        return p;
    };
    // Y1-Y4 (553.23 b; SC l.304, l.385, l.513-517): a magic, O tag, override kind or
    // constraint tag fault before a later running-I overflow is malformed.
    std::vector<std::string> earlier = {"RSVX" + q46.substr(4) + u32(4096)};
    for (const std::size_t at : {9U, 10U, 40U, 41U, 42U, 43U, 44U, 45U})
        earlier.push_back(with(q46, at, '\x02') + u32(4096));
    const auto one_override = wire::base_prefix() + u32(0) + u32(1);
    for (const auto &o : {override_with(0, 2, 0), override_with(0, 0, 2), override_with(2, 0, 0)})
        earlier.push_back(one_override + o + u32(4096));
    earlier.push_back(with(rsv1.substr(0, 94), 80, '\x02') + u32(4094));
    for (const auto &p : earlier)
        refuses_nested(Error::malformed_document, p);
    // X5 (553.23 a; SC l.270, l.310, l.350, l.513): a nested fault before a byte after the frame.
    const auto trailing = [](const std::string &p) { return rsv1_frame(p) + std::string(1, '\0'); };
    const auto over = q46 + u32(4096);
    sweep(Error::resource_limit,
          {trailing(over), trailing(rsv1.substr(0, 4) + u32(257)),
           trailing(rsv1.substr(0, 64) + u32(513))},
          false);
    sweep(Error::malformed_document, {trailing(q46 + u32(4095))}, false);
    // X4: a frame declaring 10 bytes more than present (SC l.304, l.350, l.517).
    sweep(Error::malformed_document,
          {std::string(vec::erv1_e1_common) + "\x01" +
           u32(static_cast<std::uint32_t>(over.size() + 10)) + over},
          false);
    // X6: a nested semantic fault (quote spelling 1x20) after the outer trailing byte (SC l.311,
    // l.522).
    const auto bad_rate = with(rsv1, 69, 'x');
    sweep(Error::malformed_document, {trailing(bad_rate)}, false);
    // Z2-Z4 (SC l.378-380, l.527-528): key trailing byte, key common semantics and an
    // unexpected supply come before the supply's own scan.
    sweep_supplies(Error::malformed_document, evk1_s + std::string(1, '\0'), {over, bad_rate});
    sweep_supplies(Error::invalid_reference, "EVK1" + u32(0) + evk1_s.substr(9), {over});
    sweep_supplies(Error::identity_conflict, std::string(vec::evk1_identity), {over});
    // Z5 (SC l.512, l.528-529): an unknown supply format before its body.
    auto unknown = evk1(evk1_s, over);
    unknown.snapshot->format_ref = std::string(256, 'u');
    refuses_evk1(Error::unsupported_format, unknown);
    // Z6 (SC l.311, l.378): the supply scan before its identity T != S.
    const auto t_supply = "RSV1" + field("T") + byte(0) + byte(0) + u32(1) + wire::context("o");
    sweep_supplies(Error::resource_limit, evk1_s, {t_supply + u32(4096)});
    sweep_supplies(Error::malformed_document, evk1_s, {t_supply + u32(4095)});
}

// Table section 2d (553.24): a nested semantic fault belongs to the consistency stage, after
// outer common semantics and basis shape and before the pair lookup (SC l.193-196, l.504-507).
TEST(ExactValuationFraming, NestedSemanticFaultStageInsideBothWrappers) {
    auto bad_rate = rsv1; // quote 1x20: invalid_rate (codec suite :594-598)
    bad_rate[69] = 'x';
    const auto empty_ref = "RSV1" + u32(0) + rsv1.substr(9);      // invalid_reference (codec :516)
    const auto t_rate = "RSV1" + field("T") + bad_rate.substr(9); // identity T, content 1x20
    struct Row {
        Error expected;
        std::array<std::string_view, 6> common; // resolution, money, currency, comparison, N, D
        const std::string &nested;
        bool key; // also under EVK1 (S4: ic against shape is outside 553.24)
    };
    const Row rows[] = {
        {Error::invalid_reference, {"", "1.20", "USD", "EUR", "5", "6"}, bad_rate, true}, // S1 T1
        {Error::invalid_money, {"r", "x", "USD", "EUR", "5", "6"}, empty_ref, true},      // S2 T2
        {Error::invalid_rate, {"r", "1.20", "USD", "EUR", "05", "6"}, empty_ref, true},   // S3 T3
        {Error::invalid_basis, {"r", "1.20", "USD", "USD", "5", "6"}, empty_ref, false},  // S4 (a)
        {Error::invalid_basis, {"r", "1.20", "USD", "USD", "5", "6"}, bad_rate, true}, // S4b T4 (a)
        {Error::invalid_rate, {"r", "1.20", "CHF", "EUR", "5", "6"}, bad_rate, true},  // S5 T6
        {Error::invalid_rate, {"r", "1.20", "USD", "EUR", "6", "5"}, bad_rate, true},  // S6 T7
    }; // (a): reading 553.24, shape before a nested reference/rational fault
    for (const auto &[expected, c, nested, key] : rows) {
        SCOPED_TRACE(testing::Message() << c[0] << '|' << c[1] << '|' << c[2] << '|' << c[3] << '|'
                                        << c[4] << '|' << c[5]);
        sweep(expected, {erv1_doc(c[0], c[1], c[2], c[3], c[4], c[5], byte(1) + field(nested))},
              false);
        if (key)
            sweep_supplies(
                expected,
                erv1_doc(c[0], c[1], c[2], c[3], c[4], c[5], byte(1) + field("S"), "EVK1"),
                {nested});
    }
    // T5, T8 (SC l.378-380, l.527-528; 553.24 item 3): ic before the supply's content.
    sweep_supplies(Error::identity_conflict, evk1_s, {t_rate});
    sweep_supplies(Error::identity_conflict, std::string(vec::evk1_identity), {bad_rate});
}

// unplaced-order-r12.md section 5 and 553.25/553.26 (R1-R4): one row per stage pair, each in
// both wrappers where reachable (SC l.175-186, l.193-196, l.232, l.268, l.311, l.383,
// l.504-507, l.511-512, l.526-529).
TEST(ExactValuationGates, StagePairsInsideBothWrappers) {
    const auto padded = [](std::string doc, std::size_t size) { // zero bytes appended
        doc.resize(size);
        return doc;
    };
    const auto mb = [](std::string_view from, std::string_view to, std::string_view entered,
                       std::string_view reason) { // manual body, decision d, actor a, time absent
        return byte(2) + field(from) + field(to) + field(entered) + field("d") + field("a") +
               field(reason) + byte(0);
    };
    // Raw B 55 + 5 * 4096 + 4030 = 24565 fits; parsed B 24577 does not (codec suite :385-396).
    auto parsed = wire::base_prefix() + u32(0) + u32(6);
    for (const char key : std::string_view("abcdef"))
        parsed += wire::temporary_override(std::string(1, key), "1",
                                           std::string(key == 'f' ? 4030 : 4096, 'x'));
    parsed += u32(6);
    for (const char key : std::string_view("abcdef"))
        parsed += wire::manual(std::string(1, key));
    parsed += u32(1) + wire::unit_component();
    auto parsed_t = parsed; // the same content under identity T
    parsed_t[8] = 'T';
    const auto rsv1_t = "RSV1" + field("T") + rsv1.substr(9);
    const std::string money257 = "1" + std::string(256, '0'), dec257 = money257;
    const auto over_bits = power_of_two_8192(0);
    struct Row {
        Error expected;
        std::array<std::string_view, 6> common; // resolution, money, currency, comparison, N, D
        std::string basis; // identity 00, a manual body, or the nested/supplied RSV1 (`snapshot`)
        bool snapshot;
    };
    const Row rows[] = {
        // Pairs 6-10 (SC l.175, l.507, l.526): common fields in declaration order.
        {Error::invalid_reference, {"", "x", "U", "U", "1", "1"}, byte(0), false},
        {Error::invalid_money, {"r", "x", "U", "U", "05", "1"}, byte(0), false},
        {Error::invalid_money, {"r", "1.20", "", "EUR", "05", "6"}, rsv1, true},
        {Error::resource_limit, {"r", money257, "U", "U", "05", "1"}, byte(0), false},
        {Error::invalid_reference, {"", money257, "U", "U", "1", "1"}, byte(0), false},
        {Error::invalid_reference, {"", "1", "U", "U", over_bits, "1"}, byte(0), false},
        {Error::invalid_money, {"r", "x", "U", "U", over_bits, "1"}, byte(0), false},
        // Pair 11: common before shape; pair 12: shape before consistency (SC l.505-506).
        {Error::invalid_rate, {"r", "1", "U", "V", "05", "1"}, byte(0), false},
        {Error::invalid_rate, {"r", "1", "U", "V", "05", "1"}, mb("U", "V", "2", ""), false},
        {Error::invalid_rate, {"r", "1.20", "USD", "USD", "05", "6"}, rsv1, true},
        {Error::invalid_basis, {"r", "1", "U", "V", "3", "1"}, mb("U", "V", "2", ""), false},
        {Error::invalid_basis, {"r", "1.20", "EUR", "EUR", "7", "1"}, rsv1, true},
        // Reading 553.26-R3: the entered decimal after shape, after common semantics.
        {Error::invalid_basis, {"r", "1", "U", "V", "2", "1"}, mb("U", "V", "x", ""), false},
        {Error::invalid_basis, {"r", "1", "U", "V", "2", "1"}, mb("U", "V", dec257, ""), false},
        {Error::invalid_money, {"r", "x", "U", "V", "2", "1"}, mb("U", "V", "x", "x"), false},
        // Reading 553.26-R4: an empty comparison currency is invalid_money after the money
        // currency and before N (SC l.176-177, l.500), so before shape and consistency.
        {Error::invalid_money, {"r", "1.20", "USD", "", "5", "6"}, rsv1, true},
        {Error::invalid_money, {"r", "1.20", "USD", "", "05", "6"}, rsv1, true},
        {Error::invalid_reference, {"", "1.20", "USD", "", "5", "6"}, rsv1, true},
        {Error::invalid_money, {"r", "1", "U", "", "1", "1"}, byte(0), false},
        {Error::invalid_money, {"r", "1", "U", "", "2", "1"}, mb("U", "", "2", "x"), false},
        // Pair 30 (553.24 items 1-2): the parsed size after common and shape, before lookup.
        {Error::invalid_reference, {"", "1.20", "USD", "EUR", "5", "6"}, parsed, true},
        {Error::invalid_basis, {"r", "1.20", "USD", "USD", "5", "6"}, parsed, true},
        {Error::resource_limit, {"r", "1.20", "CHF", "EUR", "5", "6"}, parsed, true},
    };
    for (const auto &[expected, c, basis, snapshot] : rows) {
        SCOPED_TRACE(testing::Message()
                     << c[0] << '|' << c[1].substr(0, 4) << '|' << c[2] << '|' << c[3] << '|'
                     << c[4].substr(0, 4) << '|' << c[5] << '|' << basis.size());
        const auto doc = [&](const std::string &tail, std::string_view magic) {
            return erv1_doc(c[0], c[1], c[2], c[3], c[4], c[5], tail, magic);
        };
        refuses_erv1(expected, doc(snapshot ? byte(1) + field(basis) : basis, "ERV1"));
        if (snapshot)
            sweep_supplies(expected, doc(byte(1) + field("S"), "EVK1"), {basis});
        else
            refuses_evk1(expected, evk1(doc(basis, "EVK1")));
    }
    // 5: the outer scan before common semantics; 29: a parsed-size rl is semantic (SC l.268,
    // l.311).
    refuses_erv1(Error::malformed_document,
                 erv1_doc("", "1.20", "USD", "EUR", "5", "6", snapshot_basis()) + byte(0));
    sweep_supplies(Error::malformed_document,
                   erv1_doc("", "1.20", "USD", "EUR", "5", "6", byte(1) + field("S"), "EVK1") +
                       byte(0),
                   {rsv1});
    refuses_erv1(Error::malformed_document, rsv1_frame(parsed) + byte(0));
    // 15-17 (reading 553.25): mt and ic before basis shape. 31: ic before the parsed size.
    const auto usd_usd =
        erv1_doc("r", "1.20", "USD", "USD", "5", "6", byte(1) + field("S"), "EVK1");
    refuses_evk1(Error::missing_target, evk1(usd_usd));
    sweep_supplies(Error::identity_conflict, usd_usd, {rsv1_t});
    sweep_supplies(Error::identity_conflict,
                   erv1_doc("r", "1", "U", "V", "1", "1", byte(0), "EVK1"), {rsv1});
    sweep_supplies(Error::identity_conflict,
                   erv1_doc("r", "1", "U", "U", "2", "1", mb("U", "V", "2", "x"), "EVK1"), {rsv1});
    sweep_supplies(Error::identity_conflict, evk1_s, {parsed_t});
    // 19, 20: key bounds and format before presence. 25, 26, 28: supply bounds, then its
    // format, before its identity. R1, R2 (readings 553.26-R1/-R2): key step 1, supply step 1,
    // key step 2, supply step 2, then the key scan, common semantics and presence.
    const std::string unknown(256, 'u'), identity_key(vec::evk1_identity);
    const auto with_format = [](RetainedExactValuationDocument d, std::string format) {
        d.snapshot->format_ref = std::move(format);
        return d;
    };
    refuses_evk1(Error::unsupported_format, evk1(evk1_s, {}, unknown));
    refuses_evk1(Error::unsupported_format, evk1(identity_key, rsv1, unknown));
    refuses_evk1(Error::resource_limit, evk1(padded(evk1_s, 65537)));
    refuses_evk1(Error::resource_limit, evk1(padded(identity_key, 65537), rsv1));
    refuses_evk1(Error::resource_limit, with_format(evk1(evk1_s, padded(rsv1, 32769)), unknown));
    refuses_evk1(Error::resource_limit, evk1(evk1_s, padded(rsv1_t, 32769)));
    refuses_evk1(Error::unsupported_format, with_format(evk1(evk1_s, rsv1_t), unknown));
    const std::string keys[] = {
        evk1_s + byte(0),
        erv1_doc("", "1.20", "USD", "EUR", "5", "6", byte(1) + field("S"), "EVK1"), identity_key};
    for (const auto &key : keys) {
        refuses_evk1(Error::resource_limit, evk1(key, padded(rsv1, 32769))); // R1
        refuses_evk1(Error::resource_limit, with_format(evk1(key, rsv1), std::string(257, 'u')));
        refuses_evk1(Error::unsupported_format, with_format(evk1(key, rsv1), unknown)); // R2
    }
    refuses_evk1(Error::resource_limit, evk1(evk1_s, padded(rsv1, 32769), unknown)); // R1
    refuses_evk1(Error::resource_limit, with_format(evk1(padded(evk1_s, 65537), rsv1), unknown));
}

// fix-r13-draft/common-vs-identity-r13.md (R553T12-1; SC l.173-177, l.505, l.523, l.526-528,
// 553.23 Z2-Z4): every common-semantics fault comes before missing_target, the supply scan,
// T != S and an unexpected supply.
TEST(ExactValuationGates, CommonSemanticsBeforeEvk1PresenceAndIdentity) {
    const auto over_bits = power_of_two_8192(0), money257 = "1" + std::string(256, '0');
    const auto truncated = rsv1.substr(0, rsv1.size() - 1); // the supply scan: malformed
    const auto rsv1_t = "RSV1" + field("T") + rsv1.substr(9);
    using Fields = std::array<std::string, 6>; // resolution, money, currency, comparison, N, D
    const auto cells = [&](Error expected, const Fields &s, const Fields &i) {
        const auto key = [](const Fields &c, const std::string &basis) {
            return erv1_doc(c[0], c[1], c[2], c[3], c[4], c[5], basis, "EVK1");
        };
        const auto k_s = key(s, byte(1) + field("S"));
        refuses_evk1(expected, evk1(k_s));                   // not missing_target
        refuses_evk1(expected, evk1(k_s, truncated));        // before the supply scan
        refuses_evk1(expected, evk1(k_s, rsv1_t));           // not identity_conflict
        refuses_evk1(expected, evk1(key(i, byte(0)), rsv1)); // not identity_conflict
        // manual key with supply S: the common code, not identity_conflict (l.379-380)
        refuses_evk1(expected, evk1(key(i, manual_basis), rsv1));
    };
    const struct {
        Error expected;
        std::size_t field;
        std::string value;
    } faults[] = {
        {Error::invalid_reference, 0, ""},     {Error::invalid_money, 1, "x"},
        {Error::resource_limit, 1, money257},  {Error::invalid_money, 2, ""},
        {Error::invalid_money, 3, ""},         {Error::invalid_rate, 4, "05"},
        {Error::resource_limit, 4, over_bits}, {Error::invalid_rate, 5, "05"},
        {Error::resource_limit, 5, over_bits},
    };
    for (const auto &[expected, field, value] : faults) {
        SCOPED_TRACE(testing::Message() << "field " << field << ' ' << value.substr(0, 4));
        Fields s{"r", "1.20", "USD", "EUR", "5", "6"}, i{"r", "1", "U", "U", "1", "1"};
        s[field] = i[field] = value;
        cells(expected, s, i);
    }
    SCOPED_TRACE("gcd1");
    cells(Error::invalid_rate, {"r", "1.20", "USD", "EUR", "10", "12"},
          {"r", "1", "U", "U", "2", "2"});
}

// fix-r13-draft/cr9-r13.md (CR-9, 553.30, application of 553.25; SC l.358, l.378-380,
// l.526-528): an empty snapshot_ref is outer basis shape, so it comes after missing_target,
// the supply scan and identity_conflict.
TEST(ExactValuationGates, EmptySnapshotRefAfterEvk1PresenceAndIdentity) {
    const auto key = erv1_doc("r", "1.20", "USD", "EUR", "5", "6", byte(1) + field(""), "EVK1");
    refuses_evk1(Error::missing_target, evk1(key));
    refuses_evk1(Error::malformed_document, evk1(key, rsv1.substr(0, rsv1.size() - 1)));
    refuses_evk1(Error::identity_conflict, evk1(key, rsv1)); // supply identity S, key ""
}

// fix-r13-draft/declaration-order-r13.md (R553T12-2; SC l.173-177, l.504-507, l.523, l.526):
// the common fields in declaration order, one row per code pair, in the factory and both
// wrappers. "G" is gcd1, which needs both components. (d): also a decode row before round 13.
TEST(ExactValuationGates, CommonFieldsInDeclarationOrder) {
    const auto over = power_of_two_8192(0), m257 = "1" + std::string(256, '0');
    const struct {
        Error expected;
        std::array<std::string_view, 6> c; // resolution, money, currency, comparison, N, D
    } rows[] = {
        {Error::invalid_reference, {"", m257, "U", "U", "1", "1"}}, // reference, money bound (d)
        {Error::invalid_reference, {"", "1", "U", "", "1", "1"}},   // reference, comparison (d)
        {Error::invalid_reference, {"", "1", "U", "U", over, "1"}}, // reference, N bits (d)
        {Error::invalid_money, {"r", "x", "U", "U", over, "1"}},    // money, N bits (d)
        {Error::resource_limit, {"r", m257, "U", "U", "05", "1"}},  // money bound, N grammar (d)
        {Error::invalid_money, {"r", "1", "", "U", "05", "1"}},     // currency, N grammar (d)
        {Error::invalid_money, {"r", "1", "U", "", "05", "1"}},     // comparison, N grammar (d)
        {Error::invalid_reference, {"", "1", "", "U", "1", "1"}},   // reference, currency
        {Error::invalid_reference, {"", "1", "U", "U", "1", over}}, // reference, D bits
        {Error::resource_limit, {"r", m257, "", "U", "1", "1"}},    // money bound, currency
        {Error::resource_limit, {"r", m257, "U", "", "1", "1"}},    // money bound, comparison
        {Error::invalid_money, {"r", "x", "U", "U", "1", "05"}},    // money, D grammar
        {Error::invalid_money, {"r", "x", "U", "U", "1", over}},    // money, D bits
        {Error::resource_limit, {"r", m257, "U", "U", "1", "05"}},  // money bound, D grammar
        {Error::invalid_money, {"r", "x", "U", "U", "2", "2"}},     // money, G
        {Error::resource_limit, {"r", m257, "U", "U", "2", "2"}},   // money bound, G
        {Error::invalid_money, {"r", "1", "", "U", over, "1"}},     // currency, N bits
        {Error::invalid_money, {"r", "1", "", "U", "1", "05"}},     // currency, D grammar
        {Error::invalid_money, {"r", "1", "", "U", "1", over}},     // currency, D bits
        {Error::invalid_money, {"r", "1", "", "U", "2", "2"}},      // currency, G
        {Error::invalid_money, {"r", "1", "U", "", over, "1"}},     // comparison, N bits
        {Error::invalid_money, {"r", "1", "U", "", "1", "05"}},     // comparison, D grammar
        {Error::invalid_money, {"r", "1", "U", "", "1", over}},     // comparison, D bits
        {Error::invalid_money, {"r", "1", "U", "", "2", "2"}},      // comparison, G
        {Error::invalid_rate, {"r", "1", "U", "U", "05", over}},    // N grammar, D bits (G9)
        {Error::resource_limit, {"r", "1", "U", "U", over, "05"}},  // N bits, D grammar (G10)
        {Error::resource_limit, {"r", "1", "U", "U", over, "2"}},   // N bits, G (E14 in EVK1)
        {Error::resource_limit, {"r", "1", "U", "U", "2", over}},   // D bits, G (E14 in EVK1)
    };
    for (const auto &[expected, c] : rows) {
        SCOPED_TRACE(testing::Message()
                     << c[0] << '|' << c[1].substr(0, 4) << '|' << c[2] << '|' << c[3] << '|'
                     << c[4].substr(0, 4) << '|' << c[5].substr(0, 4));
        refuses_make(expected, {std::string(c[0]),
                                {std::string(c[1]), std::string(c[2])},
                                std::string(c[3]),
                                std::string(c[4]),
                                std::string(c[5]),
                                IdentityValuationBasis{}});
        refuses_erv1(expected, erv1_doc(c[0], c[1], c[2], c[3], c[4], c[5], byte(0)));
        refuses_evk1(expected, evk1(erv1_doc(c[0], c[1], c[2], c[3], c[4], c[5], byte(0), "EVK1")));
    }
}
} // namespace
