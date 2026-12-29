// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "connector_intake_owner_p.hpp"
#include <subathon/server/rule_intake_handover.hpp>

namespace subathon::server::connector_intake::owner {
// A keyed read for exact redelivery or host recovery, never a history sweep.
enum class Credit { absent, committed, inconsistent };
Credit credit_for(const SqliteWorkSession &, core::ReceiptId, const QByteArray &installation);
void run_live(const ChainPtr &, Item, rule_intake::Capture);
IntakeResult advance_rule(const SqliteWorkContext &, const IntakeOwner &);
} // namespace subathon::server::connector_intake::owner

namespace subathon::server::rule_intake {
// A receipt is globally unique within this installation, including across restarts.
inline std::string root(core::ReceiptId id) { return "rule-intake:" + std::to_string(id.value); }
inline std::string context(core::ReceiptId id) { return root(id) + "/arrival"; }
inline std::string plan(core::ReceiptId id) { return root(id) + "/plan"; }
// #1967: the resolution of a rate that the owner entered by hand for this tip.
inline std::string manual(core::ReceiptId id) { return root(id) + "/manual"; }

// #1576: the state of a tip that waits for a rate, with the resolution of its value. False if it
// does not wait, or if the value is of other money.
inline bool resolve(core::ContributionState &state, const core::ReceiptMoney &money,
                    const std::string &resolution) {
    auto &held = state.conditions.valuation;
    if (!held.monetary || held.original_money != money || held.resolution_ref)
        return false;
    held.missing_rate = false;
    held.resolution_ref = resolution;
    return true;
}
inline bool resolve(core::ContributionState &state, const core::PlanValuation &value) {
    return value.exact &&
           resolve(state, value.exact->data().original_money, value.exact->data().resolution_ref);
}
// Revision 2 of its plan: revision 1 with this value, its state and the audit of the owner. Empty
// if revision 1 does not wait for a rate.
inline std::optional<core::CapturedPlanRevision> valued(core::CapturedPlanRevision first,
                                                        const core::PlanValuation &value,
                                                        core::PlanOverrideDecision audit) {
    auto &captured = first.captured;
    if (first.revision != 1 || first.parent_revision || first.override_decision ||
        captured.valuation != core::PlanValuation{} || !resolve(captured.contribution_state, value))
        return {};
    first.revision = 2;
    first.parent_revision = 1;
    first.override_decision = std::move(audit);
    captured.valuation = value;
    return first;
}
} // namespace subathon::server::rule_intake
