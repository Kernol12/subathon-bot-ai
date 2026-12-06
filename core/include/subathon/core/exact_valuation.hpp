// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <subathon/core/rate_snapshot.hpp>
// Owner decision 74A / advisor 553.1 Q7: the shipped RSV1 codec supplies
// ExactValuationDocument, ExactValuationError, ExactValuationFailure and the
// snapshot encode/decode pair. Nothing from it is redeclared here.
#include <subathon/core/valuation_snapshot_codec.hpp>
#include <utility>
#include <variant>

namespace subathon::core {
// RATES-009 Stage 1. Contract: docs/contracts/exact-valuation-storage-v1.md §§2-5, 7
// (revision 1) and the logical bridge docs/contracts/exact-retained-valuations-v1.md.
// Input DTO construction is inert. Every factory/codec failure is
// ExactValuationFailure with the §7 reason; no message carries input bytes.

// Equal currency bytes, rate exactly 1/1, no snapshot or manual fields.
struct IdentityValuationBasis {};
// Borrowed snapshot model; the factory admits it under the 24 KiB bridge profile.
struct SnapshotValuationInput {
    EffectiveRateSnapshotInput snapshot;
};
// One-off authorized rate for this contribution. The entered pair is the
// original/comparison pair in either direction; its decimal (or inverse) is N/D.
struct ManualValuationBasis {
    std::string entered_from_currency;
    std::string entered_to_currency;
    std::string original_decimal;
    std::string decision_ref;
    std::string actor_ref;
    std::string reason;
    std::optional<std::int64_t> recorded_at_utc_ms;
};
using ExactValuationBasisInput =
    std::variant<IdentityValuationBasis, SnapshotValuationInput, ManualValuationBasis>;

// N/D is the effective rate in units of comparison currency per ONE unit of
// original currency, as canonical positive coprime base-10 strings.
struct ExactRetainedValuationInput {
    std::string resolution_ref;
    ReceiptMoney original_money;
    std::string comparison_currency;
    std::string effective_numerator;
    std::string effective_denominator;
    ExactValuationBasisInput basis;
};

// Owned, validated snapshot that backs the pair (snapshot_ref, original, comparison).
struct SnapshotValuationBasis {
    EffectiveRateSnapshot snapshot;
};
using ExactValuationBasis =
    std::variant<IdentityValuationBasis, SnapshotValuationBasis, ManualValuationBasis>;

struct ExactRetainedValuationData {
    std::string resolution_ref;
    ReceiptMoney original_money;
    std::string comparison_currency;
    std::string effective_numerator;
    std::string effective_denominator;
    ExactValuationBasis basis;
};

namespace exact_valuation_detail {
// Core half of the server's EVK1 helpers (core/src/exact_valuation_key.hpp). Not a
// public API: it shares the ERV1 stages and builds the hydrated value.
struct ExactValuationKeyCodec;
} // namespace exact_valuation_detail

// Immutable admitted value. Only the factory and the ERV1/EVK1 decoders construct it.
class ExactRetainedValuation final {
  public:
    ExactRetainedValuation(const ExactRetainedValuation &) = default;
    ExactRetainedValuation(ExactRetainedValuation &&) = default;
    ExactRetainedValuation &operator=(const ExactRetainedValuation &) = default;
    ExactRetainedValuation &operator=(ExactRetainedValuation &&) = default;
    // Contract accessor; callers read N/D, money and basis only through it.
    [[nodiscard]] const ExactRetainedValuationData &data() const noexcept { return data_; }
    // Allocation-free structural equality of every owned leaf, including the
    // whole snapshot model, optional presence and source spellings (SC §2).
    // It invokes no codec, normalization or multiplication.
    [[nodiscard]] bool operator==(const ExactRetainedValuation &other) const noexcept;

  private:
    explicit ExactRetainedValuation(ExactRetainedValuationData data) : data_(std::move(data)) {}
    friend ExactRetainedValuation
    make_exact_retained_valuation(const ExactRetainedValuationInput &);
    friend ExactRetainedValuation decode_exact_retained_valuation(const ExactValuationDocument &);
    friend struct exact_valuation_detail::ExactValuationKeyCodec;
    ExactRetainedValuationData data_;
};

// Legacy decimal capture (application_plan.hpp). Forward-declared so that the
// later PlanValuation::exact member can include this header without a cycle.
struct HistoricalValuation;

// Stage order (SC §7 l.504-507): borrowed preflight (resource_limit), then
// reference, money and common rational semantics (invalid_reference,
// invalid_money, invalid_rate), basis shape (invalid_basis), snapshot/manual
// consistency (missing_pair, inconsistent_rate), output projection, construction
// (allocation_failure). Declaration order applies within a stage.
[[nodiscard]] ExactRetainedValuation
make_exact_retained_valuation(const ExactRetainedValuationInput &input);

// "subathon.internal.exact-valuation.v1", document ERV1 (SC §5). A snapshot basis
// embeds the complete RSV1 document. Preflights the exact framed size (snapshot
// document <= 32768, whole document <= 65536) before owning output.
[[nodiscard]] ExactValuationDocument
encode_exact_retained_valuation(const ExactRetainedValuation &value);

// Borrows the document. §7 codec order: format_ref <= 256 / document <= 65536
// (resource_limit), outer identity (unsupported_format, body not inspected), one
// forward scan where each declared length is checked before its body
// (resource_limit) and missing/bad/trailing bytes are malformed_document, then
// the factory's semantic stages on the fitting input.
[[nodiscard]] ExactRetainedValuation
decode_exact_retained_valuation(const ExactValuationDocument &document);

// Explicit mathematical adapter: parses the borrowed effective_rate_decimal with
// the exact decimal parser bounds and returns the reduced positive rate. Invalid
// or nonpositive spellings are unusable_legacy_valuation, parser admission
// refusal is resource_limit. Never mutates or rewrites the legacy record.
[[nodiscard]] Exact interpret_legacy_effective_rate(const HistoricalValuation &value);
} // namespace subathon::core
