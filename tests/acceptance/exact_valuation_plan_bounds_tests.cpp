// SPDX-License-Identifier: GPL-3.0-or-later
// RATES-009 T1b (#553): exact-containing capture/revise bounds and mixed history.
// Sources: exact-valuation-storage-v1 (SC) §2 l.145-169, §4 l.220-224 (logical B), §7
// l.495, §8 l.670-671; rate-snapshots-api-v1 l.304-312 (metric table); advisor 553.5, 553.8
// (bool = 1, uint32 = 4). Byte sizes: field walks in build/evidence/553/t1b/pin-r1/README.md
// (T1-T7), build/evidence/553/t1b/fix-r1/README.md (T8, T9) and fix-r2/README.md (T10).
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <initializer_list>
#include <optional>
#include <source_location>
#include <string>
#include <subathon/core/application_plan.hpp>
#include <subathon/core/exact_valuation.hpp>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

namespace {
using namespace subathon::core;

// ---- Signatures (SC l.162-163: unchanged; this suite adds no API) ------------
static_assert(std::is_same_v<decltype(&capture_application_plan),
                             ApplicationPlan (*)(std::string, const PlanCapture &,
                                                 RulePlanSource &, ModifierPlanSource &)>);
static_assert(std::is_same_v<decltype(&revise_application_plan),
                             ApplicationPlan (*)(const ApplicationPlan &, std::uint64_t,
                                                 const PlanCapture &, const PlanOverrideDecision &,
                                                 RulePlanSource &, ModifierPlanSource &)>);
static_assert(std::is_same_v<decltype(PlanValuation::exact), std::optional<ExactRetainedValuation>>);

// ---- Counting sources ---------------------------------------------------------
struct Rules final : RulePlanSource {
    std::vector<RuleSelection> out;
    int calls{0};
    std::vector<RuleSelection> capture(const PlanEvent &) override {
        ++calls;
        return out;
    }
};
struct Modifiers final : ModifierPlanSource {
    std::vector<ModifierSelection> out;
    int calls{0};
    std::vector<ModifierSelection> capture(const PlanEvent &) override {
        ++calls;
        return out;
    }
};
RuleSelection rule(std::string explanation = "x") { return {"r", "v", true, std::move(explanation)}; }
ModifierSelection modifier() { return {"d", "i", "t", "g", "o", "p", "2"}; }
std::vector<RuleSelection> rules(std::size_t n) { return std::vector<RuleSelection>(n, rule()); }
std::vector<ModifierSelection> modifiers(std::size_t n) {
    return std::vector<ModifierSelection>(n, modifier());
}

// ---- Inputs (pin-r1 README tables T1-T3) ---------------------------------------
// Event: e/e refs, receipt 1, identity p/a/n/i, facts t + schema 1 + money 1 U,
// arrival 0/connection/g/m, contribution 1. B = 39 + |connection| (T1).
PlanEvent event(std::string connection = "c") {
    return {"e",
            std::nullopt,
            "e",
            ReceiptId{1},
            {{"p", "a"}, "n", "i"},
            {"t", 1, std::nullopt, std::nullopt, std::nullopt, ReceiptMoney{"1", "U"}, std::nullopt,
             std::nullopt},
            {0, std::move(connection), "g", "m"},
            ContributionId{1}};
}
// Monetary captured projection: money 1 U, resolution r, missing_rate false.
// Policy refs empty, no review decisions. B = 13 (T2).
ContributionState contribution() {
    ContributionState state;
    state.conditions.valuation = {true, ReceiptMoney{"1", "U"}, std::string("r"), false};
    return state;
}
// Identity exact value (SC l.657-659 shape): B = r1 + money 2 + U1 + N1 + D1 + tag1 = 7.
ExactRetainedValuation identity_exact() {
    return make_exact_retained_valuation({"r", {"1", "U"}, "U", "1", "1", IdentityValuationBasis{}});
}
HistoricalValuation legacy_value() {
    return {"r", {"1", "U"}, "U", "1", std::nullopt, "s",
            std::nullopt, std::nullopt, std::nullopt, std::nullopt};
}
RequestedEffect request() {
    return {"a", "v", "r", "t", RequestedUnit::milliseconds, true, Exact(0), 0, "x", "b"};
}
// The factory is called only for exact shapes, so legacy controls never reach the stub.
PlanCapture capture(bool exact, std::size_t requests = 0, std::string connection = "c") {
    PlanCapture value;
    value.event = event(std::move(connection));
    value.contribution_state = contribution();
    if (exact)
        value.valuation = {PlanValuationState::resolved, std::nullopt, identity_exact()};
    else
        value.valuation = {PlanValuationState::resolved, legacy_value(), std::nullopt};
    value.requested_effects.assign(requests, request());
    return value;
}
PlanOverrideDecision decision(std::string reason = "x") {
    return {OverrideAuthority::authorized, "a", std::move(reason), "d"};
}
// Revision 1 carries `first`; revisions 2..count are parented, audited `later` captures.
ApplicationPlan history(std::size_t count, const PlanCapture &first, const PlanCapture &later) {
    ApplicationPlan plan{"p", {{1, std::nullopt, first, {}, {}, std::nullopt}}};
    for (std::uint64_t n = 2; n <= count; ++n)
        plan.revisions.push_back({n, n - 1, later, {}, {}, decision()});
    return plan;
}
std::size_t elements(const ApplicationPlan &plan) {
    std::size_t total = 0;
    for (const auto &revision : plan.revisions)
        total += revision.rules.size() + revision.modifiers.size() +
                 revision.captured.requested_effects.size();
    return total;
}

// One limit+1 row: exact type ExactValuationFailure, code resource_limit (553.5 point 2).
// `before_sources` rows also require that neither source was consulted (553.5 point 3).
template <typename Call>
void refuses(Call call, const Rules &r, const Modifiers &m, bool before_sources,
             std::source_location where = std::source_location::current()) {
    SCOPED_TRACE(testing::Message() << "line " << where.line());
    EXPECT_THROW(
        {
            try {
                static_cast<void>(call());
            } catch (const ExactValuationFailure &failure) {
                EXPECT_EQ(typeid(failure), typeid(ExactValuationFailure));
                EXPECT_EQ(failure.code(), ExactValuationError::resource_limit);
                throw;
            }
        },
        ExactValuationFailure);
    if (before_sources) {
        EXPECT_EQ(r.calls, 0);
        EXPECT_EQ(m.calls, 0);
    }
}

// ---- 1024 revisions (SC l.164) --------------------------------------------------
// Exact only in revision 1 and legacy replacement: the result is exact-containing
// through its history alone. 1025 revisions stay far below 4096 elements and 1 MiB.
TEST(ExactPlanBounds, RevisionsAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    const auto original = history(1023, capture(true), capture(false));
    const auto plan = revise_application_plan(original, 1023, capture(false), decision(), r, m);
    ASSERT_EQ(plan.revisions.size(), 1024U);
    EXPECT_EQ(plan.revisions.back().revision, 1024U);
    EXPECT_EQ(plan.revisions.back().parent_revision, std::optional<std::uint64_t>{1023});
    EXPECT_EQ(r.calls, 1);
    EXPECT_EQ(m.calls, 1);
}
TEST(ExactPlanBounds, RevisionsOverLimitRefusedBeforeSources) {
    Rules r;
    Modifiers m;
    const auto original = history(1024, capture(true), capture(false));
    refuses([&] { return revise_application_plan(original, 1024, capture(false), decision(), r, m); },
            r, m, true);
}

// ---- 4096 total rule/modifier/request elements (SC l.164) ------------------------
TEST(ExactPlanBounds, CaptureElementsAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    r.out = rules(1);
    m.out = modifiers(1);
    const auto plan = capture_application_plan("p", capture(true, 4094), r, m);
    ASSERT_EQ(plan.revisions.size(), 1U);
    EXPECT_EQ(elements(plan), 4096U);
}
TEST(ExactPlanBounds, CaptureRequestsOverLimitRefusedBeforeSources) {
    Rules r;
    Modifiers m;
    const auto input = capture(true, 4097);
    refuses([&] { return capture_application_plan("p", input, r, m); }, r, m, true);
}
// Source output is part of the returned plan: 4094 requests + 3 selections = 4097.
TEST(ExactPlanBounds, CaptureSourceSelectionsOverLimitRefused) {
    for (const auto &[rule_count, modifier_count] : {std::pair{2U, 1U}, std::pair{1U, 2U}}) {
        SCOPED_TRACE(testing::Message() << rule_count << " rules, " << modifier_count << " modifiers");
        Rules r;
        Modifiers m;
        r.out = rules(rule_count);
        m.out = modifiers(modifier_count);
        const auto input = capture(true, 4094);
        refuses([&] { return capture_application_plan("p", input, r, m); }, r, m, false);
    }
}
// Legacy history and exact replacement: the bound counts all revisions (2048 + 2048).
TEST(ExactPlanBounds, ReviseElementsAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    const auto original = history(1, capture(false, 2048), capture(false));
    const auto plan = revise_application_plan(original, 1, capture(true, 2048), decision(), r, m);
    ASSERT_EQ(plan.revisions.size(), 2U);
    EXPECT_EQ(elements(plan), 4096U);
}
TEST(ExactPlanBounds, ReviseElementsOverLimitRefusedBeforeSources) {
    Rules r;
    Modifiers m;
    const auto original = history(1, capture(false, 2048), capture(false));
    const auto replacement = capture(true, 2049);
    refuses([&] { return revise_application_plan(original, 1, replacement, decision(), r, m); }, r,
            m, true);
}

// ---- Whole returned plan <= 1 MiB logical bytes (SC l.165, §4 metric) -------------
// Exact pins under 553.8: at-limit plans are exactly mib bytes, over plans mib + 1.
// Hand field walks: pin-r1 README T4 (capture), T5 (revise), T6 (source rule), T7 (legacy).
constexpr std::size_t mib = 1048576;
constexpr std::size_t capture_at = 1048507;   // T4: 69 + |C| = mib
constexpr std::size_t capture_over = 1048508; // T4: 69 + |C| = mib + 1
constexpr std::size_t revise_at = 1048426;    // T5: 150 + |R| = mib
constexpr std::size_t revise_over = 1048427;  // T5: 150 + |R| = mib + 1
constexpr std::size_t rule_over = 1048504;    // T6: 73 + |E| = mib + 1
// Legacy controls keep their dfb08759 inputs; each legacy plan exceeds mib (T7).
constexpr std::size_t legacy_c_over = 1048514; // 68 + |C| = mib + 6
constexpr std::size_t legacy_r_over = 1048439; // 148 + |R| = mib + 11
constexpr std::size_t legacy_e_over = 1048511; // 72 + |E| = mib + 7

TEST(ExactPlanBounds, CaptureBytesAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    const auto plan =
        capture_application_plan("p", capture(true, 0, std::string(capture_at, 'c')), r, m);
    ASSERT_EQ(plan.revisions.size(), 1U);
    EXPECT_EQ(plan.revisions[0].captured.event.arrival.connection_ref.size(), capture_at);
}
TEST(ExactPlanBounds, CaptureBytesOverLimitRefusedBeforeSources) {
    Rules r;
    Modifiers m;
    const auto input = capture(true, 0, std::string(capture_over, 'c'));
    refuses([&] { return capture_application_plan("p", input, r, m); }, r, m, true);
}
// The overage comes only from a source's selection, so the sources must have run.
TEST(ExactPlanBounds, CaptureSourceBytesOverLimitRefused) {
    Rules r;
    Modifiers m;
    r.out = {rule(std::string(rule_over, 'x'))};
    const auto input = capture(true);
    refuses([&] { return capture_application_plan("p", input, r, m); }, r, m, false);
}
TEST(ExactPlanBounds, ReviseBytesAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    const auto original = history(1, capture(true), capture(true));
    const auto plan = revise_application_plan(original, 1, capture(true),
                                              decision(std::string(revise_at, 'x')), r, m);
    ASSERT_EQ(plan.revisions.size(), 2U);
    ASSERT_TRUE(plan.revisions[1].override_decision.has_value());
    EXPECT_EQ(plan.revisions[1].override_decision->reason.size(), revise_at);
}
TEST(ExactPlanBounds, ReviseBytesOverLimitRefusedBeforeSources) {
    Rules r;
    Modifiers m;
    const auto original = history(1, capture(true), capture(true));
    const auto replacement = capture(true);
    const auto audit = decision(std::string(revise_over, 'x'));
    refuses([&] { return revise_application_plan(original, 1, replacement, audit, r, m); }, r, m,
            true);
}

// Pinned shares (T553B-1), hand field walks in fix-r1 README T8 and T9: three requested
// effects with a fractional Exact 1/3 (54 B), and one source rule plus one source modifier
// (11 B). Each pair is exactly mib at the limit and mib + 1 over it.
constexpr std::size_t requests_at = 1048453;     // T8: 123 + |C| = mib
constexpr std::size_t requests_over = 1048454;   // T8: 123 + |C| = mib + 1
constexpr std::size_t selections_at = 1048496;   // T9: 80 + |C| = mib
constexpr std::size_t selections_over = 1048497; // T9: 80 + |C| = mib + 1
// 18 B: refs a/v/r/t 4, unit 1, bool 1, Exact "1" + "3" 2, int64 8, x/b 2 (T8).
RequestedEffect third() {
    return {"a", "v", "r", "t", RequestedUnit::milliseconds, true, Exact(1, 3), 0, "x", "b"};
}
PlanCapture with_thirds(std::string connection) {
    auto value = capture(true, 0, std::move(connection));
    value.requested_effects.assign(3, third());
    return value;
}
TEST(ExactPlanBounds, CaptureRequestBytesAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    const auto plan =
        capture_application_plan("p", with_thirds(std::string(requests_at, 'c')), r, m);
    ASSERT_EQ(plan.revisions.size(), 1U);
    EXPECT_EQ(plan.revisions[0].captured.requested_effects,
              std::vector<RequestedEffect>(3, third()));
    EXPECT_EQ(plan.revisions[0].captured.event.arrival.connection_ref.size(), requests_at);
}
TEST(ExactPlanBounds, CaptureRequestBytesOverLimitRefusedBeforeSources) {
    Rules r;
    Modifiers m;
    const auto input = with_thirds(std::string(requests_over, 'c'));
    refuses([&] { return capture_application_plan("p", input, r, m); }, r, m, true);
}
// Without the rule and the modifier the plan is mib - 10 (over) or mib - 11 (at).
TEST(ExactPlanBounds, CaptureSourceSelectionBytesAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    r.out = rules(1);
    m.out = modifiers(1);
    const auto plan =
        capture_application_plan("p", capture(true, 0, std::string(selections_at, 'c')), r, m);
    ASSERT_EQ(plan.revisions.size(), 1U);
    EXPECT_EQ(plan.revisions[0].rules, rules(1));
    EXPECT_EQ(plan.revisions[0].modifiers, modifiers(1));
    EXPECT_EQ(r.calls, 1);
    EXPECT_EQ(m.calls, 1);
}
TEST(ExactPlanBounds, CaptureSourceSelectionBytesOverLimitRefused) {
    Rules r;
    Modifiers m;
    r.out = rules(1);
    m.out = modifiers(1);
    const auto input = capture(true, 0, std::string(selections_over, 'c'));
    refuses([&] { return capture_application_plan("p", input, r, m); }, r, m, false);
}

// History mass (R553B1-1), hand field walk in fix-r2 README T10: revision 1 stores three
// Exact 1/3 requests, one rule and one modifier (134 B); the revise adds capture(true) and
// decision(R) (80 + |R|). Plan 215 + |R|; the sources return nothing, so overage is input-only.
constexpr std::size_t history_mass_at = 1048361;   // T10: 215 + |R| = mib
constexpr std::size_t history_mass_over = 1048362; // T10: 215 + |R| = mib + 1
ApplicationPlan history_with_mass() {
    return {"p", {{1, std::nullopt, with_thirds("c"), rules(1), modifiers(1), std::nullopt}}};
}
TEST(ExactPlanBounds, ReviseHistoryMassBytesAtLimitAreAccepted) {
    Rules r;
    Modifiers m;
    const auto plan = revise_application_plan(history_with_mass(), 1, capture(true),
                                              decision(std::string(history_mass_at, 'x')), r, m);
    ASSERT_EQ(plan.revisions.size(), 2U);
    EXPECT_EQ(plan.revisions[0].captured.requested_effects,
              std::vector<RequestedEffect>(3, third()));
    EXPECT_EQ(plan.revisions[0].rules, rules(1));
    EXPECT_EQ(plan.revisions[0].modifiers, modifiers(1));
    ASSERT_TRUE(plan.revisions[1].override_decision.has_value());
    EXPECT_EQ(plan.revisions[1].override_decision->reason.size(), history_mass_at);
}
TEST(ExactPlanBounds, ReviseHistoryMassBytesOverLimitRefusedBeforeSources) {
    Rules r;
    Modifiers m;
    const auto original = history_with_mass();
    const auto replacement = capture(true);
    const auto audit = decision(std::string(history_mass_over, 'x'));
    refuses([&] { return revise_application_plan(original, 1, replacement, audit, r, m); }, r, m,
            true);
}

// ---- Legacy-only calls are not newly limited (SC l.166-167) -----------------------
// Expected pass on the stub: the same over-limit shapes with every valuation legacy.
TEST(ExactPlanBounds, LegacyOnlyShapesOverEveryBoundAreAccepted) {
    Rules r;
    Modifiers m;
    const auto legacy = capture(false);
    EXPECT_EQ(revise_application_plan(history(1024, legacy, legacy), 1024, legacy, decision(), r, m)
                  .revisions.size(),
              1025U);
    EXPECT_EQ(elements(capture_application_plan("p", capture(false, 4097), r, m)), 4097U);
    EXPECT_EQ(elements(revise_application_plan(history(1, capture(false, 2048), legacy), 1,
                                               capture(false, 2049), decision(), r, m)),
              4097U);
    EXPECT_NO_THROW(static_cast<void>(
        capture_application_plan("p", capture(false, 0, std::string(legacy_c_over, 'c')), r, m)));
    EXPECT_NO_THROW(static_cast<void>(revise_application_plan(
        history(1, legacy, legacy), 1, legacy, decision(std::string(legacy_r_over, 'x')), r, m)));
    Rules big;
    big.out = {rule(std::string(legacy_e_over, 'x'))};
    EXPECT_NO_THROW(static_cast<void>(capture_application_plan("p", legacy, big, m)));
    Rules selections;
    selections.out = rules(2);
    m.out = modifiers(1);
    EXPECT_EQ(elements(capture_application_plan("p", capture(false, 4094), selections, m)), 4097U);
}
// Expected pass on the stub: default absence keeps legacy aggregates (SC l.146-147).
TEST(ExactPlanBounds, ExactAlternativeIsAbsentByDefault) {
    EXPECT_FALSE(PlanValuation{}.exact.has_value());
    const PlanValuation legacy{PlanValuationState::resolved, legacy_value()};
    EXPECT_FALSE(legacy.exact.has_value());
    EXPECT_EQ(legacy.historical, std::optional<HistoricalValuation>{legacy_value()});
}

// ---- Mixed legacy and exact history (SC §8 l.670-671) -------------------------------
// Expected plans are literal aggregates; operator== compares every revision field.
TEST(ExactPlanHistory, CaptureRetainsExactValuationAndSourceSelections) {
    Rules r;
    Modifiers m;
    r.out = rules(1);
    m.out = modifiers(1);
    const auto input = capture(true, 1);
    const auto plan = capture_application_plan("p", input, r, m);
    const ApplicationPlan expected{"p", {{1, std::nullopt, input, rules(1), modifiers(1), std::nullopt}}};
    EXPECT_EQ(plan, expected);
    ASSERT_EQ(plan.revisions.size(), 1U);
    ASSERT_TRUE(plan.revisions[0].captured.valuation.exact.has_value());
    EXPECT_FALSE(plan.revisions[0].captured.valuation.historical.has_value());
    EXPECT_EQ(plan.revisions[0].captured.valuation.exact->data().effective_numerator, "1");
}
// EV12 shape: legacy 1 -> exact 2 -> legacy 3; earlier revisions stay literal.
TEST(ExactPlanHistory, LegacyExactLegacyRevisionsKeepEveryRevision) {
    Rules r;
    Modifiers m;
    const auto legacy = capture(false);
    const auto exact = capture(true);
    const auto first = capture_application_plan("p", legacy, r, m);
    const auto second = revise_application_plan(first, 1, exact, decision("e"), r, m);
    const auto third = revise_application_plan(second, 2, legacy, decision("l"), r, m);
    const ApplicationPlan expected{"p",
                                   {{1, std::nullopt, legacy, {}, {}, std::nullopt},
                                    {2, 1, exact, {}, {}, decision("e")},
                                    {3, 2, legacy, {}, {}, decision("l")}}};
    EXPECT_EQ(second.revisions.size(), 2U);
    EXPECT_EQ(third, expected);
    EXPECT_EQ(third.revisions[0].captured.valuation.historical,
              std::optional<HistoricalValuation>{legacy_value()});
    EXPECT_EQ(r.calls, 3);
    EXPECT_EQ(m.calls, 3);
}
TEST(ExactPlanHistory, ExactCaptureRevisedToLegacyKeepsExactRevision) {
    Rules r;
    Modifiers m;
    const auto exact = capture(true);
    const auto legacy = capture(false);
    const auto plan = revise_application_plan(capture_application_plan("p", exact, r, m), 1, legacy,
                                              decision(), r, m);
    const ApplicationPlan expected{"p",
                                   {{1, std::nullopt, exact, {}, {}, std::nullopt},
                                    {2, 1, legacy, {}, {}, decision()}}};
    EXPECT_EQ(plan, expected);
    ASSERT_EQ(plan.revisions.size(), 2U);
    EXPECT_TRUE(plan.revisions[0].captured.valuation.exact.has_value());
    EXPECT_FALSE(plan.revisions[1].captured.valuation.exact.has_value());
}

// ---- By-kind matrix (fix-r3 matrix-r3.md; hand walks in fix-r3 README M1, M2) ------
// Slots 0..count-1 are the history (first, middle, last), slot `count` is the new revision:
// the capture input or replacement, the decision and the source output. Every slot holds
// one request, one rule, one modifier and a one-byte policy ref, every later slot a
// decision; only slot `exact_at` is exact. The new slot's selections are empty unless the
// mass sits in them, so an input-only overage must be refused before the sources run.
enum class Mass { plan_ref, connection, policy, request, snapshot, rule, modifier, reason };
const char *name(Mass place) {
    constexpr const char *names[] = {"plan_ref", "connection", "policy",   "request",
                                     "snapshot", "rule",       "modifier", "reason"};
    return names[static_cast<int>(place)];
}
ApplicationPlan slots(std::size_t count, std::size_t exact_at, bool sources) {
    ApplicationPlan value{"p", {}};
    for (std::uint64_t i = 0; i <= count; ++i) {
        auto captured = capture(i == exact_at);
        // Integral 0/1 and fractional 1/3 are both 18 B; keep each pinned (R553B4-1, R553B3-1).
        captured.requested_effects.assign(1, i % 2 == 1 ? third() : request());
        captured.contribution_state.conditions.evidence_admission.policy_ref = "q";
        const bool empty = i == count && !sources;
        value.revisions.push_back({i + 1, i == 0 ? std::nullopt : std::optional<std::uint64_t>{i},
                                   std::move(captured),
                                   empty ? std::vector<RuleSelection>{} : rules(1),
                                   empty ? std::vector<ModifierSelection>{} : modifiers(1),
                                   i == 0 ? std::nullopt : std::optional{decision()}});
    }
    return value;
}
// Capture (count 0) or revise; the new slot's selections become the sources' output.
ApplicationPlan run(const ApplicationPlan &all, Rules &r, Modifiers &m) {
    const auto &fresh = all.revisions.back();
    r.out = fresh.rules;
    m.out = fresh.modifiers;
    if (all.revisions.size() == 1)
        return capture_application_plan(all.plan_ref, fresh.captured, r, m);
    ApplicationPlan original{all.plan_ref, {all.revisions.begin(), all.revisions.end() - 1}};
    return revise_application_plan(original, original.revisions.back().revision, fresh.captured,
                                   *fresh.override_decision, r, m);
}
bool from_sources(Mass place, std::size_t at, std::size_t count) {
    return (place == Mass::rule || place == Mass::modifier) && at == count;
}
// At limit: accepted and returned whole (== all slots); over: refused, before the sources
// unless the mass is their output.
void cell(ApplicationPlan all, bool at_limit, bool before_sources) {
    Rules r;
    Modifiers m;
    if (at_limit) {
        ApplicationPlan plan;
        ASSERT_NO_THROW(plan = run(all, r, m));
        EXPECT_TRUE(plan == all);
        EXPECT_EQ(r.calls, 1);
        EXPECT_EQ(m.calls, 1);
    } else {
        refuses([&] { return run(all, r, m); }, r, m, before_sources);
    }
}
// Bytes: background 100 + 110 * count (M1), less the new slot's 11 B of selections when
// they are empty. The one-byte value at `place` (k copies for the shared event) becomes
// n bytes so that the plan is exactly `total`; a connection remainder extends plan_ref.
void bytes_cell(std::size_t count, std::size_t exact_at, Mass place, std::size_t at,
                std::size_t total) {
    SCOPED_TRACE(testing::Message() << "count " << count << ", exact slot " << exact_at << ", "
                                    << name(place) << " in slot " << at << ", total " << total);
    const bool sources = from_sources(place, at, count);
    const std::size_t base = 100 + 110 * count - (sources ? 0 : 11);
    const std::size_t k = place == Mass::connection ? count + 1 : 1;
    const std::size_t n = total - base + k;
    auto all = slots(count, exact_at, sources);
    auto &slot = all.revisions[at];
    switch (place) {
    case Mass::plan_ref:
        all.plan_ref.assign(n, 'p');
        break;
    case Mass::connection:
        for (auto &revision : all.revisions)
            revision.captured.event.arrival.connection_ref.assign(n / k, 'c');
        all.plan_ref.append(n % k, 'p');
        break;
    case Mass::policy:
        slot.captured.contribution_state.conditions.evidence_admission.policy_ref.assign(n, 'q');
        break;
    case Mass::request:
        slot.captured.requested_effects[0].calculation_explanation.assign(n, 'x');
        break;
    case Mass::snapshot:
        slot.captured.valuation.historical->snapshot_ref.assign(n, 's');
        break;
    case Mass::rule:
        slot.rules[0].explanation.assign(n, 'x');
        break;
    case Mass::modifier:
        slot.modifiers[0].target_ref.assign(n, 't');
        break;
    case Mass::reason:
        slot.override_decision->reason.assign(n, 'x');
        break;
    }
    cell(std::move(all), total == mib, !sources);
}
// Elements: background 3 per history slot and 1 request in the new slot, plus its rule and
// modifier when they are the mass (M2). The one-element vector at `place` grows to n.
void elements_cell(std::size_t count, std::size_t exact_at, Mass place, std::size_t at,
                   std::size_t total) {
    SCOPED_TRACE(testing::Message() << "count " << count << ", exact slot " << exact_at << ", "
                                    << name(place) << " in slot " << at << ", total " << total);
    const bool sources = from_sources(place, at, count);
    const std::size_t n = total - (3 * count + 1 + (sources ? 2 : 0)) + 1;
    auto all = slots(count, exact_at, sources);
    auto &slot = all.revisions[at];
    if (place == Mass::request)
        slot.captured.requested_effects.assign(n, request());
    else if (place == Mass::rule)
        slot.rules = rules(n);
    else
        slot.modifiers = modifiers(n);
    cell(std::move(all), total == 4096, !sources);
}

// Revisions: 1023 or 1024 history revisions plus the new one, exact in one slot only.
TEST(ExactPlanMatrix, RevisionsWhereverExactSits) {
    for (const std::size_t count : {1023U, 1024U})
        for (const std::size_t exact_at : {std::size_t{0}, count / 2, count - 1, count}) {
            SCOPED_TRACE(testing::Message()
                         << count << " history revisions, exact slot " << exact_at);
            cell(slots(count, exact_at, false), count == 1023, true);
        }
}
TEST(ExactPlanMatrix, CaptureElementsByPlace) {
    for (const auto place : {Mass::request, Mass::rule, Mass::modifier})
        for (const std::size_t total : {4096U, 4097U})
            elements_cell(0, 0, place, 0, total);
}
TEST(ExactPlanMatrix, ReviseElementsByPlace) {
    for (const std::size_t count : {1U, 2U, 3U})
        for (std::size_t exact_at = 0; exact_at <= count; ++exact_at)
            for (std::size_t at = 0; at <= count; ++at)
                for (const auto place : {Mass::request, Mass::rule, Mass::modifier})
                    for (const std::size_t total : {4096U, 4097U})
                        elements_cell(count, exact_at, place, at, total);
}
TEST(ExactPlanMatrix, CaptureBytesByPlace) {
    for (const auto place : {Mass::plan_ref, Mass::connection, Mass::policy, Mass::request,
                             Mass::rule, Mass::modifier})
        for (const std::size_t total : {mib, mib + 1})
            bytes_cell(0, 0, place, 0, total);
}
// A legacy slot carries the snapshot place; the first slot has no decision.
TEST(ExactPlanMatrix, ReviseBytesByPlace) {
    for (const std::size_t count : {1U, 2U, 3U})
        for (std::size_t exact_at = 0; exact_at <= count; ++exact_at)
            for (const std::size_t total : {mib, mib + 1}) {
                bytes_cell(count, exact_at, Mass::plan_ref, 0, total);
                bytes_cell(count, exact_at, Mass::connection, 0, total);
                for (std::size_t at = 0; at <= count; ++at)
                    for (const auto place : {Mass::policy, Mass::request, Mass::snapshot,
                                             Mass::rule, Mass::modifier, Mass::reason})
                        if ((place != Mass::snapshot || at != exact_at) &&
                            (place != Mass::reason || at != 0))
                            bytes_cell(count, exact_at, place, at, total);
            }
}

// K1, SC §2. Keep the original event identical across a revision even when
// testing a disagreement between the event and the exact value.
TEST(ExactPlanBounds, CaptureAndRevisionRejectInconsistentValuations) {
    const auto check = [](PlanCapture candidate, const char *name) {
        SCOPED_TRACE(name);
        Rules r;
        Modifiers m;
        auto base = capture(false);
        base.event = candidate.event;
        base.valuation.historical->original_money = *base.event.facts.money;
        const auto original = capture_application_plan("p", base, r, m);
        EXPECT_THROW(static_cast<void>(capture_application_plan("p", candidate, r, m)),
                     std::invalid_argument);
        EXPECT_THROW(
            static_cast<void>(revise_application_plan(original, 1, candidate, decision(), r, m)),
            std::invalid_argument);
        EXPECT_EQ(r.calls, 1);
        EXPECT_EQ(m.calls, 1);
    };
    const auto good = capture(true);
    Rules r;
    Modifiers m;
    const auto plan = capture_application_plan("p", good, r, m);
    ASSERT_EQ(revise_application_plan(plan, 1, good, decision(), r, m).revisions.back().captured,
              good);
    auto c = good;
    c.valuation.historical = legacy_value();
    check(c, "both");
    c = good;
    c.valuation.exact.reset();
    check(c, "neither");
    for (auto state :
         {PlanValuationState::not_applicable, PlanValuationState::missing_historical}) {
        c = good;
        c.valuation.state = state;
        check(c, state == PlanValuationState::not_applicable ? "not applicable" : "missing");
    }
    c = good;
    c.event.facts.money->original_decimal = "1.0";
    check(c, "event spelling");
    c = good;
    c.contribution_state.conditions.valuation.monetary = false;
    check(c, "monetary");
    c = good;
    c.contribution_state.conditions.valuation.missing_rate = true;
    check(c, "missing rate");
    c = good;
    c.contribution_state.conditions.valuation.original_money->currency = "V";
    check(c, "projection money");
    c = good;
    c.contribution_state.conditions.valuation.resolution_ref = "other";
    check(c, "resolution");
}
} // namespace
