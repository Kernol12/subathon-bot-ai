// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only placeholders for parts (b) RULES-008 and (c) RULES-009 (776.86, 776.93), compiled
// only into the RULES-007 test targets. Every entry answers its typed not_implemented. Part (a)'s
// members (the state, advance and start) are server/src/rule_chain_host.cpp; parts (b) and (c)
// replace the rest and remove this file. rule_configuration_document_limit() is API-036's (#944).
#include "fakes.hpp"

#include <subathon/server/testing/rule_chain_state_access.hpp>

namespace subathon::server::rule_chain_state {
Turn RuleChainHost::step() { return {TurnOutcome::stopped, {}, {}}; }
chain::OwnerSelection RuleChainHost::select(core::ReceiptId) const { return chain::Unavailable{}; }
std::optional<ChainRows> RuleChainHost::rows(const chain::ChainKey &) const { return {}; }
ChainRefusal RuleChainHost::load(const chain::ChainKey &) const {
    return ChainRefusal::not_implemented;
}
std::vector<chain::ChainKey> RuleChainHost::open_chains() const { return {}; }
std::vector<HeldItem> RuleChainHost::review() const { return {}; }
std::vector<Notice> RuleChainHost::notices() const { return {}; }
std::vector<Audit> RuleChainHost::audits() const { return {}; }
chain::BeginDisposition RuleChainHost::begin_disposition(const chain::ChainKey &,
                                                         const std::string &) const {
    return chain::BeginDisposition::history_unavailable;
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
void RuleChainHost::capacity_reported() {}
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
ChainRefusal ChainStoreAccess::apply(SqliteWriter &, const chain::ChainKey &, const std::string &,
                                     Corruption) {
    return ChainRefusal::not_implemented;
}
ChainRefusal ChainStoreAccess::arm_unit_fault(RuleChainHost &, server::testing::WorkControlFault) {
    return ChainRefusal::not_implemented;
}
ChainRefusal ChainStoreAccess::fail_next_unit(RuleChainHost &) {
    return ChainRefusal::not_implemented;
}
ChainRefusal ChainStoreAccess::arm_decision_fault(RuleChainHost &,
                                                  server::testing::WorkControlFault) {
    return ChainRefusal::not_implemented;
}
} // namespace testing
} // namespace subathon::server::rule_chain_state
