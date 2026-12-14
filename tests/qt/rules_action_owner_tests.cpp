// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-008c (#1121): the production rule-chain action owner (rule_action_owner.hpp) on a real
// application bundle store. Rows C1-C6, A1-A8 and R1-R10 of the #1121 PR examples table; rows
// B1-B4 are in rules_007/chain_tests.cpp. Expected values are the table's literals: the
// arithmetic of plan_time_addition worked out by hand on the stated numbers, the target sets of
// advisor note 7682175569 and the spellings of the header (D8).
// Synthetic fixture, no provider data. File F: timer.timer_ref timer-a, milestones.track_ref
// track-a, timer.maximum_main_ms null unless the row says, R = F's configuration ref. Head H:
// token h0, configuration R, timer Active, Main, main 3600000 ms, debt 0, balances
// [{score, track-a, 0}]. Clock K: advances 0 ms, not paused, unless the row says.
#include "support/sqlite_test_support.hpp"

#include <QTemporaryDir>
#include <QTest>
#include <exception>
#include <limits>
#include <subathon/server/rule_action_owner.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/sqlite_migrations.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

using namespace subathon::server;
namespace core = subathon::core;
namespace rcs = subathon::server::rule_chain_state;
using core::Exact;
using qt_test_support::require;

namespace {
const std::string R = "server-file/1/rows";
constexpr auto timer_ref = "timer-a", track_ref = "track-a";
constexpr std::int64_t near_max = std::numeric_limits<std::int64_t>::max() - 10;

ServerFileResolution resolved(std::optional<std::int64_t> maximum = std::nullopt) {
    // The owner reads R, the timer and the track; the rest is any valid file.
    return ServerFileConfiguration{
        .configuration_ref = R,
        .file_ref = R + "/file",
        .rules_document = {},
        .file_document = {},
        .currency = "EUR",
        .timer = {.timer_ref = timer_ref,
                  .initial_main_ms = 3600000,
                  .maximum_main_ms = maximum,
                  .config = {}},
        .streamelements_settlement = {},
        .milestones = {.track_ref = track_ref, .targets = {}},
        .rules = core::validate_rule_configuration({R, {}, {}}),
    };
}
ServerFileResolution unresolved() {
    return ServerFileUnresolved{ServerFileRefusal::invalid_value, "timer.timer_ref"};
}

// Head H, changed by the row's own setup only.
ApplicationStateSnapshot head() {
    return {
        "h0", {"rows-state", QByteArray("", 0)},
        R,    {core::TimerLifecycle::Active, core::CountdownPhase::Main, 3600000, 120000, false},
        0,    {{ApplicationBalanceKind::score, track_ref, 0}}};
}

// Clock K. Each advance is counted; a row may script the cut.
class FakeClock final : public RuleCreditClock {
  public:
    int asked = 0;
    std::int64_t elapsed_ms = 0; // Main counted down before the cut.
    bool paused = false;
    bool finished = false;
    bool unavailable = false;
    std::optional<RuleCreditCut> advance(const SqliteWorkSession &,
                                         const ApplicationStateSnapshot &h) override {
        ++asked;
        if (unavailable)
            return std::nullopt;
        RuleCreditCut cut{h, {}, {}, paused};
        if (elapsed_ms != 0 || finished) {
            cut.advanced.token = h.token + "-cut";
            cut.advance_explanation = "fake-clock";
            cut.advanced.timer.main_remaining_ms -= elapsed_ms;
        }
        if (finished) {
            cut.advanced.timer.lifecycle = core::TimerLifecycle::Finished;
            cut.advanced.timer.main_remaining_ms = 0;
            cut.transitions = {core::TimerTransition::MainExpired, core::TimerTransition::Finished};
        }
        return cut;
    }
};

MigrationResult migrate(SqliteWriter &writer, MigrationManifest manifest) {
    const auto state = std::make_shared<std::optional<MigrationResult>>();
    const auto admitted = SqliteMigrationRunner::enqueue(
        writer, {MigrationMode::advance, std::move(manifest), {}, {}},
        [state](MigrationResult r) { *state = std::move(r); });
    require(admitted.error == StorageError::none && admitted.reason == MigrationReason::none,
            "Bundle migration admitted");
    require(QTest::qWaitFor([state] { return state->has_value(); }, 10000),
            "Bundle migration completes");
    return std::move(**state);
}

// A real store at the bundle repository head, with head `h` (and its configuration) when given.
struct Store {
    QTemporaryDir directory;
    QString path{directory.filePath("rules-action-owner.sqlite")};
    SqliteWriter writer;
    explicit Store(std::optional<ApplicationStateSnapshot> h = head()) {
        require(directory.isValid(), "Disposable store directory");
        require(writer.open(path) == StorageError::none, "Real writer opens");
        const auto migrated = migrate(writer, application_bundle_repository_manifest());
        require(migrated.reason == MigrationReason::none &&
                    migrated.work.transaction == TransactionOutcome::committed,
                "Bundle repository head");
        if (!h)
            return;
        const auto seeded = qt_test_support::run_work(
            writer,
            [&](SqliteWorkContext context) -> QVariant {
                const auto s = context.begin();
                require(SqliteRetainedContextStore(s).retain(
                            {{RetainedKind::configuration, h->configuration_ref},
                             "configuration",
                             {}}) == RetainDisposition::inserted,
                        "Configuration retained");
                require(SqliteApplicationBundleStore(s).retain_initial_state(*h) ==
                            SqliteBundleInitialDisposition::inserted,
                        "Head H seeded");
                s.commit();
                return 1;
            },
            10000);
        require(seeded.transaction == TransactionOutcome::committed, "Head seed commits");
    }
    // One writer work: `body` runs on the session, which is then rolled back. An exception from
    // `body` is rethrown here, after the work has ended.
    template <class Body> void work(Body body) {
        std::exception_ptr error;
        (void)qt_test_support::run_work(
            writer,
            [&](SqliteWorkContext context) -> QVariant {
                const auto s = context.begin();
                try {
                    body(s);
                } catch (...) {
                    error = std::current_exception();
                }
                try {
                    s.rollback();
                } catch (...) {
                }
                return 1;
            },
            10000);
        if (error)
            std::rethrow_exception(error);
    }
    // Rows in every table of the store; only a precondition count, never an expected value.
    qint64 rows() {
        qint64 total = 0;
        work([&](const SqliteWorkSession &s) {
            for (const auto &table :
                 s.execute({"SELECT name FROM sqlite_master WHERE type='table'", {}}))
                total +=
                    s.execute({"SELECT count(*) FROM main.\"" + table.at(0).toString() + "\"", {}})
                        .at(0)
                        .at(0)
                        .toLongLong();
        });
        return total;
    }
};

// ---- Bound actions, shaped as the host's bind() (rule_chain_host.cpp). ----

core::PermissionRational rational(const std::string &v) {
    if (v == "60000")
        return {"60000", "1"};
    if (v == "30000")
        return {"30000", "1"};
    if (v == "2.5")
        return {"25", "10"};
    if (v == "250")
        return {"250", "1"};
    if (v == "1")
        return {"1", "1"};
    if (v == "-1000")
        return {"-1000", "1"};
    throw std::invalid_argument("No literal rational for " + v);
}
std::string unit_name(core::RuleDeltaUnit u) {
    return u == core::RuleDeltaUnit::milliseconds   ? "milliseconds"
           : u == core::RuleDeltaUnit::micro_points ? "micro_points"
                                                    : "whole_count";
}
// D(u, t, v): a bound fixed delta in unit u to target t with decimal v.
core::RuleBoundAction D(core::RuleDeltaUnit u, std::string t, std::string v) {
    const auto unit = unit_name(u);
    return {{"rule.delta." + unit, {{"target", t}}, {{"amount", unit, rational(v)}}},
            core::RuleDeltaAction{u, t, core::RuleFixedDelta{v}}};
}
const auto ms = core::RuleDeltaUnit::milliseconds;
const auto up = core::RuleDeltaUnit::micro_points;
const auto whole = core::RuleDeltaUnit::whole_count;
core::RuleBoundAction chat() {
    return {{"rule.chat", {{"route", "route-1"}, {"sender", "bot"}}, {}},
            core::RuleChatAction{"route-1", core::RuleChatSender::bot, "tpl", {}}};
}
core::RuleBoundAction calculation() {
    return {{"rule.delta.milliseconds", {{"target", timer_ref}}, {}},
            core::RuleDeltaAction{ms, timer_ref, core::RuleCalculation{"calc-1"}}};
}

// The unit's request for action `action` at `position` of rule rule-a.
rcs::ActionRequest request(const core::RuleBoundAction &bound, std::string action = "a1",
                           std::size_t position = 0) {
    return {{{"inst", "root"}, "root", std::nullopt, "cap", std::nullopt},
            {"rule-a", "v1", std::move(action), "v1", position},
            bound.payload,
            {}};
}

// One unit: begin_unit, then each apply in order, then unit_effects.
struct Unit {
    std::vector<core::RuleOwnerResult> results;
    rcs::UnitEffects effects;
};
Unit run_unit(Store &store, ServerFileRuleActions &owner,
              const std::vector<rcs::ActionRequest> &requests) {
    Unit out;
    store.work([&](const SqliteWorkSession &s) {
        owner.begin_unit(s);
        for (const auto &r : requests)
            out.results.push_back(owner.apply(s, r));
        out.effects = owner.unit_effects(s);
    });
    return out;
}

const core::RuleEffectObservation *observed(const core::RuleOwnerResult &r) {
    const auto *accepted = std::get_if<core::RuleOwnerAcceptance>(&r);
    return accepted ? std::get_if<core::RuleEffectObservation>(&accepted->observed) : nullptr;
}
bool time_obs(const core::RuleOwnerResult &r, const std::string &effect_ref,
              core::RuleTimeObservation expected) {
    const auto *o = observed(r);
    const auto *t = o ? std::get_if<core::RuleTimeObservation>(&o->change) : nullptr;
    return t && o->effect_ref == effect_ref && *t == expected;
}
bool refused(const core::RuleOwnerResult &r, const std::string &reason) {
    const auto *refusal = std::get_if<core::RuleOwnerRefusal>(&r);
    return refusal && refusal->opaque_reason == reason;
}
bool held(const core::RuleOwnerResult &r) {
    const auto *failure = std::get_if<core::RulePassFailure>(&r);
    return failure && *failure == core::RulePassFailure::numeric_hold;
}
bool no_effect(const rcs::UnitEffects &e) { return e.requests.empty() && e.effects.empty(); }
using CK = ApplicationComponentKind;
bool components(const ApplicationEffect &e,
                std::vector<std::tuple<CK, std::int64_t, std::optional<std::string>>> expected) {
    if (e.components.size() != expected.size())
        return false;
    for (std::size_t i = 0; i < expected.size(); ++i)
        if (e.components[i].kind != std::get<0>(expected[i]) ||
            e.components[i].units != std::get<1>(expected[i]) ||
            e.components[i].target_ref != std::get<2>(expected[i]))
            return false;
    return true;
}
// A time_addition effect at `ordinal` with main/debt/cap components.
bool time_effect(const ApplicationEffect &e, std::int64_t ordinal, Exact exact,
                 std::int64_t requested, std::optional<std::int64_t> maximum, std::int64_t main,
                 std::int64_t debt, std::int64_t cap) {
    return e.request_ordinal == ordinal &&
           e.arithmetic_role == ApplicationArithmeticRole::time_addition &&
           e.unit == core::RequestedUnit::milliseconds && e.exact_requested_units == exact &&
           e.requested_units == requested && e.rounding_residual == exact - Exact(requested) &&
           e.maximum_main_ms == maximum && !e.deficit_policy && !e.deficit_disposition &&
           e.application_explanation == "fixed" &&
           components(e, {{CK::main_delta, main, std::nullopt},
                          {CK::debt_delta, debt, std::nullopt},
                          {CK::cap_limited_time, cap, std::nullopt}});
}
core::RequestedEffect requested_effect(std::string action, std::string target,
                                       core::RequestedUnit unit, Exact exact,
                                       std::int64_t requested) {
    return {std::move(action),
            "v1",
            "rule-a",
            std::move(target),
            unit,
            false,
            exact,
            requested,
            "fixed",
            "rule-chain.no-reversal.v1"};
}

// A fixture failure (qt_test_support::require, or an owner exception a row does not expect)
// fails only its own row; QtTest would otherwise abort the executable.
template <class Row> void guarded(Row row) {
    try {
        row();
    } catch (const std::exception &error) {
        QTest::qFail(error.what(), __FILE__, __LINE__);
    } catch (...) {
        QTest::qFail("Unknown exception", __FILE__, __LINE__);
    }
}
} // namespace

class RulesActionOwner : public QObject {
    Q_OBJECT
  private slots:
    // C1: the owner checks targets.
    void c1ChecksTarget() {
        guarded([] {
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            QVERIFY(owner.checks_target());
        });
    }
    // C2: only milliseconds to timer-a and micro-points to track-a are valid targets.
    void c2ValidTargetsFollowTheFile() {
        guarded([] {
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            QVERIFY(owner.valid_target(D(ms, "timer-a", "60000")));
            QVERIFY(!owner.valid_target(D(ms, "track-a", "60000")));
            QVERIFY(!owner.valid_target(D(ms, "timer-b", "60000")));
            QVERIFY(owner.valid_target(D(up, "track-a", "250")));
            QVERIFY(!owner.valid_target(D(up, "timer-a", "250")));
            QVERIFY(!owner.valid_target(D(whole, "timer-a", "1")));
            QVERIFY(!owner.valid_target(chat()));
        });
    }
    // C3: execution permits a valid delta only while the file is resolved; never deny.
    void c3ExecutionPermitsOnlyFromTheResolvedFile() {
        guarded([] {
            FakeClock k;
            const auto f = resolved();
            ServerFileRuleActions owner(f, k);
            QVERIFY(owner.execution(D(ms, "timer-a", "60000"), "snap") == core::RuleGate::permit);
            QVERIFY(owner.execution(chat(), "snap") == core::RuleGate::unavailable);
            const auto u = unresolved();
            ServerFileRuleActions none(u, k);
            QVERIFY(none.execution(D(ms, "timer-a", "60000"), "snap") ==
                    core::RuleGate::unavailable);
            QVERIFY(none.execution(chat(), "snap") == core::RuleGate::unavailable);
        });
    }
    // C4: capability per payload.
    void c4CapabilityPerPayload() {
        guarded([] {
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            QVERIFY(owner.capability(D(ms, "timer-a", "60000")) == core::RuleCapability::supported);
            QVERIFY(owner.capability(D(up, "track-a", "250")) == core::RuleCapability::supported);
            QVERIFY(owner.capability(D(whole, "timer-a", "1")) ==
                    core::RuleCapability::unsupported);
            QVERIFY(owner.capability(calculation()) == core::RuleCapability::unsupported);
            QVERIFY(owner.capability(chat()) == core::RuleCapability::unavailable);
        });
    }
    // C5: no modifiers; the recovery read answers an engaged empty list, not nullopt.
    void c5NoModifiersAndKnownEmptyJobs() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            std::vector<std::string> modifiers{"sentinel"};
            std::optional<std::vector<rcs::UndispatchedJob>> jobs;
            store.work([&](const SqliteWorkSession &s) {
                modifiers = owner.modifiers(s);
                jobs = owner.undispatched(s);
            });
            QVERIFY(modifiers.empty());
            QVERIFY(jobs.has_value());
            QVERIFY(jobs->empty());
        });
    }
    // C6: dispatch throws std::logic_error and writes no row.
    void c6DispatchThrowsAndWritesNothing() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto before = store.rows();
            QVERIFY_THROWS_EXCEPTION(std::logic_error, owner.dispatch("job-1"));
            QCOMPARE(store.rows(), before);
        });
    }

    // A1: +60000 ms on H: accepted, one request and one time_addition effect, after main 3660000.
    void a1FixedMillisecondsCredit() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner, {request(D(ms, "timer-a", "60000"))});
            QCOMPARE(u.results.size(), std::size_t{1});
            QVERIFY(time_obs(u.results[0], "a1#1", {60000, 60000, 0, 0, 3660000}));
            const auto &e = u.effects;
            QCOMPARE(e.base_token, std::string("h0"));
            QCOMPARE(e.advanced_before.token, std::string("h0"));
            QCOMPARE(e.advanced_before.timer.main_remaining_ms, std::int64_t{3600000});
            QCOMPARE(e.requests.size(), std::size_t{1});
            QVERIFY(e.requests[0] == requested_effect("a1", "timer-a",
                                                      core::RequestedUnit::milliseconds,
                                                      Exact(60000), 60000));
            QCOMPARE(e.effects.size(), std::size_t{1});
            QVERIFY(time_effect(e.effects[0], 1, Exact(60000), 60000, std::nullopt, 60000, 0, 0));
            QVERIFY(e.transitions.empty());
            QCOMPARE(e.after.timer.main_remaining_ms, std::int64_t{3660000});
            QVERIFY(e.after.timer.lifecycle == core::TimerLifecycle::Active);
            QCOMPARE(e.after.time_debt_ms, std::int64_t{0});
            QCOMPARE(e.after.configuration_ref, R);
            QCOMPARE(e.after.balances.size(), std::size_t{1});
            QCOMPARE(e.after.balances[0].units, std::int64_t{0});
        });
    }
    // A2: the cap of 3630000 limits the credit to 30000.
    void a2CapLimitsTheCredit() {
        guarded([] {
            Store store;
            const auto f = resolved(3630000);
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner, {request(D(ms, "timer-a", "60000"))});
            QVERIFY(time_obs(u.results.at(0), "a1#1", {60000, 30000, 0, 30000, 3630000}));
            QCOMPARE(u.effects.effects.size(), std::size_t{1});
            QVERIFY(time_effect(u.effects.effects[0], 1, Exact(60000), 60000, 3630000, 30000, 0,
                                30000));
            QCOMPARE(u.effects.after.timer.main_remaining_ms, std::int64_t{3630000});
        });
    }
    // A3: a debt of 20000 is repaid first.
    void a3DebtIsRepaidFirst() {
        guarded([] {
            auto h = head();
            h.time_debt_ms = 20000;
            Store store(h);
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner, {request(D(ms, "timer-a", "60000"))});
            QVERIFY(time_obs(u.results.at(0), "a1#1", {60000, 40000, -20000, 0, 3640000}));
            QCOMPARE(u.effects.effects.size(), std::size_t{1});
            QVERIFY(time_effect(u.effects.effects[0], 1, Exact(60000), 60000, std::nullopt, 40000,
                                -20000, 0));
            QCOMPARE(u.effects.after.timer.main_remaining_ms, std::int64_t{3640000});
            QCOMPARE(u.effects.after.time_debt_ms, std::int64_t{0});
        });
    }
    // A4: "2.5" ms rounds half to even to 2; the residual 1/2 is kept.
    void a4HalfToEvenKeepsTheResidual() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner, {request(D(ms, "timer-a", "2.5"))});
            QVERIFY(time_obs(u.results.at(0), "a1#1", {2, 2, 0, 0, 3600002}));
            QCOMPARE(u.effects.requests.size(), std::size_t{1});
            QVERIFY(u.effects.requests[0] == requested_effect("a1", "timer-a",
                                                              core::RequestedUnit::milliseconds,
                                                              Exact(5) / 2, 2));
            QCOMPARE(u.effects.effects.size(), std::size_t{1});
            const auto &e = u.effects.effects[0];
            QVERIFY(time_effect(e, 1, Exact(5) / 2, 2, std::nullopt, 2, 0, 0));
            QVERIFY(e.rounding_residual == Exact(1) / 2);
        });
    }
    // A5: +250 micro-points to track-a: a direct score effect; the timer is unchanged.
    void a5MicroPointsCreditTheTrack() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner, {request(D(up, "track-a", "250"))});
            const auto *o = observed(u.results.at(0));
            QVERIFY(o);
            QCOMPARE(o->effect_ref, std::string("a1#1"));
            const auto *q = std::get_if<core::RuleQuantityObservation>(&o->change);
            QVERIFY(q);
            QCOMPARE(q->unit, std::string("micro_points"));
            QVERIFY(q->requested.numerator == "250" && q->requested.denominator == "1");
            QVERIFY(q->actual.numerator == "250" && q->actual.denominator == "1");
            QCOMPARE(u.effects.requests.size(), std::size_t{1});
            QVERIFY(u.effects.requests[0] == requested_effect("a1", "track-a",
                                                              core::RequestedUnit::micro_points,
                                                              Exact(250), 250));
            QCOMPARE(u.effects.effects.size(), std::size_t{1});
            const auto &e = u.effects.effects[0];
            QVERIFY(e.request_ordinal == 1 &&
                    e.arithmetic_role == ApplicationArithmeticRole::direct &&
                    e.unit == core::RequestedUnit::micro_points &&
                    e.exact_requested_units == Exact(250) && e.requested_units == 250 &&
                    e.rounding_residual == Exact(0) && !e.maximum_main_ms &&
                    e.application_explanation == "fixed");
            QVERIFY(components(e, {{CK::score, 250, std::string("track-a")}}));
            QCOMPARE(u.effects.after.timer.main_remaining_ms, std::int64_t{3600000});
            QCOMPARE(u.effects.after.balances.size(), std::size_t{1});
            QCOMPARE(u.effects.after.balances[0].units, std::int64_t{250});
        });
    }
    // A6: two deltas in one unit build on each other under the cap 3680000; K is asked once.
    void a6SecondDeltaBuildsOnTheFirst() {
        guarded([] {
            Store store;
            const auto f = resolved(3680000);
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner,
                                    {request(D(ms, "timer-a", "60000"), "a1", 0),
                                     request(D(ms, "timer-a", "30000"), "a2", 1)});
            QCOMPARE(u.results.size(), std::size_t{2});
            QVERIFY(time_obs(u.results[0], "a1#1", {60000, 60000, 0, 0, 3660000}));
            QVERIFY(time_obs(u.results[1], "a2#2", {30000, 20000, 0, 10000, 3680000}));
            QCOMPARE(u.effects.effects.size(), std::size_t{2});
            QVERIFY(
                time_effect(u.effects.effects[0], 1, Exact(60000), 60000, 3680000, 60000, 0, 0));
            QVERIFY(time_effect(u.effects.effects[1], 2, Exact(30000), 30000, 3680000, 20000, 0,
                                10000));
            QCOMPARE(u.effects.requests.size(), std::size_t{2});
            QCOMPARE(u.effects.requests[1].action_ref, std::string("a2"));
            QCOMPARE(u.effects.after.timer.main_remaining_ms, std::int64_t{3680000});
            QCOMPARE(k.asked, 1);
        });
    }
    // A7: K counts 10000 ms down before the cut: the credit applies to the advanced state.
    void a7CreditAppliesAtTheCut() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            k.elapsed_ms = 10000;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner, {request(D(ms, "timer-a", "60000"))});
            QVERIFY(time_obs(u.results.at(0), "a1#1", {60000, 60000, 0, 0, 3650000}));
            QCOMPARE(u.effects.base_token, std::string("h0"));
            QCOMPARE(u.effects.advanced_before.timer.main_remaining_ms, std::int64_t{3590000});
            QCOMPARE(u.effects.after.timer.main_remaining_ms, std::int64_t{3650000});
        });
    }
    // A8: nothing carries across units: begin_unit drops the earlier unit's ledger.
    void a8NothingCarriesAcrossUnits() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            rcs::UnitEffects effects;
            store.work([&](const SqliteWorkSession &s) {
                owner.begin_unit(s);
                (void)owner.apply(s, request(D(ms, "timer-a", "60000")));
                owner.begin_unit(s);
                effects = owner.unit_effects(s);
            });
            QVERIFY(no_effect(effects));
        });
    }

    // R1: a negative millisecond delta is refused.
    void r1NegativeMillisecondsAreRefused() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            const auto u = run_unit(store, owner, {request(D(ms, "timer-a", "-1000"))});
            QVERIFY(refused(u.results.at(0), "signed_timer_delta_unavailable"));
            QVERIFY(no_effect(u.effects));
        });
    }
    // R2: a Finished timer refuses time and micro-points (D5).
    void r2FinishedTimerRefuses() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            k.finished = true;
            ServerFileRuleActions owner(f, k);
            const auto time = run_unit(store, owner, {request(D(ms, "timer-a", "60000"))});
            QVERIFY(refused(time.results.at(0), "timer_finished"));
            QVERIFY(no_effect(time.effects));
            const auto points = run_unit(store, owner, {request(D(up, "track-a", "250"))});
            QVERIFY(refused(points.results.at(0), "timer_finished"));
            QVERIFY(no_effect(points.effects));
        });
    }
    // R3: a pause reason at the cut holds time and micro-points.
    void r3PausedTimerHolds() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            k.paused = true;
            ServerFileRuleActions owner(f, k);
            QVERIFY(
                held(run_unit(store, owner, {request(D(ms, "timer-a", "60000"))}).results.at(0)));
            QVERIFY(held(run_unit(store, owner, {request(D(up, "track-a", "250"))}).results.at(0)));
        });
    }
    // R4: no head yet: hold, and K is not asked.
    void r4NoHeadHolds() {
        guarded([] {
            Store store(std::nullopt);
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            QVERIFY(
                held(run_unit(store, owner, {request(D(ms, "timer-a", "60000"))}).results.at(0)));
            QCOMPARE(k.asked, 0);
        });
    }
    // R5: a head started under another configuration holds (1305.2 D11); K is not asked.
    void r5ChangedFileHolds() {
        guarded([] {
            auto h = head();
            h.configuration_ref = "server-file/1/older";
            Store store(h);
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            QVERIFY(
                held(run_unit(store, owner, {request(D(ms, "timer-a", "60000"))}).results.at(0)));
            QCOMPARE(k.asked, 0);
        });
    }
    // R6: a clock that cannot answer holds.
    void r6ClockUnavailableHolds() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            k.unavailable = true;
            ServerFileRuleActions owner(f, k);
            QVERIFY(
                held(run_unit(store, owner, {request(D(ms, "timer-a", "60000"))}).results.at(0)));
        });
    }
    // R7: a micro-point delta without the track's score balance holds.
    void r7MissingScoreBalanceHolds() {
        guarded([] {
            auto h = head();
            h.balances.clear();
            Store store(h);
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            QVERIFY(held(run_unit(store, owner, {request(D(up, "track-a", "1"))}).results.at(0)));
        });
    }
    // R8: an int64 overflow of Main or of the score holds.
    void r8OverflowHolds() {
        guarded([] {
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            auto big_main = head();
            big_main.timer.main_remaining_ms = near_max;
            Store main_store(big_main);
            QVERIFY(held(
                run_unit(main_store, owner, {request(D(ms, "timer-a", "60000"))}).results.at(0)));
            auto big_score = head();
            big_score.balances[0].units = near_max;
            Store score_store(big_score);
            QVERIFY(held(
                run_unit(score_store, owner, {request(D(up, "track-a", "60000"))}).results.at(0)));
        });
    }
    // R9: chat, a calculation delta and whole_count are refused.
    void r9OtherPayloadsAreRefused() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            for (const auto &bound : {chat(), calculation(), D(whole, "timer-a", "1")}) {
                const auto u = run_unit(store, owner, {request(bound)});
                QVERIFY(refused(u.results.at(0), "rule_action_unavailable"));
                QVERIFY(no_effect(u.effects));
            }
        });
    }
    // R10: a session the writer already ended: the original SqliteWorkFailure propagates.
    void r10SqlFailurePropagates() {
        guarded([] {
            Store store;
            const auto f = resolved();
            FakeClock k;
            ServerFileRuleActions owner(f, k);
            std::optional<WorkError> direct, from_owner;
            bool other = false;
            store.work([&](const SqliteWorkSession &s) {
                s.rollback();
                try {
                    (void)s.execute({"SELECT 1", {}});
                } catch (const SqliteWorkFailure &failure) {
                    direct = failure.error();
                }
                owner.begin_unit(s);
                try {
                    (void)owner.apply(s, request(D(ms, "timer-a", "60000")));
                } catch (const SqliteWorkFailure &failure) {
                    from_owner = failure.error();
                } catch (...) {
                    other = true;
                }
            });
            QVERIFY(direct.has_value());
            QVERIFY(!other);
            QVERIFY(from_owner.has_value());
            QVERIFY(*from_owner == *direct);
        });
    }
};

QTEST_GUILESS_MAIN(RulesActionOwner)
#include "rules_action_owner_tests.moc"
