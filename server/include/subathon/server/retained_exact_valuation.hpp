// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <optional>
#include <subathon/core/exact_valuation.hpp>

namespace subathon::server {
// RATES-009 Stage 1. Isolated typed EVK1 codec helpers (exact-valuation-storage-v1
// §5 l.356-381). Pure: no SQL, authority or lookup. The key-only EVK1 form is
// never a public owned valuation; decoding always yields a hydrated value.
struct RetainedExactValuationDocument {
    core::ExactValuationDocument value;                   // EVK1 format, owned
    std::optional<core::ExactValuationDocument> snapshot; // RSV1 iff basis snapshot
};

// "subathon.internal.exact-valuation-key.v1", document EVK1: the ERV1 common
// fields and identity/manual alternatives; snapshot basis is U8(1)+B(snapshot_ref)
// with the RSV1 document returned separately.
[[nodiscard]] RetainedExactValuationDocument
encode_retained_exact_valuation(const core::ExactRetainedValuation &value);

// Same §7 front end as ERV1. After the fitting EVK1 scan and common semantics:
// a snapshot basis without a supplied snapshot is missing_target; a supplied
// snapshot whose identity differs from the key is identity_conflict. Combined
// codec input/output B <= 131072, I <= 8192.
[[nodiscard]] core::ExactRetainedValuation
decode_retained_exact_valuation(const RetainedExactValuationDocument &document);

// The facts of an EVK1 key without its snapshot, for bounded audits of rows that are
// not hydrated (§6 l.474-481). Fixed bounds, format, scan, common semantics and basis
// shape only: it certifies neither the rate nor the snapshot.
struct RetainedExactValuationKey {
    core::ReceiptMoney original_money;
    std::string resolution_ref;
    std::optional<std::string> snapshot_ref; // iff basis snapshot
};
[[nodiscard]] RetainedExactValuationKey
inspect_retained_exact_valuation(const core::ExactValuationDocument &key);
} // namespace subathon::server
