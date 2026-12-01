// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 §5 named edge case E1: prepare_unit mutates nothing and returns what
// finish_unit(committed) returns for the same unit and the same staged pass.
#include "../rules_004/fixture.hpp"

namespace {
using namespace rules_004;

void expect_same(const Publication &a, const Publication &b) {
    EXPECT_EQ(a.identity, b.identity);
    EXPECT_EQ(a.children, b.children);
    EXPECT_EQ(a.cutoff.has_value(), b.cutoff.has_value());
    // A successful two-action event pass has no occurrences, suppressions or stop (V776T-12).
    EXPECT_TRUE(a.occurrences.empty() && b.occurrences.empty());
    EXPECT_TRUE(a.named_suppressions.empty() && b.named_suppressions.empty());
    ASSERT_TRUE(a.pass && b.pass);
    ASSERT_EQ(a.pass->rules.size(), b.pass->rules.size());
    for (std::size_t i = 0; i < a.pass->rules.size(); ++i) {
        EXPECT_FALSE(a.pass->rules[i].stop);
        EXPECT_FALSE(b.pass->rules[i].stop);
        EXPECT_EQ(a.pass->rules[i].captured_index, b.pass->rules[i].captured_index);
        ASSERT_EQ(a.pass->rules[i].accepted.size(), b.pass->rules[i].accepted.size());
        for (std::size_t j = 0; j < a.pass->rules[i].accepted.size(); ++j) {
            const auto &x = a.pass->rules[i].accepted[j];
            const auto &y = b.pass->rules[i].accepted[j];
            EXPECT_EQ(x.key, y.key);
            ASSERT_EQ(x.observed.index(), y.observed.index());
            if (const auto *seen = std::get_if<RuleEventLineage>(&x.observed)) {
                EXPECT_EQ(*seen, std::get<RuleEventLineage>(y.observed));
            }
            if (const auto *effect = std::get_if<RuleEffectObservation>(&x.observed)) {
                const auto &other = std::get<RuleEffectObservation>(y.observed);
                EXPECT_EQ(effect->effect_ref, other.effect_ref);
                EXPECT_EQ(std::get<RuleTimeObservation>(effect->change),
                          std::get<RuleTimeObservation>(other.change));
            }
        }
    }
}

TEST(Rules007, E1PrepareUnitMutatesNothingAndMatchesCommittedFinish) {
    Owner owner;
    owner.define("C", {}, {named_rule("T", "start", {emit("emit-e1", "next"), delta("add", "5")})});
    owner.active = "C";
    const auto binding = root();
    owner.keep(binding.event, "start");
    auto opened = std::get<OpenedChain>(owner.open(binding));
    const auto e1 = child(binding.event, "E1", NamedAction{key("T", "emit-e1")});
    owner.keep(e1, "next");

    auto unit = std::get<Unit>(begin_event(opened.chain, binding.event, "U0"));
    const auto plan = plan_event(unit, owner.mapper());
    const auto staged = std::get<RuleStagedPass>(
        owner.consume(unit, binding.event, plan, {{"emit-e1", {e1, "next"}}}));

    // The staged child is unrecorded before prepare_unit (lookup_child reports a child in the
    // current unit's draft as Unavailable, rule_chain.cpp:792-804; 776.92).
    EXPECT_TRUE(std::holds_alternative<Unavailable>(lookup_child(opened.chain, e1)));
    UnitResult first = Conflict{};
    ASSERT_NO_THROW(first = prepare_unit(unit, staged)) << "first stop: prepare_unit";
    ASSERT_TRUE(std::holds_alternative<Publication>(first));
    const auto &prepared = std::get<Publication>(first);
    EXPECT_EQ(prepared.children, (std::vector{AdmittedEvent{e1, 1, 1}}));
    // V776T-8: rule T (captured index 0) accepts the named child and the +5 time effect.
    ASSERT_TRUE(prepared.pass && prepared.pass->rules.size() == 1);
    const auto &report = prepared.pass->rules.front();
    EXPECT_EQ(report.captured_index, 0U);
    ASSERT_EQ(report.accepted.size(), 2U);
    EXPECT_EQ(std::get<RuleEventLineage>(report.accepted[0].observed), lineage(e1));
    expect_time(report.accepted[1], key("T", "add", 1), 5, 5);
    // Nothing was published: the child stays staged-but-unrecorded (776.92, revised baseline:
    // was NotRecorded) and a repeat gives the same answer.
    EXPECT_TRUE(std::holds_alternative<Unavailable>(lookup_child(opened.chain, e1)));
    const auto again = prepare_unit(unit, staged);
    ASSERT_TRUE(std::holds_alternative<Publication>(again));
    expect_same(std::get<Publication>(again), prepared);

    const auto committed = finish_unit(std::move(unit), staged, RuleCompletion::committed);
    ASSERT_TRUE(std::holds_alternative<Publication>(committed));
    expect_same(std::get<Publication>(committed), prepared);
    expect_duplicate(opened.chain, AdmittedEvent{e1, 1, 1});
}
} // namespace
