// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only placeholders for the members that RULES-008 sub-PR b2 (#1026: Recovery review and
// operator decisions) and part (c) RULES-009 (#1027: resets, replays, cancellations and the
// decision fault) still owe, compiled only into the RULES-007 test targets (776.86). Every entry
// answers its typed not_implemented. The host and the b1 seam entries are server/src
// (rule_chain_host.cpp, rule_chain_store_access.cpp). b2 and RULES-009 replace these entries
// and remove this file.
#include "fakes.hpp"

#include <subathon/server/testing/rule_chain_state_access.hpp>

namespace subathon::server::rule_chain_state {
std::optional<std::vector<HeldItem>> RuleChainHost::review() const {
    return std::vector<HeldItem>{};
}
ChainRefusal RuleChainHost::resume(const std::string &, const Decision &) {
    return ChainRefusal::not_implemented;
}
ChainRefusal RuleChainHost::end_chains(std::span<const chain::ChainKey>, const Decision &) {
    return ChainRefusal::not_implemented;
}
ChainRefusal RuleChainHost::apply_reset_cancellation(const chain::ChainKey &, const std::string &,
                                                     const Decision &) {
    return ChainRefusal::not_implemented;
}
ChainRefusal RuleChainHost::clear_marker(const std::string &, const Decision &) {
    return ChainRefusal::not_implemented;
}
ChainRefusal RuleChainHost::record_marker(const std::string &) {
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
