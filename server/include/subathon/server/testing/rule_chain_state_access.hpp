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
    // Arms `fault` for the next transaction that writes a _units row, and for no other
    // work item (attempt, read or closure). For a §5 unit it is installed after the
    // unit's attempt is acknowledged. A decision or reset that writes its attempt with
    // its cancellation unit consumes it in that one transaction (T776-1, T776-14).
    [[nodiscard]] static ChainRefusal arm_unit_fault(RuleChainHost &,
                                                     server::testing::WorkControlFault);
};
} // namespace subathon::server::rule_chain_state::testing
