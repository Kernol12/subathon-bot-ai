// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>
#include <subathon/core/exact_valuation.hpp>
#include <utility>

namespace subathon::core::exact_valuation_detail {
// What an EVK1 key states by itself; the snapshot key for a snapshot basis only.
struct ExactValuationKeyFacts {
    ReceiptMoney original_money;
    std::string resolution_ref;
    std::optional<std::string> snapshot_ref;
};
// EVK1 ("subathon.internal.exact-valuation-key.v1") for the pure server helpers in
// server/retained_exact_valuation.hpp. Same stages as ERV1; see exact_valuation.cpp.
struct ExactValuationKeyCodec {
    // The EVK1 key and, for a snapshot basis only, the RSV1 document it names.
    [[nodiscard]] static std::pair<ExactValuationDocument, std::optional<ExactValuationDocument>>
    encode(const ExactRetainedValuation &value);
    // `snapshot` is the supplied RSV1 envelope, or null when none is supplied.
    [[nodiscard]] static ExactRetainedValuation decode(const ExactValuationDocument &key,
                                                       const ExactValuationDocument *snapshot);
    // The same stages for a key alone, up to its basis shape: bounded audits, which do
    // not certify the rate or the snapshot body.
    [[nodiscard]] static ExactValuationKeyFacts inspect(const ExactValuationDocument &key);
};
} // namespace subathon::core::exact_valuation_detail
