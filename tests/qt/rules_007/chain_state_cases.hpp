// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// RULES-007: shared case helpers, moved unchanged from chain_state_tests.cpp (776.86).
#include "fixture.hpp"

namespace {
using namespace rules_007;
using chain::UnitPurpose;

const Decision operator_decision{"decision-1", "operator"};

// G10 shape at 2/2: S emits E1, T emits E2 by emit-end, U's emit is cut off.
inline RootCapture g10() {
    return configure({2, 2}, {rule("S", Kind::cheer, {}, {spawn("to-e1", "one")}),
                              rule("T", Kind::named_event, "one", {spawn("emit-end", "two")}),
                              rule("U", Kind::named_event, "two", {spawn("more", "three")})});
}
// Captured indices of the M1 and M2 rules in milestones(): S, A, M1, M2, M3.
constexpr std::size_t m1_rule = 2, m2_rule = 3;
// R credits 5000 and emits E1 and E2; milestone rules credit 1000 (M3 also chats).
inline RootCapture milestones(Actions root = {add("r", 5000)}) {
    return configure({32, 256},
                     {rule("S", Kind::cheer, {}, std::move(root)),
                      rule("A", Kind::named_event, "a", {add("a", 7000), spawn("a2", "c")}),
                      rule("M1", Kind::milestone_completion, "M1", {add("m1", 1000), chat("m1c")}),
                      rule("M2", Kind::milestone_completion, "M2", {add("m2", 1000)}),
                      rule("M3", Kind::milestone_completion, "M3", {add("m3", 1000)})});
}
inline void stage(Scenario &s, const std::string &source, std::vector<std::string> milestones_) {
    std::uint32_t order = 1;
    for (const auto &m : milestones_)
        s.milestones.plan[source].push_back({"O" + m.substr(1) + "-" + source, m, order++});
}
// X1 is the event admitted for O1-R; its own committed pass accepted 1 of its 2 actions
// (C30, C30b; V776T-11).
inline bool x1_partly_performed(const ChainRows &r) {
    const auto o = std::ranges::find_if(r.occurrences,
                                        [](auto &x) { return x.occurrence.occurrence == "O1-R"; });
    if (o == r.occurrences.end() || o->disposition != OccurrenceDisposition::admitted || !o->event)
        return false;
    // The referenced event row carries O1-R's milestone cause (contract l.59; V776T-15).
    const auto e =
        std::ranges::find_if(r.events, [&](auto &x) { return x.event.binding.event == *o->event; });
    if (e == r.events.end() || e->event.binding.cause != chain::ChainCause{o->occurrence})
        return false;
    const auto u = std::ranges::find_if(r.units, [&](auto &x) {
        return x.anchor == *o->event && x.purpose == chain::UnitPurpose::event_pass;
    });
    return u != r.units.end() && u->pass && u->pass->rules.size() == 1 &&
           u->pass->rules.at(0).accepted.size() == 1;
}
// A closure of `kind` for `attempt`, carrying the operator decision's ref (C776T-1).
inline bool decided(const ChainRows &r, const std::string &attempt, ClosureKind kind) {
    return std::ranges::any_of(r.closures, [&](auto &c) {
        return c.unit == attempt && c.kind == kind && c.decision == operator_decision.decision_ref;
    });
}
inline bool has(const std::vector<Audit> &a, AuditKind k) {
    return std::ranges::any_of(a, [&](const auto &x) { return x.kind == k; });
}
inline std::optional<OccurrenceDisposition> disposition(const ChainRows &r,
                                                        const std::string &occurrence) {
    const auto o = std::ranges::find_if(
        r.occurrences, [&](auto &x) { return x.occurrence.occurrence == occurrence; });
    return o == r.occurrences.end() ? std::nullopt : std::optional{o->disposition};
}
inline std::optional<CancellationKind> last_cancellation(const ChainRows &r,
                                                         const std::string &event) {
    std::optional<CancellationKind> kind;
    for (const auto &c : r.cancellations)
        kind = c.event == event ? std::optional{c.kind} : kind;
    return kind;
}
} // namespace
