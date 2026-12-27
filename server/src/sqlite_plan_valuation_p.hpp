// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <optional>
#include <string>
#include <subathon/server/sqlite_application_plans.hpp>

// RATES-009 (#553): the exact valuation of a plan revision as the plan store admits,
// measures and compares it (exact-valuation-storage-v1 §§4, 6 and 7, "SC"). No SQL.
namespace subathon::server::plan_valuation {
// Fixed bounds of the stored cells (SC §4); a configured field limit may be narrower.
inline constexpr qsizetype reference_bytes = 256;
inline constexpr qsizetype key_bytes = 65536;
inline constexpr qsizetype snapshot_bytes = 32768;

// The rows of one exact value: the EVK1 cells and, iff snapshot basis, its shared row.
struct SnapshotRow {
    QByteArray snapshot_ref, format_ref, document;
};
struct ExactRow {
    QByteArray format_ref, document;
    std::optional<SnapshotRow> snapshot;
};

// Exact money and resolution equal the event and the captured contribution (SC §7).
[[nodiscard]] bool projects(const core::PlanCapture &captured, const core::ReceiptMoney &money,
                            const std::string &resolution_ref);

// Input stage right after invalid_valuation: size of the whole candidate, documents and
// field budgets, then the projection. Throws SqlitePlanInputFailure; absent for a
// revision without an exact value, which it does not limit.
[[nodiscard]] std::optional<ExactRow> admit(const std::string &plan_ref,
                                            const core::CapturedPlanRevision &r,
                                            const SqlitePlanLimits &limits);

// How a codec refusal of stored bytes reads as a storage reason (SC §7).
[[nodiscard]] SqlitePlanStorageReason stored_reason(core::ExactValuationError error);

// Logical size of one owned exact-containing value (SC §4 l.220-226): at most 1 MiB and
// 8192 items. Every hydrated copy counts, also of a shared snapshot. A full result is
// a vector of revisions, so each of them is an item too.
class Size {
  public:
    Size(const std::string &plan_ref, bool full_result);
    // False as soon as the value with this revision is over a limit.
    [[nodiscard]] bool add(const core::CapturedPlanRevision &r);

  private:
    std::size_t bytes_{0}, items_{0};
    bool full_result_;
};
} // namespace subathon::server::plan_valuation
