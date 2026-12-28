// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1957: the rates that the receipt of a tip in the file currency froze only for rule amounts in
// another currency. They are one unlinked arrival context with the RSV1 bytes, under the prefix and
// the digest of these bytes. The identity valuation of the tip names it as its snapshot.
#include "intake_recovery_writer_access.hpp"

#include <QCryptographicHash>
#include <optional>
#include <string>
#include <subathon/core/application_plan.hpp>
#include <subathon/core/valuation_snapshot_codec.hpp>
#include <subathon/server/sqlite_rate_overrides.hpp>

namespace subathon::server::detail {
// What must remain before each read of the lookup. The read itself takes at most 2 statements, 4
// rows and 0.3 MB. Then the table and the rest of the receipt take 55 statements and 37 rows
// (measured), each with documents of at most 64 KiB. About twice the counts, and 4 MiB each.
inline constexpr IntakeRecoveryRemaining comparison_reserve{.statements = 128,
                                                            .bound_bytes = 4 * 1024 * 1024,
                                                            .result_rows = 128,
                                                            .result_bytes = 4 * 1024 * 1024};

inline std::string comparison_key(std::string_view document) {
    return "tip-fx:" + QCryptographicHash::hash(QByteArrayView(document.data(), document.size()),
                                                QCryptographicHash::Sha256)
                           .toHex()
                           .toStdString();
}

// Whether the valuation is the rate 1 of the original money under the evidence policy, with any
// snapshot reference.
inline bool comparison_identity(const core::PlanValuation &valuation,
                                const core::ContributionConditions &conditions) {
    const auto &kept = valuation.historical;
    const auto &value = conditions.valuation;
    const auto &policy = conditions.evidence_admission.policy_ref;
    return kept && valuation.state == core::PlanValuationState::resolved && !valuation.exact &&
           value.monetary && !value.missing_rate && value.original_money &&
           value.resolution_ref == policy &&
           *kept == core::HistoricalValuation{policy,
                                              *value.original_money,
                                              value.original_money->currency,
                                              "1",
                                              {},
                                              kept->snapshot_ref,
                                              {},
                                              {},
                                              {},
                                              {}};
}

// Whether a tip in the file currency needs its frozen rates. Only a sound identity that names the
// evidence policy as its snapshot has none. A tip without a value or with an exact one is no such
// tip.
inline bool comparison_required(const core::PlanValuation &valuation,
                                const core::ContributionConditions &conditions) {
    return valuation.historical &&
           !(comparison_identity(valuation, conditions) &&
             valuation.historical->snapshot_ref == conditions.evidence_admission.policy_ref);
}

// The frozen rates under this key. A missing, foreign or changed document gives none, so it stops
// only its own tip. It never throws for the content of the row.
inline std::optional<core::EffectiveRateSnapshot> comparison_rates(const SqliteWorkSession &session,
                                                                   const std::string &key) {
    const auto rows = session.execute(
        {"SELECT document FROM main.subathon_retained_contexts WHERE reference=? AND "
         "configuration_ref IS NULL AND typeof(document)='blob' AND length(document) BETWEEN 4 AND "
         "32768",
         {QByteArray::fromStdString(key)}});
    if (rows.size() != 1)
        return {};
    const auto document = rows.front().front().toByteArray().toStdString();
    if (comparison_key(document) != key)
        return {};
    try {
        return core::decode_valuation_snapshot(core::valuation_snapshot_format_ref, document);
    } catch (const core::ExactValuationFailure &failure) {
        if (failure.code() == core::ExactValuationError::allocation_failure)
            throw;
        return {};
    }
}

// The verified rates in force like SqliteRateOverrideUnit::head(), but refused with resource_limit
// as soon as less than `reserve` remains of the budgets of this writer work.
[[nodiscard]] RateRevisionResult comparison_head(const SqliteWorkSession &session,
                                                 const IntakeRecoveryRemaining &reserve);
} // namespace subathon::server::detail
