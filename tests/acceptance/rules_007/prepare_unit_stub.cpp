// SPDX-License-Identifier: GPL-3.0-or-later
// Tests-stage placeholder compiled only into the RULES-007 core runner. The
// implementation adds prepare_unit to core/src/rule_chain.cpp and removes this file.
#include <subathon/core/rule_chain.hpp>

namespace subathon::core::rule_chain {
UnitResult prepare_unit(const Unit &, const std::optional<RuleStagedPass> &) {
    throw RuleChainNotImplemented{};
}
} // namespace subathon::core::rule_chain
