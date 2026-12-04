// SPDX-License-Identifier: GPL-3.0-or-later
#include <stdexcept>
#include <subathon/server/retained_exact_valuation.hpp>

// RATES-009 Stage 1 stub: intentionally unimplemented until observed red.
namespace subathon::server {
namespace {
[[noreturn]] void not_implemented() {
    throw std::logic_error("RATES-009 retained exact valuation is intentionally unimplemented");
}
} // namespace

RetainedExactValuationDocument
encode_retained_exact_valuation(const core::ExactRetainedValuation &) {
    not_implemented();
}

core::ExactRetainedValuation
decode_retained_exact_valuation(const RetainedExactValuationDocument &) {
    not_implemented();
}
} // namespace subathon::server
