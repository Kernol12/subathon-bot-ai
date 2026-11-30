// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/server/rule_chain_state.hpp>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

namespace subathon::server::rule_chain_state::testing {
// Acceptance-only seam, owner thread, idle writer. It edits a closed store to
// model inputs that DB-01 or the owner never produce, so tests pin no private
// SQL (PR #938 closing review: C41/C42 need constructed stores).
enum class Corruption {
    ordinal_gap,             // C5
    undecodable_pass,        // C5
    missing_capture,         // C5
    drop_root,               // C6: every chain row of the root goes; receipt and operation stay
    second_pass,             // C14: a second event_pass unit for an acknowledged anchor
    oversized_configuration, // C16: a _configurations document of configuration_bytes + 1
    oversized_capture,       // A1: a _captures document of capture_bound + 1 bytes
    hide_unit,               // C41: the anchor's committed unit is absent at the reset
    reveal_unit,             // C41: the hidden unit row is present again
    closure_rolled_back,     // C42: closure kind 0 for the anchor's open attempt
    foreign_digest,          // C36: binds the anchor's next child receipt digest to another tuple
};
class ChainStoreAccess final {
  public:
    [[nodiscard]] static ChainRefusal apply(SqliteWriter &, const chain::ChainKey &,
                                            const std::string &anchor, Corruption);
    // Arms `fault` for the next §5 unit transaction (the one that writes its _units row),
    // installed after that unit's attempt is acknowledged; no attempt, read or closure
    // work item consumes it (T776-1, T776-14).
    [[nodiscard]] static ChainRefusal arm_unit_fault(RuleChainHost &,
                                                     server::testing::WorkControlFault);
    // Makes the next §5 unit transaction execute a failing SQL statement after its attempt
    // is acknowledged, so that transaction rolls back; preflight reads are unaffected
    // (V776T-2).
    [[nodiscard]] static ChainRefusal fail_next_unit(RuleChainHost &);
    // Arms `fault` for the first transaction of the next operator decision or reset that
    // writes its target closure, its cancellation unit or that unit's attempt, or its
    // applied _cancellations row; an audit-only transaction does not consume it. A split
    // decision then leaves rows missing in either order, so C43 fails (T776-15, V776T-1).
    [[nodiscard]] static ChainRefusal arm_decision_fault(RuleChainHost &,
                                                         server::testing::WorkControlFault);
};
} // namespace subathon::server::rule_chain_state::testing
