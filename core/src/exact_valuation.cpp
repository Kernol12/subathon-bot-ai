// SPDX-License-Identifier: GPL-3.0-or-later
#include "exact_valuation_key.hpp"
#include "rate_snapshot_storage.hpp"

#include <algorithm>
#include <bit>
#include <new>
#include <subathon/core/application_plan.hpp>
#include <subathon/core/exact_valuation.hpp>
#include <utility>
#include <variant>

// RATES-009, exact-valuation-storage-v1 (SC) §§2-5 and 7. One staged pipeline serves
// the factory, the ERV1 decoder and the EVK1 decoder (SC l.504-529):
//   1. borrowed bounds: factory preflight, or codec envelope steps 1-2 and one scan;
//   2. common semantics: resolution, money, comparison, N, D, then gcd;
//      EVK1 only: missing_target / identity_conflict and the supplied RSV1 scan;
//   3. basis shape; 4. snapshot/manual consistency; 5. output projection;
//   6. construction. The first fault wins; no stage reads past it.
namespace subathon::core {
namespace {
using boost::multiprecision::cpp_int;
using Error = ExactValuationError;

[[noreturn]] void fail(Error error) { throw ExactValuationFailure(error); }

// ---- §4 fixed bridge profile --------------------------------------------------
constexpr std::string_view full_format = "subathon.internal.exact-valuation.v1";
constexpr std::string_view key_format = "subathon.internal.exact-valuation-key.v1";
constexpr std::size_t format_bytes = 256;
constexpr std::size_t document_bytes = 65536;
constexpr std::size_t snapshot_document_bytes = 32768;
constexpr std::size_t reference_bytes = 256;
constexpr std::size_t currency_bytes = 64;
constexpr std::size_t reason_bytes = 4096;
constexpr std::size_t component_bytes = 2467;
constexpr std::size_t component_bits = 8192;
constexpr std::size_t valuation_bytes = 65536;
constexpr std::size_t valuation_items = 4096;
constexpr std::size_t potential_bytes = detail::stored_potential_digits;
// The snapshot bridge profile (SC l.228-231). This is a separate object with equal
// values: rate_snapshot.cpp selects its canonical-order stored mode only for its own
// private profile, so DTO input here is validated (and ordered) like any caller's.
constexpr RateSnapshotLimits bridge = detail::stored_snapshot_limits;

// Stage 5 (output projection). Every owned common/manual field is bounded in stage
// 1 and a parsed snapshot by its 24576-byte model ceiling; output vectors have the
// same lengths as the admitted input. So the output fits B and I by construction.
static_assert(reference_bytes + maximum_decimal_bytes + 2 * currency_bytes + 2 * component_bytes +
                  1 +
                  std::max(bridge.owned_bytes, 2 * currency_bytes + maximum_decimal_bytes +
                                                   2 * reference_bytes + reason_bytes + 8) <=
              valuation_bytes);
// EVK1 combined codec input/output (SC l.381): key + supply are each bounded below.
static_assert(document_bytes + snapshot_document_bytes <= 131072 && valuation_items <= 8192);

bool charge(std::size_t &used, std::uint64_t added, std::size_t ceiling) {
    if (added > ceiling - used)
        return false;
    used += static_cast<std::size_t>(added);
    return true;
}

// Running logical valuation totals in the rate API metric (SC l.220-226): string
// bytes, 8 per I64, 1 per enum tag; I counts vector lengths. The codec charges them
// as each length or count completes (SC l.520-521).
struct Totals {
    std::size_t bytes{};
    std::size_t items{};
    bool add_bytes(std::uint64_t count) { return charge(bytes, count, valuation_bytes); }
    bool add_items(std::uint64_t count) { return charge(items, count, valuation_items); }
};

// Borrowed views of one valuation, from DTO input or from a scanned document.
enum class Basis : unsigned char { identity, snapshot, manual };
struct Fields {
    std::string_view resolution, money, currency, comparison, numerator, denominator;
    Basis basis{};
    std::string_view snapshot; // ERV1: the embedded RSV1 document; EVK1: snapshot_ref
    std::string_view from, to, decimal, decision, actor, reason;
    std::optional<std::int64_t> recorded;
};

// ---- Stage 1, codec form: one forward borrowed scan (SC l.513-521) --------------
// The first fault wins and nothing after it is read. A declared length or count is
// checked against its ceiling and the running totals before its body. The nested
// RSV1 grammar uses the shipped codec's ceilings and raw metric
// (valuation_snapshot_codec.cpp) plus the running valuation I. No allocation.
class Scan {
  public:
    Scan(std::string_view bytes, Totals &totals) : rest_(bytes), totals_(totals) {}
    [[nodiscard]] std::optional<Error> error() const noexcept { return error_; }

    // ERV1 (`key` false) or EVK1 (`key` true), SC l.345-358.
    Fields value(std::string_view magic, bool key) {
        Fields f;
        expect(magic);
        f.resolution = field(reference_bytes);
        f.money = field(maximum_decimal_bytes);
        f.currency = field(currency_bytes);
        f.comparison = field(currency_bytes);
        f.numerator = field(component_bytes);
        f.denominator = field(component_bytes);
        const auto tag = enum_tag();
        if (error_)
            return f;
        if (tag == 0) {
            f.basis = Basis::identity;
        } else if (tag == 1) {
            f.basis = Basis::snapshot;
            f.snapshot = key ? field(reference_bytes) : embedded_snapshot();
        } else if (tag == 2) {
            f.basis = Basis::manual;
            f.from = field(currency_bytes);
            f.to = field(currency_bytes);
            f.decimal = field(maximum_decimal_bytes);
            f.decision = field(reference_bytes);
            f.actor = field(reference_bytes);
            f.reason = field(reason_bytes);
            if (present())
                f.recorded = std::bit_cast<std::int64_t>(int64());
        } else {
            fault(Error::malformed_document);
        }
        end();
        return f;
    }

    // RSV1 (SC l.315-332); returns snapshot_ref. Ceilings as RateSnapshotLimits above.
    std::string_view snapshot() {
        expect("RSV1");
        const auto ref = nested_field(bridge.reference_bytes);
        if (present())
            nested_field(bridge.reference_bytes);
        if (present())
            nested_int64();
        const auto sources = count(Collection::sources);
        for (std::uint64_t i = 0; i < sources && !error_; ++i) {
            for (int refs = 0; refs < 5; ++refs)
                nested_field(bridge.reference_bytes);
            if (present())
                nested_field(bridge.reference_bytes);
            if (present())
                nested_int64();
            for (int times = 0; times < 2; ++times) {
                if (present())
                    nested_field(bridge.raw_time_bytes);
                if (present())
                    nested_int64();
            }
            const auto quotes = count(Collection::quotes);
            for (std::uint64_t q = 0; q < quotes && !error_; ++q) {
                nested_field(bridge.currency_bytes);
                nested_field(bridge.currency_bytes);
                nested_field(maximum_decimal_bytes);
            }
        }
        const auto overrides = count(Collection::overrides);
        for (std::uint64_t i = 0; i < overrides && !error_; ++i) {
            nested_field(bridge.reference_bytes);
            nested_tag();
            nested_field(bridge.currency_bytes);
            nested_field(bridge.currency_bytes);
            nested_field(maximum_decimal_bytes);
            nested_field(bridge.reference_bytes);
            if (present())
                nested_field(bridge.reference_bytes);
            nested_field(bridge.reason_bytes);
            if (present())
                nested_int64();
        }
        const auto constraints = count(Collection::constraints);
        for (std::uint64_t i = 0; i < constraints && !error_; ++i) {
            const bool manual = nested_tag();
            nested_field(bridge.reference_bytes);
            if (!manual)
                nested_int64();
        }
        const auto components = count(Collection::components);
        for (std::uint64_t i = 0; i < components && !error_; ++i) {
            const auto members = count(Collection::members);
            for (std::uint64_t m = 0; m < members && !error_; ++m) {
                nested_field(bridge.currency_bytes);
                nested_field(potential_bytes);
                nested_field(potential_bytes);
            }
        }
        end();
        return ref;
    }

  private:
    enum class Collection { sources, quotes, overrides, constraints, components, members };

    void fault(Error error) noexcept {
        if (!error_)
            error_ = error;
    }

    std::string_view take(std::size_t width) {
        if (error_)
            return {};
        if (width > rest_.size()) {
            fault(Error::malformed_document);
            return {};
        }
        const auto token = rest_.substr(0, width);
        rest_.remove_prefix(width);
        return token;
    }

    std::uint64_t fixed(std::size_t width) {
        std::uint64_t value = 0;
        for (const unsigned char byte : take(width))
            value = (value << 8) | byte;
        return value;
    }

    void expect(std::string_view magic) {
        if (take(magic.size()) != magic)
            fault(Error::malformed_document);
    }

    void end() {
        if (!rest_.empty())
            fault(Error::malformed_document);
    }

    void over() { fault(Error::resource_limit); }

    // O(X) presence tag: 00 or 01, anything else is malformed. Charges nothing.
    bool present() {
        const auto tag = fixed(1);
        if (tag > 1)
            fault(Error::malformed_document);
        return !error_ && tag == 1;
    }

    // The valuation basis tag (1 logical byte); its value is judged by the caller.
    std::uint64_t enum_tag() {
        const auto tag = fixed(1);
        if (!error_ && !totals_.add_bytes(1))
            over();
        return tag;
    }

    std::uint64_t int64() {
        const auto value = fixed(8);
        if (!error_ && !totals_.add_bytes(8))
            over();
        return value;
    }

    // B(x) with a field ceiling: the length is checked before the body is read.
    std::string_view field(std::size_t ceiling) {
        const auto size = fixed(4);
        if (error_)
            return {};
        if (size > ceiling || !totals_.add_bytes(size)) {
            over();
            return {};
        }
        return take(static_cast<std::size_t>(size));
    }

    // ERV1's U8(1)+B(RSV1): frame ceiling, frame body present, then its own scan.
    std::string_view embedded_snapshot() {
        const auto size = fixed(4);
        if (error_)
            return {};
        if (size > snapshot_document_bytes) {
            over();
            return {};
        }
        const auto body = take(static_cast<std::size_t>(size));
        if (error_)
            return {};
        Scan inner(body, totals_);
        static_cast<void>(inner.snapshot());
        if (inner.error_)
            fault(*inner.error_);
        return body;
    }

    // Nested RSV1 tokens also charge the snapshot's own raw owned bytes (24576).
    bool nested_bytes(std::uint64_t size) {
        return charge(raw_, size, bridge.owned_bytes) && totals_.add_bytes(size);
    }

    std::string_view nested_field(std::size_t ceiling) {
        const auto size = fixed(4);
        if (error_)
            return {};
        if (size > ceiling || !nested_bytes(size)) {
            over();
            return {};
        }
        return take(static_cast<std::size_t>(size));
    }

    // A one-byte enum (override kind, constraint alternative): 00 or 01.
    bool nested_tag() {
        const auto tag = fixed(1);
        if (tag > 1)
            fault(Error::malformed_document);
        if (!error_ && !nested_bytes(1))
            over();
        return !error_ && tag == 1;
    }

    void nested_int64() {
        static_cast<void>(fixed(8));
        if (!error_ && !nested_bytes(8))
            over();
    }

    std::uint64_t count(Collection kind) {
        const auto declared = fixed(4);
        if (error_)
            return 0;
        bool fits = true;
        switch (kind) {
        case Collection::sources:
            fits = declared <= bridge.observations;
            break;
        case Collection::quotes:
            fits = declared <= bridge.quotes_per_observation &&
                   charge(quotes_, declared, bridge.total_quotes);
            break;
        case Collection::overrides:
            fits = declared <= bridge.overrides;
            break;
        case Collection::constraints:
            fits = declared <= bridge.constraints;
            break;
        case Collection::components:
            break;
        case Collection::members:
            fits = charge(members_, declared, bridge.currencies);
            break;
        }
        if (!fits || !charge(items_, declared, bridge.items) || !totals_.add_items(declared)) {
            over();
            return 0;
        }
        return declared;
    }

    std::string_view rest_;
    Totals &totals_;
    std::optional<Error> error_;
    std::size_t raw_{};
    std::size_t items_{};
    std::size_t quotes_{};
    std::size_t members_{};
};

// ---- Stage 1, factory form (SC l.504, §4 l.267) ---------------------------------
// Every borrowed length, count and raw B/I total, before any semantic check or copy.
// The snapshot part is the rate API's raw metric under the bridge profile.
class Preflight {
  public:
    explicit Preflight(const ExactRetainedValuationInput &input) {
        text(input.resolution_ref, reference_bytes);
        text(input.original_money.original_decimal, maximum_decimal_bytes);
        text(input.original_money.currency, currency_bytes);
        text(input.comparison_currency, currency_bytes);
        text(input.effective_numerator, component_bytes);
        text(input.effective_denominator, component_bytes);
        bytes(1); // basis tag
        if (const auto *manual = std::get_if<ManualValuationBasis>(&input.basis)) {
            text(manual->entered_from_currency, currency_bytes);
            text(manual->entered_to_currency, currency_bytes);
            text(manual->original_decimal, maximum_decimal_bytes);
            text(manual->decision_ref, reference_bytes);
            text(manual->actor_ref, reference_bytes);
            text(manual->reason, reason_bytes);
            if (manual->recorded_at_utc_ms)
                bytes(8);
        } else if (const auto *snapshot = std::get_if<SnapshotValuationInput>(&input.basis)) {
            model(snapshot->snapshot);
        }
    }

  private:
    void bytes(std::size_t size) {
        if (!totals_.add_bytes(size))
            fail(Error::resource_limit);
    }
    void text(std::string_view value, std::size_t ceiling) {
        if (value.size() > ceiling)
            fail(Error::resource_limit);
        bytes(value.size());
    }
    void nested(std::size_t size) {
        if (!charge(raw_, size, bridge.owned_bytes))
            fail(Error::resource_limit);
        bytes(size);
    }
    void nested_text(std::string_view value, std::size_t ceiling) {
        if (value.size() > ceiling)
            fail(Error::resource_limit);
        nested(value.size());
    }
    void nested_optional(const std::optional<std::string> &value, std::size_t ceiling) {
        if (value)
            nested_text(*value, ceiling);
    }
    void nested_time(const std::optional<std::int64_t> &value) {
        if (value)
            nested(8);
    }
    void items(std::size_t count, std::size_t ceiling) {
        if (count > ceiling || !charge(items_, count, bridge.items) || !totals_.add_items(count))
            fail(Error::resource_limit);
    }

    // Counts first, then every string and scalar (rate_snapshot.cpp preflight order).
    void model(const EffectiveRateSnapshotInput &s) {
        items(s.sources.size(), bridge.observations);
        std::size_t quotes = 0;
        for (const auto &source : s.sources) {
            items(source.quotes.size(), bridge.quotes_per_observation);
            if (!charge(quotes, source.quotes.size(), bridge.total_quotes))
                fail(Error::resource_limit);
        }
        items(s.overrides.size(), bridge.overrides);
        items(s.constraints.size(), bridge.constraints);
        items(s.components.size(), bridge.items);
        std::size_t members = 0;
        for (const auto &component : s.components) {
            items(component.members.size(), bridge.currencies);
            if (!charge(members, component.members.size(), bridge.currencies))
                fail(Error::resource_limit);
        }

        nested_text(s.snapshot_ref, bridge.reference_bytes);
        nested_optional(s.parent_snapshot_ref, bridge.reference_bytes);
        nested_time(s.constructed_at_utc_ms);
        for (const auto &source : s.sources) {
            const auto &c = source.context;
            for (const auto *ref : {&c.observation_ref, &c.provider_ref, &c.configuration_ref,
                                    &c.request_ref, &c.source_evidence_ref})
                nested_text(*ref, bridge.reference_bytes);
            nested_optional(c.provider_snapshot_ref, bridge.reference_bytes);
            nested_time(c.fetched_at_utc_ms);
            for (const auto *time : {&c.source_rate_time, &c.publication_time}) {
                nested_optional(time->original_text, bridge.raw_time_bytes);
                nested_time(time->utc_ms);
            }
            for (const auto &quote : source.quotes) {
                nested_text(quote.from_currency, bridge.currency_bytes);
                nested_text(quote.to_currency, bridge.currency_bytes);
                nested_text(quote.original_decimal, maximum_decimal_bytes);
            }
        }
        for (const auto &manual : s.overrides) {
            nested_text(manual.override_ref, bridge.reference_bytes);
            nested(1); // kind
            nested_text(manual.from_currency, bridge.currency_bytes);
            nested_text(manual.to_currency, bridge.currency_bytes);
            nested_text(manual.original_decimal, maximum_decimal_bytes);
            nested_text(manual.decision_ref, bridge.reference_bytes);
            nested_optional(manual.actor_ref, bridge.reference_bytes);
            nested_text(manual.reason, bridge.reason_bytes);
            nested_time(manual.recorded_at_utc_ms);
        }
        for (const auto &constraint : s.constraints) {
            nested(1); // alternative tag
            if (const auto *fetched = std::get_if<FetchedRateConstraint>(&constraint)) {
                nested_text(fetched->observation_ref, bridge.reference_bytes);
                nested(8);
            } else if (const auto *manual = std::get_if<ManualRateConstraint>(&constraint)) {
                nested_text(manual->override_ref, bridge.reference_bytes);
            }
        }
        for (const auto &component : s.components) {
            for (const auto &member : component.members) {
                nested_text(member.currency, bridge.currency_bytes);
                nested_text(member.numerator, potential_bytes);
                nested_text(member.denominator, potential_bytes);
            }
        }
    }

    Totals totals_;
    std::size_t raw_{};
    std::size_t items_{};
};

Fields view(const ExactRetainedValuationInput &input) {
    Fields f;
    f.resolution = input.resolution_ref;
    f.money = input.original_money.original_decimal;
    f.currency = input.original_money.currency;
    f.comparison = input.comparison_currency;
    f.numerator = input.effective_numerator;
    f.denominator = input.effective_denominator;
    if (const auto *manual = std::get_if<ManualValuationBasis>(&input.basis)) {
        f.basis = Basis::manual;
        f.from = manual->entered_from_currency;
        f.to = manual->entered_to_currency;
        f.decimal = manual->original_decimal;
        f.decision = manual->decision_ref;
        f.actor = manual->actor_ref;
        f.reason = manual->reason;
        f.recorded = manual->recorded_at_utc_ms;
    } else if (const auto *snapshot = std::get_if<SnapshotValuationInput>(&input.basis)) {
        f.basis = Basis::snapshot;
        f.snapshot = snapshot->snapshot.snapshot_ref;
    }
    return f;
}

// ---- Stage 2: common semantics, declaration order (SC l.173-177, l.505) --------
struct Rate {
    cpp_int numerator;
    cpp_int denominator;
};

// [1-9][0-9]* as invalid_rate first, then at most 8192 bits as resource_limit,
// checked against (2^8192 - 1) before each multiply/add (SC l.173, l.290-291).
cpp_int component(std::string_view text) {
    if (text.empty() || text.front() == '0' ||
        !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }))
        fail(Error::invalid_rate);
    static const cpp_int maximum = (cpp_int(1) << component_bits) - 1;
    static const cpp_int prefix_limit = maximum / 10;
    static const auto digit_limit = (maximum % 10).convert_to<unsigned>();
    cpp_int value;
    for (const char c : text) {
        const auto digit = static_cast<unsigned>(c - '0');
        if (value > prefix_limit || (value == prefix_limit && digit > digit_limit))
            fail(Error::resource_limit);
        value *= 10;
        value += digit;
    }
    return value;
}

// The exact decimal parser (512 bytes, 256 digits, exponent 256): resource
// admission is resource_limit, syntax is `invalid`.
Exact decimal(std::string_view text, Error invalid) {
    try {
        return parse_decimal(text).value();
    } catch (const std::length_error &) {
        fail(Error::resource_limit);
    } catch (const std::invalid_argument &) {
        fail(invalid);
    }
}

Rate common(const Fields &f) {
    if (f.resolution.empty())
        fail(Error::invalid_reference);
    // Money (SC l.175-176): negative and signed-zero spellings remain data.
    static_cast<void>(decimal(f.money, Error::invalid_money));
    // Currencies are nonempty opaque bytes (SC l.176-177; CR-8: comparison too).
    if (f.currency.empty() || f.comparison.empty())
        fail(Error::invalid_money);
    Rate rate{component(f.numerator), component(f.denominator)};
    if (boost::multiprecision::gcd(rate.numerator, rate.denominator) != 1)
        fail(Error::invalid_rate);
    return rate;
}

// ---- Stage 3: basis shape (SC l.179-188) ---------------------------------------
void shape(const Fields &f, bool key) {
    switch (f.basis) {
    case Basis::identity:
        if (f.currency != f.comparison)
            fail(Error::invalid_basis);
        return;
    case Basis::snapshot:
        if (f.currency == f.comparison)
            fail(Error::invalid_basis);
        // R553T13-3 / 553.33 (CR-9): EVK1's own U8(1)+B(snapshot_ref) field is part
        // of the outer basis shape; empty is invalid_reference like resolution_ref.
        if (key && f.snapshot.empty())
            fail(Error::invalid_reference);
        return;
    case Basis::manual:
        if (f.currency == f.comparison || !((f.from == f.currency && f.to == f.comparison) ||
                                            (f.from == f.comparison && f.to == f.currency)))
            fail(Error::invalid_basis);
        if (f.decision.empty() || f.actor.empty())
            fail(Error::invalid_reference);
        if (f.reason.empty())
            fail(Error::invalid_basis);
        return;
    }
}

// ---- Stage 4: consistency (SC l.181-204) ---------------------------------------
void identity_rate(const Rate &rate) {
    if (rate.numerator != 1 || rate.denominator != 1)
        fail(Error::inconsistent_rate);
}

// CR-7: the entered decimal belongs here, after shape and before the N/D compare.
// Both sides are reduced, so equality is component equality (no multiplication).
void manual_rate(const Fields &f, const Rate &rate) {
    const auto entered = decimal(f.decimal, Error::invalid_rate);
    if (entered <= 0)
        fail(Error::invalid_rate);
    const bool forward = f.from == f.currency;
    const auto &n = forward ? boost::multiprecision::numerator(entered)
                            : boost::multiprecision::denominator(entered);
    const auto &d = forward ? boost::multiprecision::denominator(entered)
                            : boost::multiprecision::numerator(entered);
    if (n != rate.numerator || d != rate.denominator)
        fail(Error::inconsistent_rate);
}

// A missing pair is never identity or zero (SC l.200-204).
void pair_rate(const RatePairResult &pair, const Rate &rate) {
    const auto &result = pair.data();
    if (result.kind == RatePairKind::missing)
        fail(Error::missing_pair);
    if (result.kind != RatePairKind::available || !result.rate)
        fail(Error::invalid_basis); // identity: excluded by shape (currencies differ)
    if (boost::multiprecision::numerator(*result.rate) != rate.numerator ||
        boost::multiprecision::denominator(*result.rate) != rate.denominator)
        fail(Error::inconsistent_rate);
}

// Rate model failures map by meaning, as in valuation_snapshot_codec.cpp.
template <class Call> auto rate_model(Call call) {
    try {
        return call();
    } catch (const RateSnapshotFailure &failure) {
        switch (failure.code()) {
        case RateSnapshotError::resource_limit:
            fail(Error::resource_limit);
        case RateSnapshotError::invalid_reference:
            fail(Error::invalid_reference);
        case RateSnapshotError::invalid_decimal:
        case RateSnapshotError::nonpositive_rate:
        case RateSnapshotError::invalid_potential:
            fail(Error::invalid_rate);
        case RateSnapshotError::contradictory_constraint:
            fail(Error::inconsistent_rate);
        case RateSnapshotError::invalid_currency:
        case RateSnapshotError::invalid_override:
        case RateSnapshotError::duplicate_identity:
        case RateSnapshotError::duplicate_quote:
        case RateSnapshotError::duplicate_constraint:
        case RateSnapshotError::unresolved_basis:
        case RateSnapshotError::noncanonical_component:
        case RateSnapshotError::unbacked_component:
            fail(Error::invalid_basis);
        case RateSnapshotError::invalid_options:
            break; // the fixed profile is valid; not a business outcome
        }
        throw;
    }
}

// SC l.189-196: one bounded input from the owned model. The model was admitted under
// the 24576-byte parsed ceiling, which bounds this raw projection as well.
EffectiveRateSnapshotInput reconstruct(const EffectiveRateSnapshotData &s) {
    EffectiveRateSnapshotInput input{
        s.snapshot_ref, s.parent_snapshot_ref, s.constructed_at_utc_ms, {}, {}, s.constraints, {}};
    input.sources.reserve(s.sources.size());
    for (const auto &source : s.sources) {
        auto &copy = input.sources.emplace_back();
        copy.context = source.data().context;
        copy.quotes.reserve(source.data().quotes.size());
        for (const auto &quote : source.data().quotes)
            copy.quotes.push_back({quote.from_currency, quote.to_currency, quote.rate.original()});
    }
    input.overrides.reserve(s.overrides.size());
    for (const auto &o : s.overrides)
        input.overrides.push_back({o.override_ref, o.kind, o.from_currency, o.to_currency,
                                   o.rate.original(), o.decision_ref, o.actor_ref, o.reason,
                                   o.recorded_at_utc_ms});
    input.components.reserve(s.components.size());
    for (const auto &component : s.components) {
        auto &copy = input.components.emplace_back();
        copy.members.reserve(component.members.size());
        for (const auto &member : component.members)
            copy.members.push_back({member.currency,
                                    boost::multiprecision::numerator(member.weight).str(),
                                    boost::multiprecision::denominator(member.weight).str()});
    }
    return input;
}

ManualValuationBasis owned_manual(const Fields &f) {
    return {std::string(f.from),
            std::string(f.to),
            std::string(f.decimal),
            std::string(f.decision),
            std::string(f.actor),
            std::string(f.reason),
            f.recorded};
}

// Stage 4 for a decoded value; `rsv1` is the embedded or supplied RSV1 document,
// already framed by Scan::snapshot under the codec's ceilings, so only the owning
// RSV1 pass runs here (SC l.270). Its semantic faults are consistency-stage faults (CR-3).
ExactValuationBasis decoded_basis(const Fields &f, const Rate &rate, std::string_view rsv1) {
    switch (f.basis) {
    case Basis::identity:
        identity_rate(rate);
        return IdentityValuationBasis{};
    case Basis::manual:
        manual_rate(f, rate);
        return owned_manual(f);
    case Basis::snapshot:
        break;
    }
    auto snapshot = detail::decode_scanned_valuation_snapshot(rsv1);
    const auto input = reconstruct(snapshot.data());
    pair_rate(
        rate_model([&] { return quote_effective_rate(input, f.currency, f.comparison, bridge); }),
        rate);
    return SnapshotValuationBasis{std::move(snapshot)};
}

// Stage 6: the owned value.
ExactRetainedValuationData owned(const Fields &f, ExactValuationBasis basis) {
    return {std::string(f.resolution),  {std::string(f.money), std::string(f.currency)},
            std::string(f.comparison),  std::string(f.numerator),
            std::string(f.denominator), std::move(basis)};
}

// Codec steps 1 and 2 (SC l.511-512): fixed envelope ceilings, then format identity.
void envelope_bounds(const ExactValuationDocument &envelope, std::size_t document_limit) {
    if (envelope.format_ref.size() > format_bytes || envelope.document.size() > document_limit)
        fail(Error::resource_limit);
}
void envelope_format(const ExactValuationDocument &envelope, std::string_view format) {
    if (envelope.format_ref != format)
        fail(Error::unsupported_format);
}

Fields scan_value(std::string_view document, std::string_view magic, bool key, Totals &totals) {
    Scan scan(document, totals);
    const auto fields = scan.value(magic, key);
    if (const auto error = scan.error())
        fail(*error);
    return fields;
}

// ---- Encoding: an exact size pass, then one reservation and the same grammar ----
class Writer {
  public:
    explicit Writer(std::string *output = nullptr) : output_(output) {}

    // `snapshot` is the RSV1 document (ERV1) or the snapshot_ref (EVK1).
    std::size_t value(const ExactRetainedValuationData &d, std::string_view magic,
                      std::string_view snapshot) {
        raw(magic);
        field(d.resolution_ref);
        field(d.original_money.original_decimal);
        field(d.original_money.currency);
        field(d.comparison_currency);
        field(d.effective_numerator);
        field(d.effective_denominator);
        if (std::holds_alternative<IdentityValuationBasis>(d.basis)) {
            fixed(0, 1);
        } else if (std::holds_alternative<SnapshotValuationBasis>(d.basis)) {
            fixed(1, 1);
            field(snapshot);
        } else {
            const auto &m = std::get<ManualValuationBasis>(d.basis);
            fixed(2, 1);
            for (const auto *text : {&m.entered_from_currency, &m.entered_to_currency,
                                     &m.original_decimal, &m.decision_ref, &m.actor_ref, &m.reason})
                field(*text);
            fixed(m.recorded_at_utc_ms.has_value() ? 1 : 0, 1);
            if (m.recorded_at_utc_ms)
                fixed(std::bit_cast<std::uint64_t>(*m.recorded_at_utc_ms), 8);
        }
        return size_;
    }

  private:
    void raw(std::string_view bytes) {
        size_ += bytes.size();
        if (output_)
            output_->append(bytes);
    }
    void fixed(std::uint64_t value, unsigned width) {
        size_ += width;
        if (output_)
            for (unsigned index = width; index > 0; --index)
                output_->push_back(static_cast<char>((value >> (8 * (index - 1))) & 0xff));
    }
    void field(std::string_view bytes) {
        fixed(bytes.size(), 4);
        raw(bytes);
    }

    std::string *output_;
    std::size_t size_{};
};

ExactValuationDocument encode_value(const ExactRetainedValuationData &d, std::string_view format,
                                    std::string_view magic, std::string_view snapshot) {
    // Admitted fields are bounded, so the sum cannot wrap; the document ceiling
    // is still checked before the output is owned.
    const auto size = Writer().value(d, magic, snapshot);
    if (size > document_bytes)
        fail(Error::resource_limit);
    ExactValuationDocument output{std::string(format), {}};
    output.document.reserve(size);
    Writer(&output.document).value(d, magic, snapshot);
    return output;
}

// RSV1 of a snapshot basis through the shipped codec (its own size pass, 32768).
std::optional<ExactValuationDocument> snapshot_document(const ExactRetainedValuationData &d) {
    if (const auto *basis = std::get_if<SnapshotValuationBasis>(&d.basis))
        return encode_valuation_snapshot(basis->snapshot);
    return std::nullopt;
}

// ---- Structural equality (SC §2 l.96-105): no codec, normalization or allocation --
bool same(const ExactDecimal &a, const ExactDecimal &b) noexcept {
    return a.original() == b.original() && a.value() == b.value();
}
bool same(const RateTimeEvidence &a, const RateTimeEvidence &b) noexcept {
    return a.original_text == b.original_text && a.utc_ms == b.utc_ms;
}
bool same(const RateObservationContext &a, const RateObservationContext &b) noexcept {
    return a.observation_ref == b.observation_ref && a.provider_ref == b.provider_ref &&
           a.configuration_ref == b.configuration_ref && a.request_ref == b.request_ref &&
           a.source_evidence_ref == b.source_evidence_ref &&
           a.provider_snapshot_ref == b.provider_snapshot_ref &&
           a.fetched_at_utc_ms == b.fetched_at_utc_ms &&
           same(a.source_rate_time, b.source_rate_time) &&
           same(a.publication_time, b.publication_time);
}
bool same(const RateQuote &a, const RateQuote &b) noexcept {
    return a.from_currency == b.from_currency && a.to_currency == b.to_currency &&
           same(a.rate, b.rate);
}
bool same(const FetchedRateObservation &a, const FetchedRateObservation &b) noexcept;
bool same(const ManualRateOverrideData &a, const ManualRateOverrideData &b) noexcept;
bool same(const RateConstraint &a, const RateConstraint &b) noexcept;
bool same(const RatePotential &a, const RatePotential &b) noexcept;
bool same(const RateComponent &a, const RateComponent &b) noexcept;
template <class T> bool same(const std::vector<T> &a, const std::vector<T> &b) noexcept {
    if (a.size() != b.size())
        return false;
    for (std::size_t index = 0; index < a.size(); ++index)
        if (!same(a[index], b[index]))
            return false;
    return true;
}
bool same(const FetchedRateObservation &a, const FetchedRateObservation &b) noexcept {
    return same(a.data().context, b.data().context) && same(a.data().quotes, b.data().quotes);
}
bool same(const ManualRateOverrideData &a, const ManualRateOverrideData &b) noexcept {
    return a.override_ref == b.override_ref && a.kind == b.kind &&
           a.from_currency == b.from_currency && a.to_currency == b.to_currency &&
           same(a.rate, b.rate) && a.decision_ref == b.decision_ref && a.actor_ref == b.actor_ref &&
           a.reason == b.reason && a.recorded_at_utc_ms == b.recorded_at_utc_ms;
}
bool same(const RateConstraint &a, const RateConstraint &b) noexcept {
    if (a.index() != b.index())
        return false;
    if (const auto *fetched = std::get_if<FetchedRateConstraint>(&a)) {
        const auto &other = std::get<FetchedRateConstraint>(b);
        return fetched->observation_ref == other.observation_ref &&
               fetched->quote_ordinal == other.quote_ordinal;
    }
    if (const auto *manual = std::get_if<ManualRateConstraint>(&a))
        return manual->override_ref == std::get<ManualRateConstraint>(b).override_ref;
    return true; // both valueless; an admitted value never holds one
}
bool same(const RatePotential &a, const RatePotential &b) noexcept {
    return a.currency == b.currency && a.weight == b.weight;
}
bool same(const RateComponent &a, const RateComponent &b) noexcept {
    return same(a.members, b.members);
}
bool same(const EffectiveRateSnapshotData &a, const EffectiveRateSnapshotData &b) noexcept {
    return a.snapshot_ref == b.snapshot_ref && a.parent_snapshot_ref == b.parent_snapshot_ref &&
           a.constructed_at_utc_ms == b.constructed_at_utc_ms && same(a.sources, b.sources) &&
           same(a.overrides, b.overrides) && same(a.constraints, b.constraints) &&
           same(a.components, b.components);
}
bool same(const ManualValuationBasis &a, const ManualValuationBasis &b) noexcept {
    return a.entered_from_currency == b.entered_from_currency &&
           a.entered_to_currency == b.entered_to_currency &&
           a.original_decimal == b.original_decimal && a.decision_ref == b.decision_ref &&
           a.actor_ref == b.actor_ref && a.reason == b.reason &&
           a.recorded_at_utc_ms == b.recorded_at_utc_ms;
}
bool same(const ExactValuationBasis &a, const ExactValuationBasis &b) noexcept {
    if (a.index() != b.index())
        return false;
    if (const auto *snapshot = std::get_if<SnapshotValuationBasis>(&a))
        return same(snapshot->snapshot.data(), std::get<SnapshotValuationBasis>(b).snapshot.data());
    if (const auto *manual = std::get_if<ManualValuationBasis>(&a))
        return same(*manual, std::get<ManualValuationBasis>(b));
    return true; // identity has no fields
}
} // namespace

bool ExactRetainedValuation::operator==(const ExactRetainedValuation &other) const noexcept {
    const auto &a = data_;
    const auto &b = other.data_;
    return a.resolution_ref == b.resolution_ref && a.original_money == b.original_money &&
           a.comparison_currency == b.comparison_currency &&
           a.effective_numerator == b.effective_numerator &&
           a.effective_denominator == b.effective_denominator && same(a.basis, b.basis);
}

ExactRetainedValuation make_exact_retained_valuation(const ExactRetainedValuationInput &input) {
    try {
        static_cast<void>(Preflight(input));
        const auto f = view(input);
        const auto rate = common(f);
        shape(f, false);
        ExactValuationBasis basis = IdentityValuationBasis{};
        if (f.basis == Basis::identity) {
            identity_rate(rate);
        } else if (f.basis == Basis::manual) {
            manual_rate(f, rate);
            basis = std::get<ManualValuationBasis>(input.basis);
        } else {
            // The full DTO model first (its faults are consistency faults, CR-3),
            // then the pair lookup, which revalidates the input on every call.
            const auto &snapshot = std::get<SnapshotValuationInput>(input.basis).snapshot;
            auto model = rate_model([&] { return make_effective_rate_snapshot(snapshot, bridge); });
            pair_rate(rate_model([&] {
                          return quote_effective_rate(snapshot, f.currency, f.comparison, bridge);
                      }),
                      rate);
            basis = SnapshotValuationBasis{std::move(model)};
        }
        return ExactRetainedValuation(owned(f, std::move(basis)));
    } catch (const std::bad_alloc &) {
        fail(Error::allocation_failure);
    }
}

ExactValuationDocument encode_exact_retained_valuation(const ExactRetainedValuation &value) {
    try {
        const auto snapshot = snapshot_document(value.data());
        return encode_value(value.data(), full_format, "ERV1",
                            snapshot ? std::string_view(snapshot->document) : std::string_view());
    } catch (const std::bad_alloc &) {
        fail(Error::allocation_failure);
    }
}

ExactRetainedValuation decode_exact_retained_valuation(const ExactValuationDocument &document) {
    try {
        envelope_bounds(document, document_bytes);
        envelope_format(document, full_format);
        Totals totals;
        const auto f = scan_value(document.document, "ERV1", false, totals);
        const auto rate = common(f);
        shape(f, false);
        auto basis = decoded_basis(f, rate, f.snapshot);
        return ExactRetainedValuation(owned(f, std::move(basis)));
    } catch (const std::bad_alloc &) {
        fail(Error::allocation_failure);
    }
}

std::pair<ExactValuationDocument, std::optional<ExactValuationDocument>>
exact_valuation_detail::ExactValuationKeyCodec::encode(const ExactRetainedValuation &value) {
    try {
        const auto &d = value.data();
        auto snapshot = snapshot_document(d);
        const auto *basis = std::get_if<SnapshotValuationBasis>(&d.basis);
        auto key = encode_value(d, key_format, "EVK1",
                                basis ? std::string_view(basis->snapshot.data().snapshot_ref)
                                      : std::string_view());
        return {std::move(key), std::move(snapshot)};
    } catch (const std::bad_alloc &) {
        fail(Error::allocation_failure);
    }
}

ExactRetainedValuation
exact_valuation_detail::ExactValuationKeyCodec::decode(const ExactValuationDocument &key,
                                                       const ExactValuationDocument *snapshot) {
    try {
        // R553T14-2 / V553T-28 (CR-5, CR-6): step 1 of both envelopes, then step 2 of
        // both, before any key-dependent check and for every basis tag.
        envelope_bounds(key, document_bytes);
        if (snapshot)
            envelope_bounds(*snapshot, snapshot_document_bytes);
        envelope_format(key, key_format);
        if (snapshot)
            envelope_format(*snapshot, valuation_snapshot_format_ref);
        Totals totals; // shared by the key and the supplied RSV1
        const auto f = scan_value(key.document, "EVK1", true, totals);
        const auto rate = common(f);
        // SC l.378-380, l.526-528 (CR-4): presence and identity follow the fitting
        // key scan and common semantics and precede basis shape.
        if (f.basis == Basis::snapshot) {
            if (!snapshot)
                fail(Error::missing_target);
            Scan supplied(snapshot->document, totals);
            const auto supplied_ref = supplied.snapshot();
            if (const auto error = supplied.error())
                fail(*error);
            if (supplied_ref != f.snapshot)
                fail(Error::identity_conflict);
        } else if (snapshot) {
            // R553T14-1 / V553T-27: an unexpected supply under an identity or manual key
            // is refused after common semantics, before its RSV1 body is scanned.
            fail(Error::identity_conflict);
        }
        shape(f, true);
        auto basis = decoded_basis(
            f, rate, snapshot ? std::string_view(snapshot->document) : std::string_view());
        return ExactRetainedValuation(owned(f, std::move(basis)));
    } catch (const std::bad_alloc &) {
        fail(Error::allocation_failure);
    }
}

exact_valuation_detail::ExactValuationKeyFacts
exact_valuation_detail::ExactValuationKeyCodec::inspect(const ExactValuationDocument &key) {
    try {
        envelope_bounds(key, document_bytes);
        envelope_format(key, key_format);
        Totals totals;
        const auto f = scan_value(key.document, "EVK1", true, totals);
        static_cast<void>(common(f));
        shape(f, true);
        ExactValuationKeyFacts facts{
            {std::string(f.money), std::string(f.currency)}, std::string(f.resolution), {}};
        if (f.basis == Basis::snapshot)
            facts.snapshot_ref.emplace(f.snapshot);
        return facts;
    } catch (const std::bad_alloc &) {
        fail(Error::allocation_failure);
    }
}

// SC l.132-141: borrows the legacy decimal; never copies or rewrites the record.
Exact interpret_legacy_effective_rate(const HistoricalValuation &value) {
    try {
        auto rate = decimal(value.effective_rate_decimal, Error::unusable_legacy_valuation);
        if (rate <= 0)
            fail(Error::unusable_legacy_valuation);
        return rate;
    } catch (const std::bad_alloc &) {
        fail(Error::allocation_failure);
    }
}
} // namespace subathon::core
