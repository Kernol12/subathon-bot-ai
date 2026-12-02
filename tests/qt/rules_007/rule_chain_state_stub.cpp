// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only placeholders for the members that part (c) RULES-009 (#1027: resets, replays,
// cancellations and the decision fault) still owes, compiled only into the RULES-007 test targets
// (776.86). Every entry answers its typed not_implemented. The host, the seam entries and RULES-008
// b2's Recovery review and operator decisions are server/src (rule_chain_host.cpp,
// rule_chain_store_access.cpp). RULES-009 replaces these entries and removes this file.
#include "fakes.hpp"

#include <subathon/server/testing/rule_chain_state_access.hpp>

namespace subathon::server::rule_chain_state {
ChainRefusal RuleChainHost::apply_reset_cancellation(const chain::ChainKey &, const std::string &,
                                                     const Decision &) {
    return ChainRefusal::not_implemented;
}
ChainRefusal RuleChainHost::record_reset(const ResetDecision &) {
    return ChainRefusal::not_implemented;
}
ChainRefusal RuleChainHost::record_replay(const std::string &, const std::string &,
                                          const Decision &) {
    return ChainRefusal::not_implemented;
}

namespace testing {
ChainRefusal ChainStoreAccess::arm_decision_fault(RuleChainHost &,
                                                  server::testing::WorkControlFault) {
    return ChainRefusal::not_implemented;
}
} // namespace testing
} // namespace subathon::server::rule_chain_state
