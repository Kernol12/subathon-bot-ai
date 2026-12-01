// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2, I1046-C1: the rule-simulator owned-byte budget charges settlement
// references "exactly as the evidence admission fields" (Correction 1).
#include "../acceptance/rules_005/fixture.hpp"

namespace {
using namespace rules_005;

ScenarioInputs payment(const RootBinding &r, const std::string &settlement_ref,
                       const std::string &evidence_ref = "eligible-policy") {
    const auto configuration = validate_rule_configuration(
        {"acct012", {}, {rule("award", Kind::payment_confirmed, {time("award-time", "1000")})}});
    auto in = inputs(100'000);
    add_root(in, r);
    auto capture = retain(
        r.event, configuration, Kind::payment_confirmed, "payment_confirmed",
        {RuleMoney{RuleMoneyField::source_amount, {"20", "EUR"}}, PaymentEvidence::confirmed},
        HistoricalValuation{"valuation", {"20", "EUR"}, "EUR", "1", {}, "snapshot", {}, {}, {},
                            {}});
    capture.eligibility.conditions.evidence_admission.policy_ref = evidence_ref;
    capture.eligibility.conditions.settlement_admission.policy_ref = settlement_ref;
    in.captures.push_back(std::move(capture));
    turn(in, "apply", event(r.event));
    return in;
}
} // namespace

// Control: the scenario completes, and an evidence policy_ref over the budget holds it.
TEST(Acct012SimulatorBudget, EvidenceRefOverBudgetHoldsAndScenarioIsValid) {
    const auto valid = replay("acct012-valid", payment(root(), ""));
    EXPECT_EQ(inspect_simulation(valid, limits).completion, Completion::complete);
    const auto over = replay("acct012-evidence",
                             payment(root(), "", std::string(limits.owned_bytes + 1, 'e')));
    EXPECT_EQ(inspect_simulation(over, limits).completion, Completion::resource_hold);
}

// I1046-C1 (intended red): the settlement policy_ref is charged like the evidence one.
TEST(Acct012SimulatorBudget, SettlementRefOverBudgetHolds) {
    const auto over =
        replay("acct012-settlement", payment(root(), std::string(limits.owned_bytes + 1, 's')));
    EXPECT_EQ(inspect_simulation(over, limits).completion, Completion::resource_hold);
}

// T1046P2A-3 (intended red): the settlement decision_ref is charged like the evidence one.
TEST(Acct012SimulatorBudget, SettlementDecisionRefOverBudgetHolds) {
    auto in = payment(root(), "");
    in.captures[0].eligibility.conditions.settlement_admission.review_decision =
        SettlementReviewDecision{SettlementReviewChoice::await_settlement,
                                 std::string(limits.owned_bytes + 1, 'd'), "actor"};
    EXPECT_EQ(inspect_simulation(replay("acct012-decision", in), limits).completion,
              Completion::resource_hold);
}
