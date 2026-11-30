// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 examples C1-C43, C30b, C38b and A1 (776.33). Expected values come from
// docs/contracts/rule-chain-state-v1.md §7, r3 G1-G10 and specification v0.45.
#include "fixture.hpp"

namespace {
using namespace rules_007;
using chain::UnitPurpose;

const Decision operator_decision{"decision-1", "operator"};

// G10 shape at 2/2: S emits E1, T emits E2 by emit-end, U's emit is cut off.
RootCapture g10() {
    return configure({2, 2}, {rule("S", Kind::cheer, {}, {spawn("to-e1", "one")}),
                              rule("T", Kind::named_event, "one", {spawn("emit-end", "two")}),
                              rule("U", Kind::named_event, "two", {spawn("more", "three")})});
}
// Captured indices of the M1 and M2 rules in milestones(): S, A, M1, M2, M3.
constexpr std::size_t m1_rule = 2, m2_rule = 3;
// R credits 5000 and emits E1 and E2; milestone rules credit 1000 (M3 also chats).
RootCapture milestones(Actions root = {add("r", 5000)}) {
    return configure({32, 256},
                     {rule("S", Kind::cheer, {}, std::move(root)),
                      rule("A", Kind::named_event, "a", {add("a", 7000), spawn("a2", "c")}),
                      rule("M1", Kind::milestone_completion, "M1", {add("m1", 1000), chat("m1c")}),
                      rule("M2", Kind::milestone_completion, "M2", {add("m2", 1000)}),
                      rule("M3", Kind::milestone_completion, "M3", {add("m3", 1000)})});
}
void stage(Scenario &s, const std::string &source, std::vector<std::string> milestones_) {
    std::uint32_t order = 1;
    for (const auto &m : milestones_)
        s.milestones.plan[source].push_back({"O" + m.substr(1) + "-" + source, m, order++});
}
// X1 is the event admitted for O1-R; its own committed pass accepted 1 of its 2 actions
// (C30, C30b; V776T-11).
bool x1_partly_performed(const ChainRows &r) {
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
bool decided(const ChainRows &r, const std::string &attempt, ClosureKind kind) {
    return std::ranges::any_of(r.closures, [&](auto &c) {
        return c.unit == attempt && c.kind == kind && c.decision == operator_decision.decision_ref;
    });
}
bool has(const std::vector<Audit> &a, AuditKind k) {
    return std::ranges::any_of(a, [&](const auto &x) { return x.kind == k; });
}
std::optional<OccurrenceDisposition> disposition(const ChainRows &r,
                                                 const std::string &occurrence) {
    const auto o = std::ranges::find_if(
        r.occurrences, [&](auto &x) { return x.occurrence.occurrence == occurrence; });
    return o == r.occurrences.end() ? std::nullopt : std::optional{o->disposition};
}
std::optional<CancellationKind> last_cancellation(const ChainRows &r, const std::string &event) {
    std::optional<CancellationKind> kind;
    for (const auto &c : r.cancellations)
        kind = c.event == event ? std::optional{c.kind} : kind;
    return kind;
}

class RulesChainState : public QObject {
    Q_OBJECT
  private slots:
    void c1CommittedRestartKeepsCutoffAndDuplicate() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", g10());
        s.run();
        const auto audits = s.host->audits().size();
        CHAIN_OK(s.restart());
        const auto r = s.rows("R");
        QCOMPARE(r.events.size(), std::size_t{3});
        QVERIFY(r.cutoff && r.cutoff->reason == chain::CutoffReason::both);
        QVERIFY(r.cutoff->chain == s.key("R") && r.cutoff->limits.maximum_depth == 2 &&
                r.cutoff->limits.maximum_generated_events == 2);
        QVERIFY(r.cutoff->last == r.events.at(2).event &&
                r.cutoff->last.binding.parent == s.event("R", 1));
        QVERIFY((r.cutoff->last.binding.cause ==
                 chain::ChainCause{chain::NamedAction{{"T", "v1", "emit-end", "v1", 0}}}));
        QVERIFY(s.host->begin_disposition(s.key("R"), s.event("R", 2)) ==
                chain::BeginDisposition::duplicate_event);
        QVERIFY(s.run().empty());
        QCOMPARE(s.rows("R").events.size(), std::size_t{3});
        QCOMPARE(s.host->audits().size(), audits);
        QCOMPARE(count(s.host->notices(), [](auto &n) { return n.kind == NoticeKind::cutoff; }),
                 std::size_t{1});
    }
    void c2PendingChildResumesWithoutRepeatingRoot() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        CHAIN_OK(s.restart());
        s.run();
        QCOMPARE(s.credit("R"), 5000);
        QCOMPARE(s.credit(s.event("R", 1)), 7000);
    }
    void c3LostAckCommittedResolvesAfterRestart() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", configure({3, 2}, {rule("S", Kind::cheer, {}, {spawn("e1", "one")}),
                                         rule("T", Kind::named_event, "one",
                                              {add("plus", 5), spawn("e2", "two")})}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        CHAIN_OK(s.lose_unit_commit_ack()); // E1's unit COMMIT, not its attempt (T776-1)
        QVERIFY(s.step().outcome == TurnOutcome::stopped);
        QVERIFY(s.step().outcome == TurnOutcome::stopped);
        CHAIN_OK(s.restart());
        const auto r = s.rows("R");
        QCOMPARE(s.credit(s.event("R", 1)), 5);
        QCOMPARE(r.events.size(), std::size_t{3});
        QVERIFY(r.cutoff && r.cutoff->reason == chain::CutoffReason::count);
        QCOMPARE(count(s.host->audits(), [](auto &a) { return a.kind == AuditKind::cutoff; }),
                 std::size_t{1});
        QCOMPARE(count(s.host->notices(), [](auto &n) { return n.kind == NoticeKind::cutoff; }),
                 std::size_t{1});
    }
    void c4LostAckAbsentHoldsThenResumeOrEnd() {
        for (const bool resume : {true, false}) {
            Scenario s;
            CHAIN_OK(s.vn());
            s.arrive("R", configure({3, 2},
                                    {rule("S", Kind::cheer, {}, {add("r", 9), spawn("e1", "one")}),
                                     rule("T", Kind::named_event, "one",
                                          {add("plus", 5), spawn("e2", "two")})}));
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            const auto e1 = s.event("R", 1);
            CHAIN_OK(s.crash_next_unit()); // the commit did not land: no unit row after restart
            QVERIFY(s.step().outcome == TurnOutcome::stopped);
            CHAIN_OK(s.restart());
            QVERIFY(s.host->begin_disposition(s.key("R"), e1) ==
                    chain::BeginDisposition::in_flight_hold);
            const auto held = s.host->review();
            QCOMPARE(held.size(), std::size_t{1});
            QVERIFY(held.at(0).reason == HoldReason::open_attempt &&
                    held.at(0).offers == (std::vector{Offer::resume, Offer::end_chain}));
            if (resume) {
                CHAIN_OK(s.host->resume(held.at(0).attempt_unit, operator_decision));
                s.run();
                QCOMPARE(s.credit(e1), 5);
                QVERIFY(decided(s.rows("R"), held.at(0).attempt_unit, ClosureKind::resumed));
                QVERIFY(has(s.host->audits(), AuditKind::decision));
            } else {
                const std::vector keys{s.key("R")};
                CHAIN_OK(s.host->end_chains(keys, operator_decision));
                QCOMPARE(s.credit(e1), 0);
                const auto r = s.rows("R");
                QVERIFY(r.terminal && decided(r, held.at(0).attempt_unit, ClosureKind::abandoned));
                QVERIFY(r.ends.size() == 1 && r.ends.at(0).kind == EndKind::operator_end &&
                        r.ends.at(0).decision == operator_decision.decision_ref);
                QVERIFY(has(s.host->audits(), AuditKind::decision));
            }
            QCOMPARE(s.credit("R"), 9);
        }
    }
    void c5UnreadableHistoryIsUnavailable() {
        for (const auto c :
             {Corruption::ordinal_gap, Corruption::undecodable_pass, Corruption::missing_capture}) {
            Scenario s;
            CHAIN_OK(s.vn());
            const auto k = s.arrive(
                "R", milestones({add("r", 5000), spawn("to-a", "a"), spawn("to-a2", "a")}));
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            CHAIN_OK(s.corrupt("R", s.event("R", 1), c));
            CHAIN_OK(s.restart());
            QVERIFY(s.host->load(s.key("R")) == ChainRefusal::history_unavailable);
            QVERIFY(std::holds_alternative<chain::Unavailable>(s.host->select(k)));
            QVERIFY(s.run().empty());
        }
    }
    void c6OperationWithoutRootIsUnavailable() {
        Scenario s;
        CHAIN_OK(s.vn());
        const auto k = s.arrive("R", milestones());
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        CHAIN_OK(s.corrupt("R", "R", Corruption::drop_root)); // only receipt and operation stay
        CHAIN_OK(s.restart());
        QVERIFY(!s.host->rows(s.key("R")));
        QVERIFY(std::holds_alternative<chain::Unavailable>(s.host->select(k)));
        QVERIFY(s.run().empty());
    }
    void c7KnownRollbackClosesWithoutReconcile() {
        Scenario s;
        CHAIN_OK(s.vn());
        const auto k = s.arrive("RK", milestones({add("r", 5000), spawn("to-a", "a")}));
        stage(s, "RK", {"M1"});
        CHAIN_OK(s.fail_next_unit());
        const auto first = s.step();
        QVERIFY(first.outcome == TurnOutcome::rolled_back && !first.reconciled);
        const auto failed = s.host->rows(s.key("RK"));
        QVERIFY(failed && failed->units.empty() && failed->closures.size() == 1 &&
                failed->closures.at(0).kind == ClosureKind::rolled_back &&
                !failed->closures.at(0).decision);
        QVERIFY(std::holds_alternative<chain::VerifiedNew>(s.host->select(k)));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QCOMPARE(s.credit("RK"), 5000);
        CHAIN_OK(s.fail_next_unit()); // a later pass
        const auto later = s.step();
        QVERIFY(later.outcome == TurnOutcome::rolled_back && !later.reconciled);
        s.group("O1-RK", GroupState::released);
        CHAIN_OK(s.fail_next_unit()); // a release unit
        const auto release = s.step();
        QVERIFY(release.outcome == TurnOutcome::rolled_back && !release.reconciled &&
                release.purpose == UnitPurpose::released_occurrences);
        QCOMPARE(count(s.rows("RK").closures,
                       [](auto &c) { return c.kind == ClosureKind::rolled_back; }),
                 std::size_t{3});
        QVERIFY(!has(s.host->audits(), AuditKind::conflict)); // no reconcile_unit after RolledBack
        s.run();
        QCOMPARE(s.credit("RK"), 5000);
        QCOMPARE(s.credit(s.event("RK", 1)), 7000);
        QCOMPARE(s.credit(s.event("RK", 2)), 1000);
    }
    void c8SecondRootForOccurrenceConflicts() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R1", milestones());
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.arrive("R2", milestones());
        s.arrivals.seeds.back().arrival.normalized_occurrence = "normalized-R1";
        QVERIFY(s.step().outcome == TurnOutcome::conflict);
        QVERIFY(!s.host->rows(s.key("R2")) || s.host->rows(s.key("R2"))->units.empty());
    }
    void c9DelayedReleaseRunsBeforePendingPasses() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        stage(s, "R", {"M1", "M2"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        CHAIN_OK(s.restart());
        const auto turns = s.run();
        QVERIFY(turns.size() >= 2 && turns.at(0).purpose == UnitPurpose::released_occurrences);
        const auto r = s.rows("R");
        const auto &x1 = r.events.at(2).event;
        QVERIFY((x1.depth == 1 && x1.ordinal == 2 &&
                 x1.binding.cause ==
                     chain::ChainCause{chain::MilestoneOccurrence{r.units.at(0).unit, "O1-R", 0}}));
        QVERIFY(turns.at(1).anchor == s.event("R", 1));
        QVERIFY(r.events.at(3).event.ordinal == 3 &&
                r.events.at(3).event.binding.parent == s.event("R", 1));
        QCOMPARE(r.events.size(), std::size_t{4});
        QVERIFY(!disposition(r, "O2-R"));
    }
    void c10ReleaseOfferedOnceOrHeld() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1", "M2"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        CHAIN_OK(s.restart());
        s.run();
        QCOMPARE(count(s.rows("R").occurrences,
                       [](auto &o) { return o.occurrence.occurrence == "O1-R"; }),
                 std::size_t{1});
        s.group("O2-R", GroupState::released);
        CHAIN_OK(s.crash_next_unit());
        QVERIFY(s.step().outcome == TurnOutcome::stopped);
        CHAIN_OK(s.restart());
        QVERIFY(s.run().empty());
        QVERIFY(!disposition(s.rows("R"), "O2-R"));
        const auto held = s.host->review();
        QVERIFY(!held.empty() && held.at(0).reason == HoldReason::open_attempt);
    }
    void c11GroupStatesMapOntoOccurrenceStates() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1", "M2", "M3", "M4"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        s.group("O2-R", GroupState::skip);
        s.group("O3-R", GroupState::review);
        s.group("O4-R", GroupState::released);
        s.group("O4-R", GroupState::stopped);
        s.run();
        QCOMPARE(s.credit(s.event("R", 1)), 1000);
        CHAIN_OK(s.reset({"M1"}, "r1"));
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        for (int pass = 0; pass < 2; ++pass) {
            s.run();
            const auto r = s.rows("R");
            QVERIFY(disposition(r, "O2-R") == OccurrenceDisposition::skipped &&
                    !disposition(r, "O3-R") &&
                    disposition(r, "O4-R") == OccurrenceDisposition::skipped);
            QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::skipped);
            QCOMPARE(r.events.size(), std::size_t{2});
            QCOMPARE(s.rows("R2").events.size(), std::size_t{1});
            CHAIN_OK(s.restart());
        }
    }
    void c12OneCutoffAuditAndNotice() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", configure({2, 256},
                                {rule("S", Kind::cheer, {}, {spawn("a", "a"), spawn("b", "b")}),
                                 rule("A", Kind::named_event, "a", {spawn("a2", "a2")}),
                                 rule("B", Kind::named_event, "b", {spawn("b2", "b2")})}));
        s.run();
        CHAIN_OK(s.restart());
        s.run();
        const auto r = s.rows("R");
        QCOMPARE(r.events.size(), std::size_t{4});
        QVERIFY(r.cutoff && r.cutoff->reason == chain::CutoffReason::depth &&
                r.cutoff->last.ordinal == 3);
        QCOMPARE(count(s.host->audits(), [](auto &a) { return a.kind == AuditKind::cutoff; }),
                 std::size_t{1});
        const auto notices = s.host->notices();
        QCOMPARE(notices.size(), std::size_t{1});
        QVERIFY(notices.at(0).chain == s.key("R") && notices.at(0).ordinal == 3);
    }
    void c13MaximaRefuseAndRetainOldLimits() {
        Scenario s;
        CHAIN_OK(s.vn());
        const ChainStoreLimits compiled;
        QVERIFY(compiled.profile.maximum.maximum_depth == 64 &&
                compiled.profile.maximum.maximum_generated_events == 1024);
        QVERIFY(compiled.profile.active_roots == 64 && compiled.profile.pending_events == 65600 &&
                compiled.profile.owned_bytes == std::size_t{1} << 29 &&
                compiled.pass_bytes == std::size_t{1} << 29);
        QVERIFY(compiled.held_pending_events == 65600 &&
                compiled.held_bytes == std::size_t{1} << 27 && compiled.closure_rows == 32 &&
                compiled.capture_bytes == 8847360 &&
                compiled.configuration_bytes == std::size_t(rule_configuration_document_limit()));
        QCOMPARE(std::size_t(rule_configuration_document_limit()), FakeArrivals::activation_limit);
        // Refusing a configuration above the profile is shipped core behaviour (rules_004
        // profile_tests: 41/3 and 2/513 against 40/512); 64/1024 is asserted above.
        s.arrive("R", configure({41, 3}, {rule("S", Kind::cheer, {}, {add("r", 1)})}));
        s.run();
        CHAIN_OK(s.restart());
        const auto r = s.rows("R");
        QVERIFY(r.limits.maximum_depth == 41 && r.limits.maximum_generated_events == 3);
    }
    void c14SecondPassUnitRollsBackWhole() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        s.run();
        const auto before = s.rows("R");
        QVERIFY(s.corrupt("R", s.event("R", 1), Corruption::second_pass) == ChainRefusal::conflict);
        const auto after = s.rows("R");
        QCOMPARE(after.units.size(), before.units.size());
        QCOMPARE(after.events.size(), before.events.size());
    }
    void c15CatalogControls() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.host.reset();
        const auto old =
            migrate(*s.writer, MigrationMode::inspect, FakeSuccessorCatalog::predecessor());
        QVERIFY(old.reason == MigrationReason::unsupported_version);
        // R1: a changed vN digest at vN's L2 position, presented to successor recognition on a
        // stopped copy (776.65; the runner refuses manifests past v22, sqlite_migrations.cpp:620).
        auto changed =
            s.successor.manifest({0,
                                  "rule-chain-state-changed",
                                  {"CREATE TABLE changed(x)"},
                                  {{"table", "changed", "changed", "CREATE TABLE changed(x)"}}});
        s.copy_store(s.path(), s.path() + ".changed");
        QVERIFY(FakeSuccessorCatalog::recognize(s.path() + ".changed", changed.steps.back()) ==
                MigrationReason::catalog_mismatch);
        // R2: one step above vN. The runner refuses any manifest longer than 22 steps before SQL
        // (sqlite_migrations.cpp:622-625), so `changed` (24 steps) is refused already.
        auto above = changed.steps.back();
        above.version += 1;
        above.id = "above-vn";
        changed.steps.append(above);
        changed.supported_starting_versions.append(above.version);
        const auto bytes = [&] { // R2: refused before SQL, so the store bytes are unchanged
            QFile file(s.path()), wal(s.path() + "-wal");
            return file.open(QIODevice::ReadOnly)
                       ? file.readAll() +
                             (wal.open(QIODevice::ReadOnly) ? wal.readAll() : QByteArray())
                       : QByteArray();
        };
        const auto before = bytes();
        QVERIFY(migrate(*s.writer, MigrationMode::advance, changed).reason ==
                MigrationReason::invalid_manifest);
        QVERIFY(!before.isEmpty() && bytes() == before);
        // R3-R7 and vN's placement after the shipped successors are tests PR 2 (776.49):
        // #943's contract fixes vN's real position.
        CHAIN_OK(s.restart());
    }
    void c16BoundsSuppressHoldAndRefuse() {
        Actions emits;
        for (int i = 1; i <= 257; ++i)
            emits.push_back(spawn("e" + std::to_string(i), "child"));
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", configure({32, 256}, {rule("S", Kind::cheer, {}, emits)}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        auto r = s.rows("R");
        QCOMPARE(r.events.size(), std::size_t{257});
        QVERIFY(r.cutoff && r.cutoff->reason == chain::CutoffReason::count &&
                r.cutoff->last.ordinal == 256);
        QVERIFY(!r.units.empty() && r.units.at(0).pass && !r.units.at(0).pass->rules.empty());
        const auto &rule0 = r.units.at(0).pass->rules.at(0);
        QVERIFY(rule0.accepted.size() == 256 && rule0.stop && rule0.stop->position == 256);
        auto tight = s.limits;
        tight.profile.owned_bytes = 65536;
        CHAIN_OK(s.restart(tight));
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::capacity_hold);
        QVERIFY(s.host->open_chains().empty());
        QCOMPARE(s.rows("R").events.size(), std::size_t{257});
        CHAIN_OK(s.corrupt("R", "R", Corruption::oversized_configuration)); // limit + 1 B
        CHAIN_OK(s.restart(ChainStoreLimits{}));
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::resource_limit);
    }
    void a1CaptureAtAuthorMaximumAcceptedOneByteOverRefused() {
        // 776.40: add rules until the next one would exceed #944's activation limit.
        // Limitation (776.44): the ~2.37 MB capture fits this fixture's 32 MiB writer
        // budget; the default StorageLimits would not (a #294 composition constraint).
        core::RuleConfigurationInput input{"cfg-a1", {32, 256}, {}};
        const auto next = [&] {
            return rule("r" + std::to_string(input.rules.size()), Kind::schedule, {}, {});
        };
        for (auto candidate = input;;
             input = candidate) { // input always fits; candidate is one more
            candidate.rules.push_back(next());
            if (FakeArrivals::encoded_bytes(candidate) > FakeArrivals::activation_limit)
                break;
        }
        const auto over = [&] {
            auto more = input;
            more.rules.push_back(next());
            return more;
        }();
        qInfo("A1 derived rule count: %zu (%zu B; one more rule: %zu B)", input.rules.size(),
              FakeArrivals::encoded_bytes(input), FakeArrivals::encoded_bytes(over));
        QVERIFY(!input.rules.empty() &&
                FakeArrivals::encoded_bytes(input) <= FakeArrivals::activation_limit &&
                FakeArrivals::encoded_bytes(over) > FakeArrivals::activation_limit);
        Scenario s;
        CHAIN_OK(s.vn());
        const auto authors = std::vector<std::string>(input.rules.size(), std::string(4096, 'a'));
        s.arrive("R", {core::validate_rule_configuration(input), authors});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::none);
        CHAIN_OK(s.corrupt("R", "R", Corruption::oversized_capture));
        CHAIN_OK(s.restart());
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::resource_limit);
    }
    void c17PrepareCommitsOrClosesUnit() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QCOMPARE(s.credit("R"), 5000);
        s.actions.bad_observation = true; // conflict variant on E1's pass
        QVERIFY(s.step().outcome == TurnOutcome::conflict);
        auto r = s.rows("R");
        QVERIFY(r.closures.size() == 1 && r.closures.at(0).kind == ClosureKind::rolled_back);
        QVERIFY(has(s.host->audits(), AuditKind::conflict));
        QVERIFY(s.run().empty()); // automatic attempts stop for the chain
        CHAIN_OK(s.restart());
        s.run();
        QCOMPARE(s.credit(s.event("R", 1)), 7000);
        // The capacity clause is C18's and the crash clause C4's and C24's (review T776-6).
    }
    void c18NamedCapacityHoldRetriesOnceAfterReport() {
        auto tight = ChainStoreLimits{};
        tight.profile.pending_events = 1;
        tight.closure_rows = 1;
        Scenario s(tight);
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::rolled_back);
        QVERIFY(s.host->rows(s.key("R")));
        auto r = *s.host->rows(s.key("R"));
        QVERIFY(r.closures.size() == 1 && r.closures.at(0).kind == ClosureKind::rolled_back);
        QVERIFY(r.events.empty() && r.units.empty() && !r.cutoff);
        QCOMPARE(s.credit("R"), 0);
        QVERIFY(s.run().empty());
        s.host->capacity_reported();
        QCOMPARE(s.run().size(), std::size_t{1});
        QVERIFY(s.run().empty());
        QVERIFY(s.host->rows(s.key("R")));
        QCOMPARE(s.host->rows(s.key("R"))->closures.size(), std::size_t{2});
        // §4: crossing the closure ceiling gives one notice and refuses nothing.
        QCOMPARE(
            count(s.host->notices(), [](auto &n) { return n.kind == NoticeKind::closure_ceiling; }),
            std::size_t{1});
    }
    void c20UpdateRollbackLosesChainRowsOnly() {
        Scenario s;
        const auto k = s.arrive("R", milestones());
        const auto backup = s.path() + ".pre-vn";
        s.copy_store(s.path(), backup);
        CHAIN_OK(s.vn());
        s.run();
        QCOMPARE(s.credit("R"), 5000);
        s.copy_store(backup, s.path());
        CHAIN_OK(s.vn());
        QVERIFY(!s.host->rows(s.key("R")));
        QVERIFY(std::holds_alternative<chain::VerifiedNew>(s.host->select(k)));
        s.run();
        QCOMPARE(s.credit("R"), 5000);
    }
    void c22HeldChainsStayClosedAndCeilingsOnlyNotify() {
        auto one = ChainStoreLimits{};
        one.profile.active_roots = 1;
        one.held_bytes = 1;
        Scenario s(one);
        CHAIN_OK(s.vn());
        s.arrive("T", milestones());
        s.arrive("H", milestones());
        stage(s, "H", {"M1"});
        s.run();
        s.group("O1-H", GroupState::review);
        CHAIN_OK(s.restart());
        QVERIFY(s.host->open_chains().empty());
        QCOMPARE(count(s.host->notices(),
                       [](auto &n) { return n.kind == NoticeKind::held_work_ceiling; }),
                 std::size_t{1});
        s.arrive("N", milestones({add("n", 1), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QVERIFY(s.host->open_chains() == std::vector{s.key("N")});
        s.group("O1-H", GroupState::released);
        QVERIFY(s.host->load(s.key("H")) == ChainRefusal::capacity_hold);
        s.run();
        QVERIFY(s.rows("N").terminal);
        QVERIFY(disposition(s.rows("H"), "O1-H") == OccurrenceDisposition::admitted);
    }
    void c23ChildCarriesAdmissionModifierContext() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", configure({32, 256},
                                {rule("S", Kind::cheer, {},
                                      {add("r", 60000), activate("x2", "M"), spawn("to-e1", "e1")}),
                                 rule("E", Kind::named_event, "e1", {add("e", 60000)})}));
        s.run();
        const auto r = s.rows("R");
        QCOMPARE(s.credit("R"), 60000);
        QVERIFY(r.events.at(0).context_modifiers.empty());
        QVERIFY(r.events.at(1).context_modifiers == std::vector<std::string>{"M"});
        QCOMPARE(s.credit(s.event("R", 1)), 120000);
    }
    void c24FirstUnitCrashHeldByReceipt() {
        Scenario s;
        CHAIN_OK(s.vn());
        const auto k = s.arrive("R", milestones());
        CHAIN_OK(s.crash_next_unit());
        QVERIFY(s.step().outcome == TurnOutcome::stopped);
        CHAIN_OK(s.restart());
        QVERIFY(s.run().empty());
        const auto held = s.host->review();
        QVERIFY(held.size() == 1 && held.at(0).receipt == k &&
                held.at(0).reason == HoldReason::first_unit);
        QVERIFY(held.at(0).offers == std::vector{Offer::resume});
        QVERIFY(!std::holds_alternative<chain::VerifiedNew>(s.host->select(k)));
        QCOMPARE(s.credit("R"), 0);
    }
    // C25 with C19 folded in (review T776-6): R's pending child is an existing chain's work.
    void c25RestoreMarkerHoldsGenerationUntilClearance() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        CHAIN_OK(FakeRestoreOwner::write_marker(*s.host, "marker-1"));
        CHAIN_OK(s.restart());
        s.arrive("RK", milestones({add("r", 60000), spawn("to-a", "a"), spawn("to-a2", "a"),
                                   chat("hello")}));
        s.run();
        QCOMPARE(s.credit("RK"), 60000);
        QVERIFY(s.rows("RK").events.size() == 3 && s.rows("RK").units.size() == 1);
        QCOMPARE(s.rows("R").units.size(), std::size_t{1});
        QVERIFY(s.actions.dispatched.empty());
        const auto held = s.host->review();
        const auto rk = std::ranges::find_if(held, [&](auto &h) { return h.chain == s.key("RK"); });
        QVERIFY(rk != held.end() && rk->reason == HoldReason::restore_marker);
        QVERIFY((rk->pending_events == std::vector{s.event("RK", 1), s.event("RK", 2)}));
        QVERIFY(std::ranges::any_of(held, [&](auto &h) { return h.chain == s.key("R"); }));
        CHAIN_OK(s.host->clear_marker("marker-1", operator_decision));
        std::vector<std::string> order; // RK's passes, in committed unit order
        for (const auto &turn : s.run())
            if (turn.chain == s.key("RK") && turn.anchor != "RK")
                order.push_back(turn.anchor);
        QVERIFY(order.size() >= 2 && order.at(0) == s.event("RK", 1) &&
                order.at(1) == s.event("RK", 2));
        QCOMPARE(s.rows("R").units.size(), std::size_t{2});
        QCOMPARE(s.credit(s.event("RK", 1)), 7000);
        QCOMPARE(s.credit(s.event("RK", 2)), 7000);
        QCOMPARE(s.actions.dispatched.size(), std::size_t{1});
        QCOMPARE(s.credit("RK"), 60000);
    }
    void c26CaptureLimitEndsGenerationOnly() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 1), spawn("to-a", "a"), spawn("to-a2", "a")}));
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = true;
        QVERIFY(s.step().outcome == TurnOutcome::committed); // A's emit of E1 is refused
        s.actions.oversized_context = false;
        const auto ended = s.rows("R"); // the end is pinned before O1 is released (V776T-10)
        QVERIFY(!ended.terminal && ended.ends.size() == 1 &&
                ended.ends.at(0).kind == EndKind::capture_limit); // terminal later [45]
        s.group("O1-R", GroupState::released); // eligible after the end: no release unit
        QCOMPARE(s.scalar("SELECT count(*) FROM rules007_groups WHERE occurrence=? AND state=?",
                          {QByteArray("O1-R"), int(GroupState::released)}),
                 1); // exactly one staged group is now released (V776T-14)
        s.run();
        const auto r = s.rows("R");
        QVERIFY(r.terminal && !disposition(r, "O1-R"));
        // Only the remaining event pass (E2) ran after the end: one attempt, one unit, no closure.
        QCOMPARE(r.attempts.size(), ended.attempts.size() + 1);
        QCOMPARE(r.closures.size(), ended.closures.size());
        QVERIFY(r.units.size() == ended.units.size() + 1 &&
                r.units.back().anchor == s.event("R", 2) &&
                r.units.back().purpose == UnitPurpose::event_pass);
        QCOMPARE(r.events.size(), std::size_t{3});
        QVERIFY(r.ends.size() == 1 && r.ends.at(0).kind == EndKind::capture_limit);
        QVERIFY(has(s.host->audits(), AuditKind::capture_limit));
        for (const std::size_t i :
             {1U, 2U}) { // C776-2: both admitted children credit and stop typed
            QCOMPARE(s.credit(s.event("R", i)), 7000);
            const auto unit =
                std::ranges::find_if(r.units, [&](auto &u) { return u.anchor == s.event("R", i); });
            QVERIFY(unit != r.units.end() && unit->pass && !unit->pass->rules.empty());
            const auto &stop = unit->pass->rules.at(0).stop;
            QVERIFY(stop && stop->detail &&
                    stop->detail->opaque_reason == "child_capture_resource_limit");
        }
        s.arrive("R2", milestones());
        s.run();
        QCOMPARE(s.credit("R2"), 5000);
    }
    void c27PreVnIntakeWithoutConfigurationIsHeld() {
        Scenario s;
        const auto k = s.arrive("R", milestones(), false);
        CHAIN_OK(s.vn());
        QVERIFY(s.run().empty());
        const auto held = s.host->review();
        QVERIFY(held.size() == 1 && held.at(0).receipt == k &&
                held.at(0).reason == HoldReason::no_root_capture);
        QVERIFY(!s.host->rows(s.key("R")) || s.host->rows(s.key("R"))->units.empty());
        QCOMPARE(s.credit("R"), 0);
    }
    void c28FirstUnitResumeAppliesOnce() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        CHAIN_OK(s.crash_next_unit());
        QVERIFY(s.step().outcome == TurnOutcome::stopped);
        CHAIN_OK(s.restart());
        QVERIFY(!s.host->review().empty());
        const auto attempt = s.host->review().at(0).attempt_unit;
        CHAIN_OK(s.host->resume(attempt, operator_decision));
        s.run();
        const auto again = s.host->resume(attempt, operator_decision); // the duplicate guard
        QVERIFY(again != ChainRefusal::none && again != ChainRefusal::not_implemented);
        s.run();
        const auto r = s.rows("R");
        QCOMPARE(s.credit("R"), 5000);
        QVERIFY(count(r.closures, [](auto &c) { return c.kind == ClosureKind::resumed; }) == 1 &&
                r.units.size() == 1);
        QVERIFY(decided(r, attempt, ClosureKind::resumed));
    }
    void c29ResetCancelsAdmittedUnpassedOccurrence() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        QVERIFY(s.step().purpose == UnitPurpose::released_occurrences);
        const auto x1 = s.event("R", 1);
        CHAIN_OK(s.reset({"M1"}, "r1"));
        expect_cancellation_unit(s.rows("R"), x1, m1_rule);
        QVERIFY(has(s.host->audits(), AuditKind::reset_cancellation));
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        s.run();
        QCOMPARE(s.credit(x1), 0);
        QCOMPARE(s.credit(s.event("R2", 1)), 1000);
    }
    void c30AuthorizedReplayRunsOnce() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.actions.refuse_chat = true; // X1 accepts 1 of 2 actions
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        s.run();
        QVERIFY(x1_partly_performed(s.rows("R")));
        CHAIN_OK(s.reset({"M1"}, "r1", true));
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        s.run();
        QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::admitted);
        QCOMPARE(s.credit(s.event("R2", 1)), 1000);
    }
    void c30bLateReplayHasNoEffectAndIsAudited() {
        for (const bool after_skip : {false, true}) {
            Scenario s;
            CHAIN_OK(s.vn());
            s.actions.refuse_chat = true; // as C30: X1 accepts 1 of 2 actions (V776T-5)
            s.arrive("R", milestones());
            stage(s, "R", {"M1"});
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            s.group("O1-R", GroupState::released);
            s.run();
            QVERIFY(x1_partly_performed(s.rows("R")));
            CHAIN_OK(s.reset({"M1"}, "r1"));
            s.arrive("R2", milestones());
            stage(s, "R2", {"M1"});
            QVERIFY(s.step().outcome == TurnOutcome::committed); // pins authorized 0
            s.group("O1-R2", GroupState::released);
            if (after_skip) { // (b): the skip row is committed before the late replay
                s.run();
                QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::skipped);
            }
            CHAIN_OK(FakeResetOwner::authorize_replay(*s.host, "M1", "r1"));
            s.run();
            QVERIFY(disposition(s.rows("R2"), "O1-R2") == OccurrenceDisposition::skipped);
            QCOMPARE(s.rows("R2").events.size(), std::size_t{1});
            QVERIFY(has(s.host->audits(), AuditKind::late_replay));
        }
    }
    void c31BatchEndWithOneDecision() {
        Scenario s;
        CHAIN_OK(s.vn());
        for (const std::string root : {"R1", "R2"}) {
            s.arrive(root, milestones());
            stage(s, root, {"M1"});
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            s.group("O1-" + root, GroupState::review);
        }
        const std::vector keys{s.key("R1"), s.key("R2")};
        CHAIN_OK(s.host->end_chains(keys, operator_decision));
        for (const std::string root : {"R1", "R2"}) {
            const auto r = s.rows(root);
            QVERIFY(r.terminal && r.ends.size() == 1 &&
                    r.ends.at(0).kind == EndKind::operator_end &&
                    r.ends.at(0).decision == "decision-1");
            QCOMPARE(s.credit(root), 5000);
        }
        QVERIFY(has(s.host->audits(), AuditKind::decision));
    }
    void c32FullyCancelledEarlierOccurrenceDoesNotBlock() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        CHAIN_OK(s.reset({"M1"}, "r1"));
        s.run();
        QVERIFY(disposition(s.rows("R"), "O1-R") == OccurrenceDisposition::skipped);
        QCOMPARE(s.rows("R").events.size(), std::size_t{1});
        s.arrive("R2", milestones());
        stage(s, "R2", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R2", GroupState::released);
        s.run();
        QCOMPARE(s.credit(s.event("R2", 1)), 1000);
    }
    // C26 is the run that continues; this is the run that restarts first. Both credit
    // E2 7000 ms (review T776-6).
    void c33CaptureLimitThenRestartCreditsTheSame() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 1), spawn("to-a", "a"), spawn("to-a2", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = true;
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = false;
        QVERIFY(!s.rows("R").terminal);
        CHAIN_OK(s.restart());
        s.run();
        const auto e2 = s.event("R", 2);
        QCOMPARE(s.credit(e2), 7000);
        const auto r = s.rows("R");
        QVERIFY(r.terminal);
        const auto unit = std::ranges::find_if(r.units, [&](auto &u) { return u.anchor == e2; });
        QVERIFY(unit != r.units.end() && unit->pass && !unit->pass->rules.empty());
        const auto &stop = unit->pass->rules.at(0).stop;
        QVERIFY(stop && stop->detail &&
                stop->detail->opaque_reason == "child_capture_resource_limit");
    }
    void c34OverLimitReleaseEndsBeforeUnit() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::released);
        s.actions.oversized_context = true;
        const auto before = s.rows("R");
        s.run();
        const auto r = s.rows("R");
        QVERIFY(r.units.size() == 1 && !disposition(r, "O1-R"));
        // No release attempt began: neither an attempt nor a closure row was added.
        QCOMPARE(r.attempts.size(), before.attempts.size());
        QCOMPARE(r.closures.size(), before.closures.size());
        QVERIFY(r.ends.size() == 1 && r.ends.at(0).kind == EndKind::capture_limit);
        QVERIFY(has(s.host->audits(), AuditKind::capture_limit));
    }
    void c35CaptureLimitThenOperatorEndKeepsBoth() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 1), spawn("to-a", "a"), spawn("to-a2", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.actions.oversized_context = true;
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QVERIFY(!s.rows("R").terminal);
        const std::vector keys{s.key("R")};
        CHAIN_OK(s.host->end_chains(keys, operator_decision));
        const auto r = s.rows("R");
        QVERIFY(r.terminal && r.ends.size() == 2);
        QVERIFY(count(r.ends, [](auto &e) { return e.kind == EndKind::capture_limit; }) == 1 &&
                count(r.ends, [](auto &e) { return e.kind == EndKind::operator_end; }) == 1);
    }
    void c37SkipBeforeProjectionIsProjectedOnce() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O1-R", GroupState::skip);
        CHAIN_OK(s.restart());
        s.run();
        const auto r = s.rows("R");
        QVERIFY(count(r.occurrences, [](auto &o) {
                    return o.disposition == OccurrenceDisposition::skipped;
                }) == 1);
        QVERIFY(r.events.size() == 1 && r.terminal);
    }
    // C38 (restart) and C38b (no restart) in one body (review T776-6).
    void c38CancelledSiblingFreesPendingWithAndWithoutRestart() {
        for (const bool restart : {true, false}) {
            auto two = ChainStoreLimits{};
            two.profile.pending_events = 2;
            Scenario s(two);
            CHAIN_OK(s.vn());
            s.arrive("R", milestones({add("r", 1), spawn("to-a", "a")}));
            stage(s, "R", {"M1"});
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            s.group("O1-R", GroupState::released);
            QVERIFY(s.step().purpose == UnitPurpose::released_occurrences);
            const auto x1 = s.event("R", 2);
            CHAIN_OK(s.reset({"M1"}, "r1"));
            if (restart)
                CHAIN_OK(s.restart());
            else // the open view is replaced before E1's turn [61]
                QVERIFY(s.host->begin_disposition(s.key("R"), x1) ==
                        chain::BeginDisposition::duplicate_event);
            const auto turns = s.run();
            QVERIFY(std::ranges::none_of(
                turns, [](auto &t) { return t.outcome == TurnOutcome::rolled_back; }));
            QCOMPARE(s.credit(s.event("R", 1)), 7000);
            QCOMPARE(s.rows("R").events.size(), std::size_t{4});
            expect_cancellation_unit(s.rows("R"), x1, m1_rule);
        }
    }
    // Variants: M expires before the release (with and without a restart), and a control
    // where M is still active at the release turn (V776T-7: not the parent's context).
    void c39ReleaseChildTakesReleaseTurnContext() {
        for (const auto [expire, restart] :
             {std::pair{true, false}, {true, true}, {false, false}}) {
            Scenario s;
            CHAIN_OK(s.vn());
            s.arrive("R",
                     configure({32, 256},
                               {rule("S", Kind::cheer, {}, {add("r", 1), activate("x2", "M")}),
                                rule("M2", Kind::milestone_completion, "M2", {add("m2", 60000)})}));
            stage(s, "R", {"M2"});
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            if (expire)
                s.expire("M");
            if (restart)
                CHAIN_OK(s.restart());
            s.group("O2-R", GroupState::released);
            s.run();
            QCOMPARE(s.credit(s.event("R", 1)), expire ? 60000 : 120000);
            QVERIFY(s.rows("R").events.at(1).context_modifiers ==
                    (expire ? std::vector<std::string>{} : std::vector<std::string>{"M"}));
        }
    }

  private:
    // C40 base: X1's attempt open after a crash, X2 admitted and not passed,
    // then a reset of M1 and M2. O3 is released afterwards in X1's chain.
    static void reset_over_open_attempt(Scenario &s, bool commit_x1) {
        CHAIN_OK(s.vn());
        s.arrive("R", milestones());
        stage(s, "R", {"M1", "M2", "M3"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        for (const std::string occurrence : {"O1-R", "O2-R"}) {
            s.group(occurrence, GroupState::released);
            QVERIFY(s.step().purpose == UnitPurpose::released_occurrences);
        }
        if (commit_x1) {
            QVERIFY(s.step().outcome == TurnOutcome::committed);
            CHAIN_OK(s.corrupt("R", s.event("R", 1), Corruption::hide_unit));
        } else {
            CHAIN_OK(s.crash_next_unit());
            QVERIFY(s.step().outcome == TurnOutcome::stopped);
        }
        CHAIN_OK(s.restart());
        CHAIN_OK(s.reset({"M1", "M2"}, "r1"));
        const auto r = s.rows("R");
        QVERIFY(last_cancellation(r, s.event("R", 1)) == CancellationKind::pending);
        QVERIFY(last_cancellation(r, s.event("R", 2)) == CancellationKind::applied);
    }
  private slots:
    void c40ResetOverOpenAttemptHoldsWholeChain() {
        auto one = ChainStoreLimits{};
        one.profile.active_roots = 1;
        one.held_pending_events = 0; // §4: the held chain's pending work crosses the ceiling
        Scenario s(one);
        reset_over_open_attempt(s, false);
        if (QTest::currentTestFailed())
            return;
        CHAIN_OK(s.restart());
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::none); // no conflict
        QVERIFY(s.host->open_chains().empty());                  // C776-4: held, not counted
        s.group("O3-R", GroupState::released);                   // waits behind X1 (in_flight_hold)
        s.arrive("R2", milestones());
        s.run();
        QCOMPARE(s.credit("R2"), 5000);
        QVERIFY(!disposition(s.rows("R"), "O3-R"));
        QVERIFY(std::ranges::any_of(s.host->review(), [](auto &h) {
            return h.reason == HoldReason::pending_cancellation;
        }));
        QCOMPARE(count(s.host->notices(),
                       [](auto &n) { return n.kind == NoticeKind::held_work_ceiling; }),
                 std::size_t{1}); // notice only: R2 above was admitted
        expect_cancellation_unit(s.rows("R"), s.event("R", 2), m2_rule);
    }
    void c41PendingCancellationVoidedByCommitWitness() {
        Scenario s;
        reset_over_open_attempt(s, true);
        if (QTest::currentTestFailed())
            return;
        const auto x1 = s.event("R", 1);
        CHAIN_OK(s.corrupt("R", x1, Corruption::reveal_unit));
        CHAIN_OK(s.restart());
        QVERIFY(last_cancellation(s.rows("R"), x1) == CancellationKind::voided);
        QCOMPARE(s.credit(x1), 1000);
    }
    void c42PendingCancellationAppliedByRollbackWitness() {
        Scenario s;
        reset_over_open_attempt(s, false);
        if (QTest::currentTestFailed())
            return;
        const auto x1 = s.event("R", 1);
        CHAIN_OK(s.corrupt("R", x1, Corruption::closure_rolled_back));
        CHAIN_OK(s.restart());
        s.run();
        expect_cancellation_unit(s.rows("R"), x1, m1_rule);
        QCOMPARE(s.credit(x1), 0);
    }
    void c43OperatorAppliesPendingCancellationAtomically() {
        Scenario s;
        reset_over_open_attempt(s, false);
        if (QTest::currentTestFailed())
            return;
        const auto x1 = s.event("R", 1);
        const auto held = s.host->review();
        QVERIFY(held.size() == 1 &&
                held.at(0).offers == std::vector{Offer::apply_reset_cancellation});
        QVERIFY(s.host->resume(held.at(0).attempt_unit, operator_decision) ==
                ChainRefusal::not_offered);
        // The decision writes the closure, the cancellation unit's attempt, the unit and
        // _cancellations in one transaction (§6 reset transaction; review T776-14). The ack of
        // the first COMMIT that writes any of those rows is lost (an audit-only transaction is
        // not targeted), so a split decision leaves rows missing (T776-15, V776T-1).
        CHAIN_OK(s.lose_decision_commit_ack());
        const auto applied = s.host->apply_reset_cancellation(s.key("R"), x1, operator_decision);
        QVERIFY(applied != ChainRefusal::none && applied != ChainRefusal::not_implemented);
        QVERIFY(s.step().outcome == TurnOutcome::stopped); // the fault was consumed: fail-closed
        CHAIN_OK(s.restart());
        const auto r = s.rows("R");
        QVERIFY(decided(r, held.at(0).attempt_unit, ClosureKind::abandoned));
        expect_cancellation_unit(r, x1, m1_rule);
        QVERIFY(r.ends.empty());
        s.group("O3-R", GroupState::released);
        s.run();
        QVERIFY(disposition(s.rows("R"), "O3-R") == OccurrenceDisposition::admitted);
    }
    void b3SelectsTheRules007FixtureList();
};
} // namespace

// B3 witness (K18, V776F-1). It is defined here, after every frozen case, so no frozen line
// moves. This executable links the real leaf under SUBATHON_SUCCESSOR_FIXTURE_CATALOG, so the
// selected list is the rules_007 fixture list: one entry, fixture vN at v23 + 1. The empty
// production list fails it.
#include "sqlite_successor_catalog.hpp"
#include "successor/rule_chain_vn_ddl.hpp"

namespace {
void RulesChainState::b3SelectsTheRules007FixtureList() {
    namespace sd = subathon::server::detail;
    const auto &list = sd::sqlite_successor_catalog();
    QCOMPARE(list.entries.size(), std::size_t{1});
    QCOMPARE(list.entries.front().version, sd::sqlite_v23_step_data().version + 1);
    QVERIFY(list.entries.front().id == rules_007_successor::vn_id);
}
} // namespace

QTEST_GUILESS_MAIN(RulesChainState)
#include "chain_state_tests.moc"
