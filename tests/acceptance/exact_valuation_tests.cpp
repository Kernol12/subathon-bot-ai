// SPDX-License-Identifier: GPL-3.0-or-later
// RATES-009 T1 (#553): pure exact retained valuation, ERV1/EVK1 codecs and NUM-04.
// Sources: exact-valuation-storage-v1 (SC) §§2-8, exact-retained-valuations-v1 (LC),
// plan examples E1-E5, E8-E11, E13, E14, E20 and gates O1/O2, advisor ruling 553.1.
#include "../fixtures/exact_valuation_vectors.hpp"
#include "../fixtures/valuation_snapshot_codec_vectors.hpp"
#include "rules_005/fixture.hpp"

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

// ---- r9 (553.14): fix-r9 grammar v2 Table D. -1 and -128 (R553T8-4); see fix-r9/README.md.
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

TEST(ExactValuationFraming, PresentSmallNegativeTimesInBothFormats) {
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
} // namespace
