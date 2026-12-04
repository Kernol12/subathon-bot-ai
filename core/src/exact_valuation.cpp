// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdexcept>
#include <subathon/core/exact_valuation.hpp>

// RATES-009 Stage 1 stub: every behaviour is intentionally unimplemented until
// the reviewed baseline has observed red. The sentinel is not an
// ExactValuationFailure, so refusal rows cannot pass by accident.
namespace subathon::core {
namespace {
[[noreturn]] void not_implemented() {
    throw std::logic_error("RATES-009 exact valuation is intentionally unimplemented");
}
} // namespace

bool ExactRetainedValuation::operator==(const ExactRetainedValuation &) const noexcept {
    return false; // Not-implemented outcome; noexcept forbids the sentinel.
}

ExactRetainedValuation make_exact_retained_valuation(const ExactRetainedValuationInput &) {
    not_implemented();
}

ExactValuationDocument encode_exact_retained_valuation(const ExactRetainedValuation &) {
    not_implemented();
}

ExactRetainedValuation decode_exact_retained_valuation(const ExactValuationDocument &) {
    not_implemented();
}

Exact interpret_legacy_effective_rate(const HistoricalValuation &) { not_implemented(); }
} // namespace subathon::core
