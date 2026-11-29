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
    ASSERT_TRUE(a.pass && b.pass);
    ASSERT_EQ(a.pass->rules.size(), b.pass->rules.size());
    for (std::size_t i = 0; i < a.pass->rules.size(); ++i) {
        ASSERT_EQ(a.pass->rules[i].accepted.size(), b.pass->rules[i].accepted.size());
        for (std::size_t j = 0; j < a.pass->rules[i].accepted.size(); ++j)
            EXPECT_EQ(a.pass->rules[i].accepted[j].key, b.pass->rules[i].accepted[j].key);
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

    UnitResult first = Conflict{};
    ASSERT_NO_THROW(first = prepare_unit(unit, staged)) << "first stop: prepare_unit";
    ASSERT_TRUE(std::holds_alternative<Publication>(first));
    const auto &prepared = std::get<Publication>(first);
    EXPECT_EQ(prepared.children, (std::vector{AdmittedEvent{e1, 1, 1}}));
    // Nothing was published: the child is unrecorded and a repeat gives the same answer.
    EXPECT_TRUE(std::holds_alternative<NotRecorded>(lookup_child(opened.chain, e1)));
    const auto again = prepare_unit(unit, staged);
    ASSERT_TRUE(std::holds_alternative<Publication>(again));
    expect_same(std::get<Publication>(again), prepared);

    const auto committed = finish_unit(std::move(unit), staged, RuleCompletion::committed);
    ASSERT_TRUE(std::holds_alternative<Publication>(committed));
    expect_same(std::get<Publication>(committed), prepared);
    expect_duplicate(opened.chain, AdmittedEvent{e1, 1, 1});
}
} // namespace
