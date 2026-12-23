// SPDX-License-Identifier: GPL-3.0-or-later
#include <boost/multiprecision/cpp_int.hpp>
#include <stdexcept>
#include <subathon/core/historical_display.hpp>
#include <utility>

namespace subathon::core {
namespace {
using boost::multiprecision::cpp_int;
constexpr RateSnapshotLimits limits;

void identifier(std::string_view key, std::size_t maximum) {
    if (key.size() > maximum)
        throw std::length_error("Display identifier too long");
    if (key.empty())
        throw std::invalid_argument("Empty display identifier");
}

void validate_day(std::optional<DisplayDay> day) {
    if (day && !day->ok())
        throw std::invalid_argument("Invalid display day");
}

struct ParsedInput {
    Exact amount;
    std::optional<Exact> manual_rate;
};

// Snapshots and observations already carry the model's admission bounds. Check
// all new inputs before selection, even if identity will win.
ParsedInput preflight(const DisplayInput &input) {
    ParsedInput parsed{make_rate_money(input.original).data().value, std::nullopt};
    validate_day(input.amount_day);
    if (input.historical) {
        validate_day(input.historical->requested_day);
        validate_day(input.historical->returned_day);
    }
    if (input.manual) {
        const auto &manual = *input.manual;
        validate_day(manual.effective_day);
        identifier(manual.actor_ref, limits.reference_bytes);
        identifier(manual.quote.from_currency, limits.currency_bytes);
        identifier(manual.quote.to_currency, limits.currency_bytes);
        try {
            parsed.manual_rate = parse_positive_rate(manual.quote.original_decimal).value();
        } catch (const std::invalid_argument &) {
            // Only a needed manual offer fails for syntax or sign. Length errors propagate.
        }
    }
    return parsed;
}

std::optional<Exact> captured_rate(const EffectiveRateSnapshotData &snapshot, std::string_view from,
                                   std::string_view to) {
    for (const auto &component : snapshot.components) {
        const Exact *source = nullptr;
        const Exact *target = nullptr;
        for (const auto &member : component.members) {
            if (member.currency == from)
                source = &member.weight;
            if (member.currency == to)
                target = &member.weight;
        }
        if (source && target)
            return Exact(*target / *source);
        if (source || target)
            break; // Components are disjoint.
    }
    return std::nullopt;
}

std::optional<DisplayGap> use_history(DisplayRow &row, const HistoricalOffer &offer,
                                      DisplayDay today, std::string_view target) {
    if (!row.amount_day)
        return DisplayGap::unknown_amount_day;
    if (*row.amount_day >= today)
        return DisplayGap::amount_not_past;
    if (!offer.requested_day)
        return DisplayGap::unknown_request_day;
    if (offer.requested_day != row.amount_day)
        return DisplayGap::request_mismatch;
    if (!offer.returned_day)
        return DisplayGap::unknown_returned_day;

    using std::chrono::sys_days;
    const auto age = sys_days{*row.amount_day} - sys_days{*offer.returned_day};
    if (age < std::chrono::days::zero())
        return DisplayGap::later_rate;
    if (age > maximum_historical_lookback)
        return DisplayGap::too_old;

    const auto &data = offer.observation.get().data();
    if (data.quotes.empty())
        return DisplayGap::no_common_base;
    const auto &base = data.quotes.front().from_currency;
    const Exact one{1};
    const Exact *from = row.original.currency == base ? &one : nullptr;
    const Exact *to = target == base ? &one : nullptr;
    std::vector<HistoricalQuote> legs;
    for (std::size_t i = 0; i < data.quotes.size(); ++i) {
        const auto &quote = data.quotes[i];
        if (quote.from_currency != base)
            return DisplayGap::no_common_base;
        if (quote.to_currency == base)
            continue; // Base identity uses no quote, even if a self quote exists.
        if (quote.to_currency == row.original.currency)
            from = &quote.rate.value();
        else if (quote.to_currency == target)
            to = &quote.rate.value();
        else
            continue;
        legs.push_back({i + 1, {base, quote.to_currency, quote.rate.original()}});
    }
    if (!from || !to)
        return DisplayGap::missing_leg;

    row.source = DisplaySource::historical;
    row.rate = *to / *from;
    row.evidence = HistoricalEvidence{*offer.requested_day, *offer.returned_day,
                                      *offer.returned_day < *offer.requested_day, data.context,
                                      std::move(legs)};
    return std::nullopt;
}

void select_rate(DisplayRow &row, const DisplayInput &input,
                 const std::optional<Exact> &manual_rate, DisplayDay today,
                 const std::string &target) {
    const auto &original = row.original.currency;
    if (original == target) {
        row.source = DisplaySource::identity;
        row.rate = Exact(1);
        return;
    }
    if (input.captured) {
        const auto &snapshot = input.captured->data();
        row.rate = captured_rate(snapshot, original, target);
        if (row.rate) {
            row.source = DisplaySource::stored;
            row.evidence = RatePairProvenance{snapshot.snapshot_ref, original, target};
            return;
        }
    }
    DisplayGap gap = DisplayGap::no_rate;
    if (input.historical) {
        const auto &offer = *input.historical;
        const auto failure = use_history(row, offer, today, target);
        if (!failure)
            return;
        gap = *failure;
        row.rejected_history = RejectedHistory{offer.requested_day, offer.returned_day, gap};
    }
    if (!input.manual) {
        row.unresolved = gap;
        return;
    }

    const auto &manual = *input.manual;
    if (!row.amount_day)
        row.unresolved = DisplayGap::unknown_amount_day;
    else if (*row.amount_day >= today)
        row.unresolved = DisplayGap::amount_not_past;
    else if (manual.effective_day != *row.amount_day)
        row.unresolved = DisplayGap::wrong_manual_day;
    else if (manual.quote.from_currency != original || manual.quote.to_currency != target)
        row.unresolved = DisplayGap::wrong_manual_pair;
    else if (!manual_rate)
        row.unresolved = DisplayGap::malformed_manual;
    else {
        row.source = DisplaySource::manual;
        row.rate = manual_rate;
        row.evidence = manual;
    }
}

// Each factor multiplying a numerator or denominator below is strictly positive.
bool product_fits(const cpp_int &value, const cpp_int &factor, const cpp_int &maximum) {
    return abs(value) <= maximum / factor;
}

bool add_to_subtotal(Exact &subtotal, const Exact &value) {
    // Form the 16384 one-bits without first constructing a 16385-bit integer.
    static const cpp_int high = cpp_int(1) << 16383;
    static const cpp_int maximum = high + cpp_int(high - 1);

    const cpp_int a = numerator(subtotal);
    const cpp_int b = denominator(subtotal);
    const cpp_int c = numerator(value);
    const cpp_int d = denominator(value);
    const cpp_int g = gcd(b, d);
    const cpp_int u = d / g;
    const cpp_int v = b / g;
    if (!product_fits(a, u, maximum) || !product_fits(c, v, maximum))
        return false;
    const cpp_int left = a * u;
    const cpp_int right = c * v;
    if ((left < 0) == (right < 0) && abs(left) > maximum - abs(right))
        return false;
    const cpp_int sum = left + right;

    // The inputs are reduced. Only factors of g can still cancel.
    const cpp_int h = gcd(cpp_int(abs(sum)), g);
    const cpp_int reduced = d / h;
    if (!product_fits(v, reduced, maximum))
        return false;
    subtotal = Exact(cpp_int(sum / h), cpp_int(v * reduced));
    return true;
}
} // namespace

DisplayReport convert_historical_display(std::string_view reporting_currency, DisplayDay today,
                                         std::span<const DisplayInput> inputs) {
    if (inputs.size() > 1024)
        throw std::length_error("Too many display rows");
    identifier(reporting_currency, limits.currency_bytes);
    validate_day(today);
    std::vector<ParsedInput> parsed;
    parsed.reserve(inputs.size());
    for (const auto &input : inputs)
        parsed.push_back(preflight(input));

    DisplayReport report;
    report.reporting_currency = reporting_currency;
    report.rows.reserve(inputs.size());
    report.subtotal = Exact(0);
    bool any_resolved = false;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        const auto &input = inputs[i];
        auto &row = report.rows.emplace_back();
        row.original = input.original;
        row.amount_day = input.amount_day;
        select_rate(row, input, parsed[i].manual_rate, today, report.reporting_currency);
        if (!row.rate) {
            report.partial = true;
            continue;
        }

        // Decimal components fit 1701 bits, admitted weights 4096. Even before
        // reduction the ratio fits 8192 bits and its product with money 9893.
        row.value = parsed[i].amount * *row.rate;
        any_resolved = true;
        if (report.subtotal && !add_to_subtotal(*report.subtotal, *row.value)) {
            report.subtotal.reset();
            report.subtotal_absence = SubtotalAbsence::arithmetic_limit;
        }
    }
    if (!any_resolved && !inputs.empty()) {
        report.subtotal.reset();
        report.subtotal_absence = SubtotalAbsence::no_converted_rows;
    }
    return report;
}
} // namespace subathon::core
