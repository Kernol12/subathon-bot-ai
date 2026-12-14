// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-008c (#1121) tests stage: a stub that compiles and throws. The implementation follows
// the reviewed tests.
#include <stdexcept>
#include <subathon/server/rule_action_owner.hpp>

namespace subathon::server {
namespace {
[[noreturn]] void unimplemented() {
    throw std::logic_error("ServerFileRuleActions is not implemented yet (#1121 tests stage)");
}
} // namespace

struct ServerFileRuleActions::Ledger {};

ServerFileRuleActions::ServerFileRuleActions(const ServerFileResolution &resolution,
                                             RuleCreditClock &clock)
    : resolution_(resolution), clock_(clock) {}
ServerFileRuleActions::~ServerFileRuleActions() = default;
core::RuleOwnerResult ServerFileRuleActions::apply(const SqliteWorkSession &,
                                                   const rule_chain_state::ActionRequest &) {
    unimplemented();
}
std::vector<std::string> ServerFileRuleActions::modifiers(const SqliteWorkSession &) {
    unimplemented();
}
void ServerFileRuleActions::dispatch(const std::string &) { unimplemented(); }
std::optional<std::vector<rule_chain_state::UndispatchedJob>>
ServerFileRuleActions::undispatched(const SqliteWorkSession &) {
    unimplemented();
}
core::RuleGate ServerFileRuleActions::execution(const core::RuleBoundAction &, std::string_view) {
    unimplemented();
}
bool ServerFileRuleActions::checks_target() const { unimplemented(); }
bool ServerFileRuleActions::valid_target(const core::RuleBoundAction &) { unimplemented(); }
core::RuleCapability ServerFileRuleActions::capability(const core::RuleBoundAction &) {
    unimplemented();
}
void ServerFileRuleActions::begin_unit(const SqliteWorkSession &) { unimplemented(); }
rule_chain_state::UnitEffects ServerFileRuleActions::unit_effects(const SqliteWorkSession &) {
    unimplemented();
}

} // namespace subathon::server
