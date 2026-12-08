// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// #1252: separately admitted atomic recovery work limits (STORAGE-003 r3 l.241-242, advisor
// 1252.1). The contract is this header plus the case table in the #1252 PR.

#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::detail {

// One keyed-recovery work's increment. The work keeps the writer's open() limits for its
// ordinary parts (hold, checkpoint, bundle and audit) and adds these amounts to the matching
// cumulative counters of its own SqliteWorkState only. Statement width and the pending-work
// count stay at the open() limits.
struct RecoveryWorkIncrement {
    qsizetype statements;         // added to statements_per_batch
    qsizetype bound_value_bytes;  // added to bound_value_bytes
    qsizetype result_rows;        // added to result_rows
    qsizetype result_value_bytes; // added to result_value_bytes
};

// Fixed caps on the increment: the v22 evidence shape (sqlite_v22_catalog.cpp, subathon_clock_
// evidence) at its DDL maxima, holding the keyed record (16,781,316 bytes) and the original #181
// input (8,388,608 bytes) as 97 kind-7 page rows plus one kind-1 episode row, each inserted and
// read back once. Cells are charged through the 8-byte per-value charge of the byte counters;
// there is no separate cell counter. #835 computes its exact increment from its sealed layout
// and must stay within these caps; a layout needing more is a change to this header.
inline constexpr RecoveryWorkIncrement recovery_work_increment_caps{196, 27'459'668, 98,
                                                                    27'459'668};

namespace testing {
class KeyedRecoveryWriterFixture;
}
// The only admission of a keyed-recovery work. Friends only: #835 adds its keyed recovery
// store; tests reach it through the testing fixture. SqliteWriter::enqueue_work and
// run_idle_owner_work keep the open() limits.
class KeyedRecoveryWriterAccess final {
    // Admits one work as SqliteWriter::enqueue_work does, with the same refusals in the same
    // order: wrong_thread, busy, shutting_down, not_open, invalid_work, queue_full. invalid_work
    // also covers an increment with a negative field or a field above its cap; a refused work
    // is not queued and its completion never runs. The admitted work's limits are the open()
    // limits plus the increment, captured on admission; a sum above the qsizetype maximum
    // saturates. An overage gives resource_limit (statements, width, bound bytes) or
    // result_limit (result rows, result bytes) with known rollback, as for any work.
    static StorageError enqueue(SqliteWriter &, RecoveryWorkIncrement, SqliteWriter::Work,
                                SqliteWriter::WorkCompletion);
    friend class testing::KeyedRecoveryWriterFixture;
};

} // namespace subathon::server::detail
