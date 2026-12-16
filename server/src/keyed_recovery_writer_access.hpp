// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #1252: separately admitted atomic recovery work limits (STORAGE-003 r3 l.241-242, advisor
// rulings 1252.1 to 1252.3). The contract is this header plus the case table in the #1252 PR.

#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::detail {

// One keyed-recovery work's increment. The work has one meter, as any work: each cumulative
// counter is sized as the open() limit plus the increment, and every statement of the work,
// its ordinary parts (hold, checkpoint, bundle, audit) and its recovery parts alike, draws on
// that same counter. The meter lives only in the work's own SqliteWorkState. Statement width
// and the pending-work count stay at the open() limits. The session readers
// IntakeRecoveryWriterAccess::limits and ::remaining report the summed limits and the
// remaining counters of the work.
struct RecoveryWorkIncrement {
    qsizetype statements;         // added to statements_per_batch
    qsizetype bound_value_bytes;  // added to bound_value_bytes
    qsizetype result_rows;        // added to result_rows
    qsizetype result_value_bytes; // added to result_value_bytes
};

// Fixed caps on the increment: the v22 evidence shape (sqlite_v22_catalog.cpp, subathon_clock_
// evidence) at its DDL maxima, holding the keyed record (16,781,316 bytes) and the original #181
// input (8,388,608 bytes) as 97 kind-7 page rows plus one kind-1 episode row, each inserted and
// read back once. Readback selectors are assumed to bind nothing; #835 charges its actual
// selectors and framing within these caps. Cells are charged through the 8-byte per-value
// charge of the byte counters; there is no separate cell counter. #835 computes its exact
// increment from its sealed layout and must stay within these caps; a layout needing more is a
// change to this header.
//
// Text (advisor 1252.3):
// Each work statement that passes the meter is subject to the `open()` accounted UTF-8 width.
// The sum of those accounted widths is bounded by the effective attempt limit times that width.
// Guard overhead and framework transaction controls follow the existing writer rules. There is
// no separate cumulative text limit for ordinary work.
// A guarded statement's own guard text is excluded from its accounted width, and framework
// BEGIN, COMMIT and ROLLBACK are excluded from the attempt count.
inline constexpr RecoveryWorkIncrement recovery_work_increment_caps{196, 27'459'668, 98,
                                                                    27'459'668};

namespace testing {
class KeyedRecoveryWriterFixture;
}
class KeyedRecoveryStore;
// The only admission of a keyed-recovery work. SqliteWriter befriends this class, which calls
// into it; this class befriends the testing fixture and #835's keyed recovery store
// (keyed_recovery_store.hpp). SqliteWriter::enqueue_work and run_idle_owner_work keep the open()
// limits.
class KeyedRecoveryWriterAccess final {
    // Admits one work as SqliteWriter::enqueue_work does, with the same refusals in the same
    // order: wrong_thread, busy, shutting_down, not_open, invalid_work, queue_full. The
    // increment is checked with the request validation, so its refusal is invalid_work and
    // precedes queue_full: a field that is negative, above its cap, or whose sum with the
    // matching open() limit exceeds the qsizetype maximum (refused, never saturated). A refused
    // work is not queued, and neither it nor its completion runs. The admitted work's limits
    // are captured on admission.
    // An overage gives resource_limit (statements, width, bound bytes) or result_limit (result
    // rows, result bytes). After a confirmed rollback the outcome is rolled_back; a rollback
    // that cannot be confirmed gives outcome_unknown with uncertain_outcome and fail-closes the
    // writer (writer-transactions-v1.md, completion outcome matrix), as for any work.
    // For #835: meter_review clamps each remaining counter independently to its Review ceiling
    // and applies the existing Review-specific allowances. #835 accounts for the resulting
    // counters if it enters that meter.
    static StorageError enqueue(SqliteWriter &, RecoveryWorkIncrement, SqliteWriter::Work,
                                SqliteWriter::WorkCompletion);
    friend class testing::KeyedRecoveryWriterFixture;
    friend class KeyedRecoveryStore;
};

} // namespace subathon::server::detail
