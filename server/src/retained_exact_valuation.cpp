// SPDX-License-Identifier: GPL-3.0-or-later
#include "exact_valuation_key.hpp"

#include <subathon/server/retained_exact_valuation.hpp>
#include <utility>

// RATES-009: thin typed wrappers. The EVK1 grammar, stage order and hydration are
// the core pipeline's (core/src/exact_valuation.cpp), shared with ERV1.
namespace subathon::server {
using Codec = core::exact_valuation_detail::ExactValuationKeyCodec;

RetainedExactValuationDocument
encode_retained_exact_valuation(const core::ExactRetainedValuation &value) {
    auto [key, snapshot] = Codec::encode(value);
    return {std::move(key), std::move(snapshot)};
}

core::ExactRetainedValuation
decode_retained_exact_valuation(const RetainedExactValuationDocument &document) {
    return Codec::decode(document.value, document.snapshot ? &*document.snapshot : nullptr);
}

RetainedExactValuationKey
inspect_retained_exact_valuation(const core::ExactValuationDocument &key) {
    auto facts = Codec::inspect(key);
    return {std::move(facts.original_money), std::move(facts.resolution_ref),
            std::move(facts.snapshot_ref)};
}
} // namespace subathon::server
