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
using subathon::server::RetainedExactValuationDocument;
namespace rule_simulator = subathon::server::rule_simulator;
namespace vec = subathon::test::exact_valuation;
namespace wire = subathon::test::valuation_snapshot;
using wire::byte;
using wire::field;
using wire::u32;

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
          std::pair{std::optional<std::int64_t>{0}, vec::erv1_manual_utc0}}) {
        SCOPED_TRACE(literal.size());
        const auto value = make_exact_retained_valuation(manual(at));
        EXPECT_EQ(encode_exact_retained_valuation(value).document, literal);
        const auto decoded = decode_exact_retained_valuation(erv1(std::string(literal)));
        EXPECT_TRUE(decoded == value);
        EXPECT_EQ(std::get<ManualValuationBasis>(decoded.data().basis).recorded_at_utc_ms, at);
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
    const std::string identity_doc(vec::erv1_identity);
    refuses_erv1(Error::resource_limit, identity_doc, std::string(257, 's'));
    refuses_erv1(Error::unsupported_format, identity_doc, "subathon.internal.exact-valuation.v2");
    refuses_erv1(Error::malformed_document, identity_doc + byte(0));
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
}

// 32 KiB encode site, RSV1 framed shape: request 4 encodes to 32768 bytes, 5 to 32769.
Input framed_input(std::size_t request_bytes) {
    const std::string request(request_bytes, 'r');
    FetchedRateObservationInput source{{"o", "p", "c", request, "e", {}, {}, {}, {}},
                                       {{"A", "B", "1"}}};
    for (unsigned key = 0; source.quotes.size() < 2177; ++key) {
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
} // namespace
