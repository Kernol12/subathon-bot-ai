// SPDX-License-Identifier: GPL-3.0-or-later
#include "adjustment_cases.hpp"
#include "credit_fixture.hpp"
#include "live_arrival_cases.hpp"
#include "reviewed_attempt_cases.hpp"
#include "reviewed_credit_cases.hpp"
#include "reviewed_decision_cases.hpp"
#include "timer_limit_cases.hpp"

using namespace api009a4;
namespace {
bool credited(Credit &c) {
    return c.follows(85000) && c.r.count("subathon_app_operations") == 1 &&
           c.r.count("subathon_rule_chain_units") == 1 && c.r.count("subathon_receipts") == 1 &&
           c.r.count("subathon_contributions") == 1 && c.r.count("subathon_app_jobs") == 0 &&
           c.r.inspect(
               R"(SELECT i.phase,o.subject_kind,q.action_ref,q.action_version_ref,q.rule_ref,q.target_ref,q.requested_units
FROM subathon_rule_intake i JOIN subathon_app_operations o USING(receipt_id,contribution_id)
JOIN subathon_app_claims a USING(operation_scope,operation_ref,subject_kind)
JOIN subathon_rule_chain_units u USING(operation_scope,operation_ref,receipt_id)
JOIN subathon_app_effects e USING(operation_scope,operation_ref,plan_ref,plan_revision)
JOIN subathon_plan_requests q ON q.plan_ref=e.plan_ref AND q.revision=e.plan_revision AND q.ordinal=e.request_ordinal
WHERE a.subject_id=o.contribution_id AND u.pass_document IS NOT NULL AND e.requested_units=5000)") ==
               SqlRows{{4, 0, QByteArray("add"), QByteArray("1"), QByteArray("sub"),
                        QByteArray("main"), 5000}};
}
// #1624: `n` cheers in one server run, each with its own receipt, original claim, rule pass and
// applied 5,000 ms. Fixed time, so the timer holds exactly the sum.
bool creditedEach(Credit &c, int n) {
    for (const auto *table :
         {"subathon_receipts", "subathon_contributions", "subathon_app_operations",
          "subathon_app_claims", "subathon_rule_chain_units", "subathon_app_effects"})
        if (c.r.count(table) != n)
            return false;
    return c.follows(80000 + 5000 * n) && !c.r.count("subathon_app_jobs") &&
           c.r.inspect(
               R"(SELECT count(*),count(DISTINCT i.receipt_id),count(DISTINCT a.subject_id),count(DISTINCT u.root_ref)
FROM subathon_rule_intake i JOIN subathon_app_operations o USING(receipt_id,contribution_id)
JOIN subathon_app_claims a USING(operation_scope,operation_ref,subject_kind)
JOIN subathon_rule_chain_units u USING(operation_scope,operation_ref,receipt_id)
JOIN subathon_app_effects e USING(operation_scope,operation_ref,plan_ref,plan_revision)
JOIN subathon_plan_requests q ON q.plan_ref=e.plan_ref AND q.revision=e.plan_revision AND q.ordinal=e.request_ordinal
JOIN subathon_app_components p USING(operation_scope,operation_ref,request_ordinal)
WHERE i.phase=4 AND o.operation_kind=0 AND o.subject_kind=0 AND a.subject_id=o.contribution_id
AND u.pass_document IS NOT NULL AND q.rule_ref=X'737562' AND q.target_ref=X'6D61696E'
AND e.requested_units=5000 AND p.component_kind=0 AND p.units=5000)") == SqlRows{{n, n, n, n}};
}
// #1783: a live, enrolled Intake without a network, as Recovery builds it, kept until drained.
struct LiveIntake final : Recovery {
    std::unique_ptr<Intake> intake;
    LiveIntake(Credit &c, const IntakePolicy::Enrollment &enrollment) {
        ProviderIO offline{[](auto) { return std::unique_ptr<websocket_client::Port>{}; }, *this,
                           [] { return twitch_eventsub_session::Now{0, 1000}; }, [](auto, auto) {}};
        IntakePolicy policy{"I", [] { return "1001"; }, nullptr, rs::ChainStoreLimits{}, {}, {}};
        policy.enrollment = enrollment;
        intake = std::make_unique<Intake>(*c.r.program, offline, policy);
        intake->enroll();
    }
    ~LiveIntake() override {
        auto drained = std::make_shared<bool>();
        intake->stop([drained] { *drained = true; });
        (void)QTest::qWaitFor([drained] { return *drained; }, 10000);
    }
    IntakeState drive() {
        return awaitResult<IntakeResult>([&](auto done) { intake->drive(done); }).state;
    }
    // Waits only until no turn is left. It starts none.
    RulePorts &settled() {
        require(QTest::qWaitFor([&] { return intake->idle_rules() != nullptr; }, 10000),
                "intake settled");
        return *intake->idle_rules();
    }
};
// Receives 1..n while the timer runs, then pauses before the first rule turn.
IntakePolicy::Enrollment pausedBeforeCredit(Credit &c, int n) {
    IntakePolicy::Enrollment enrollment;
    {
        Cheer lane(c);
        enrollment = {lane.cfg, lane.reg.registry_revision, "activation"};
        for (int i = 1; i <= n; ++i)
            lane.ready(i);
    }
    c.manual(true);
    return enrollment;
}
QByteArray receiptId(int i) { return QByteArray(7, '\0') + char(i); }
// Receipts 1..n each wait in phase 2 with one stop, `attempts` closed attempts and no credit.
bool stoppedEach(Credit &c, const RulePorts &rules, int n, int attempts) {
    const auto held = rules.held().held;
    if (!held || int(held->size()) != n)
        return false;
    SqlRows rows;
    for (int i = 1; i <= n; ++i) {
        rows.append({receiptId(i), 2, attempts, attempts});
        if (std::ranges::count_if(*held, [&](const auto &item) {
                return item.receipt == core::ReceiptId{std::uint64_t(i)} &&
                       item.reason == rs::HoldReason::automatic_attempts_stopped &&
                       item.cause == rs::StopCause::writer_rollback;
            }) != 1)
            return false;
    }
    for (const auto *table : {"subathon_app_operations", "subathon_app_claims",
                              "subathon_app_effects", "subathon_rule_chain_units"})
        if (c.r.count(table))
            return false;
    return c.follows(80000) &&
           c.r.inspect(R"(SELECT i.receipt_id,i.phase,count(a.unit_ref),count(k.unit_ref)
FROM subathon_rule_intake i LEFT JOIN subathon_rule_chain_attempts a USING(receipt_id)
LEFT JOIN subathon_rule_chain_closures k ON k.installation_ref=a.installation_ref
AND k.root_ref=a.root_ref AND k.unit_ref=a.unit_ref AND k.kind=0
GROUP BY i.receipt_id ORDER BY i.receipt_id)") == rows;
}
// One credit for each of 1..n, by unit `unit` and in receipt order, after `closed` attempts each.
// The balance after each credit shows the order.
void creditedInOrder(Credit &c, const RulePorts &rules, int n, const QByteArray &unit, int closed) {
    require(creditedEach(c, n), "missing credit, main " +
                                    std::to_string(c.head().timer.main_remaining_ms) + " ms, " +
                                    std::to_string(c.r.count("subathon_app_effects")) + " effects");
    SqlRows rows;
    for (int i = 1; i <= n; ++i)
        rows.append({receiptId(i), unit, QByteArray("add"), QByteArray("1"), 80000 + 5000 * i});
    require(
        c.r.inspect(
            R"(SELECT o.receipt_id,u.unit_ref,q.action_ref,q.action_version_ref,s.main_remaining_ms
FROM subathon_app_operations o JOIN subathon_app_states s ON s.token=o.after_token
JOIN subathon_rule_chain_units u USING(operation_scope,operation_ref)
JOIN subathon_plan_requests q ON q.plan_ref=o.plan_ref AND q.revision=o.plan_revision
ORDER BY o.receipt_id)") == rows,
        "credited in receipt order");
    const auto held = rules.held().held;
    require(held && held->empty() && c.r.count("subathon_rule_chain_closures") == n * closed &&
                c.r.count("subathon_rule_chain_attempts") == n * (closed + 1),
            "no stop left and every closure kept");
}
// Continue alone must bring the credits. A later drive changes no row of the store.
void creditedAfterPause(Credit &c, LiveIntake &live, int n, const QByteArray &unit, int closed) {
    const QString captures = "SELECT receipt_id,capture_ref FROM subathon_rule_intake";
    const auto original = c.r.inspect(captures);
    c.manual(false);
    creditedInOrder(c, live.settled(), n, unit, closed);
    require(c.r.inspect(captures) == original, "original captures");
    const auto image = c.r.image();
    require(live.drive() == IntakeState::committed && c.r.image() == image, "no second credit");
}
} // namespace
class CreditTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void C12a_recover_original() {
        row([] {
            Credit c(providerFile(true, false));
            IntakePolicy::Enrollment enrollment;
            {
                Cheer lane(c);
                enrollment = {lane.cfg, lane.reg.registry_revision, "activation"};
                require(lane.receive() == ci::IntakeStatus::committed, "receipt acknowledged");
            }
            require(c.r.inspect("SELECT phase FROM subathon_rule_intake") == SqlRows{{0}} &&
                        !c.r.count("subathon_contributions"),
                    "interrupted before evidence");
            const auto original =
                c.r.inspect("SELECT receipt_id,capture_ref FROM subathon_rule_intake");
            auto result = Recovery{}.reopen(c, enrollment);
            QVERIFY(result.state == IntakeState::committed && credited(c));
            QVERIFY(result.lanes && result.lanes->configuration.execution_principal == "A");
            QCOMPARE(c.r.inspect("SELECT receipt_id,capture_ref FROM subathon_rule_intake"),
                     original);
            c.work([&](auto &s) {
                auto rules = SqliteRetainedContextStore(s).find(
                    {RetainedKind::configuration, c.file.configuration_ref});
                require(rules && rules->document == c.file.rules_document, "original RCF1");
            });
            c.reopen();
            QVERIFY(credited(c));
        });
    }
    void C12b_missing_original_author() {
        row([] {
            Credit c(providerFile(true, false));
            IntakePolicy::Enrollment enrollment;
            {
                Cheer lane(c);
                enrollment = {lane.cfg, lane.reg.registry_revision, "activation"};
                missingAuthor(lane);
            }
            const SqlRows pending{{2}};
            require(c.r.inspect("SELECT phase FROM subathon_rule_intake") == pending,
                    "phase two before restart");
            auto result = Recovery{}.reopen(c, enrollment);
            QVERIFY(result.state == IntakeState::held && result.review && result.review->held);
            const auto &held = *result.review->held;
            QVERIFY(held.size() == 1 && held.front().reason == rs::HoldReason::no_root_capture &&
                    held.front().receipt == core::ReceiptId{1});
            QCOMPARE(c.r.inspect("SELECT phase FROM subathon_rule_intake"), pending);
            QVERIFY(c.follows(80000) && !c.r.count("subathon_app_operations"));
        });
    }
    void C08_saved_before_first_drive() {
        row([] {
            Credit c(fileFor(), false);
            std::optional<RuleEntry> entry;
            std::optional<RuleTurn> first;
            bool entering = false;
            c.r.program->providers().enroll([&] {
                entering = c.r.program->unavailable() == sd::LiveUnavailable::entering;
                c.rules->start([&](auto value) {
                    entry = std::move(value);
                    c.rules->drive_one([&](auto turn) { first = std::move(turn); });
                });
            });
            c.begin();
            auto h = c.head();
            QVERIFY(entering && c.follows(80000));
            QVERIFY(QTest::qWaitFor([&] { return first.has_value(); }, 10000));
            QVERIFY(entry && entry->status == rs::ChainRefusal::none && entry->cut);
            auto &cut = entry->cut->advanced;
            QCOMPARE(entry->file_ref, c.file.file_ref);
            QCOMPARE(cut.configuration_ref, c.file.configuration_ref);
            QCOMPARE(cut.timer.main_remaining_ms, 80000);
            QCOMPARE(cut.balances.size(), 1u);
            QCOMPARE(cut.balances.front().units, 0);
            QCOMPARE(cut.balances.front().target_ref, c.file.milestones.track_ref);
            c.work([&](auto &s) {
                SqliteRetainedContextStore refs(s);
                auto rules = refs.find({RetainedKind::configuration, cut.configuration_ref});
                auto config = refs.find({RetainedKind::configuration, entry->file_ref});
                require(rules && config && rules->document == c.file.rules_document &&
                            config->document == c.file.file_document,
                        "R and R2 match the rule cut");
            });
            auto m = sd::clock_head::decode_sas1(cut.envelope.document);
            QVERIFY(m && m->basis == h.token && m->clock.observed_utc_ms == 1000 &&
                    !entry->cut->paused);
            QVERIFY(std::get<rs::Turn>(*first).outcome == Outcome::idle);
        });
    }
    void C09a_pause_at_receipt() {
        row([] {
            Credit c;
            Cheer lane(c);
            c.manual(true);
            lane.ready(1, 250, 3);
            c.manual(false);
            c.enter();
            QVERIFY(c.turn(Outcome::idle));
            QCOMPARE(c.r.inspect("SELECT phase FROM subathon_rule_intake"), (SqlRows{{3}}));
            QCOMPARE(c.r.inspect("SELECT review,application FROM subathon_contributions"),
                     (SqlRows{{0, 0}}));
            QVERIFY(c.follows(80000) && !c.r.count("subathon_app_operations"));
        });
    }
    void C09b_pause_after_capture() {
        row([] {
            Credit c;
            Cheer lane(c);
            lane.ready();
            c.enter();
            c.manual(true);
            QVERIFY(c.turn(Outcome::rolled_back));
            QVERIFY(c.turn(Outcome::rolled_back));
            auto next = std::get<rs::Turn>(c.step());
            QVERIFY(next.outcome == Outcome::idle || next.outcome == Outcome::held);
            auto held = std::get<RuleReview>(c.rules->review()).held;
            QVERIFY(held && held->size() == 1 &&
                    held->front().reason == rs::HoldReason::automatic_attempts_stopped &&
                    held->front().cause == rs::StopCause::writer_rollback &&
                    held->front().receipt == core::ReceiptId{1});
            QVERIFY(c.follows(80000) && !c.r.count("subathon_app_operations"));
        });
    }
    // #1783, C44-C48 of rule-chain-state-v1.
    void P1_credit_after_pause() {
        row([] {
            Credit c(providerFile(true, false));
            LiveIntake live(c, pausedBeforeCredit(c, 1));
            QCOMPARE(live.drive(), IntakeState::held);
            QVERIFY(stoppedEach(c, live.settled(), 1, 2));
            creditedAfterPause(c, live, 1, "U3", 2);
            QVERIFY(credited(c));
        });
    }
    void P2_several_in_receipt_order() {
        row([] {
            Credit c(providerFile(true, false));
            LiveIntake live(c, pausedBeforeCredit(c, 3));
            QCOMPARE(live.drive(), IntakeState::held);
            QVERIFY(stoppedEach(c, live.settled(), 3, 2));
            creditedAfterPause(c, live, 3, "U3", 2);
        });
    }
    void P3_second_pause_before_next_turn() {
        row([] {
            Credit c;
            Cheer lane(c);
            lane.ready();
            c.enter();
            c.manual(true);
            QVERIFY(c.turn(Outcome::rolled_back) && c.turn(Outcome::rolled_back));
            QVERIFY(c.turn(Outcome::idle) && stoppedEach(c, *c.rules, 1, 2));
            c.manual(false);
            c.manual(true);
            QVERIFY(c.turn(Outcome::idle) && stoppedEach(c, *c.rules, 1, 2));
            c.manual(false);
            const bool committed = c.turn(Outcome::committed);
            creditedInOrder(c, *c.rules, 1, "U3", 2);
            QVERIFY(committed && c.turn(Outcome::idle));
            creditedInOrder(c, *c.rules, 1, "U3", 2);
        });
    }
    void P4_restart_during_pause() {
        row([] {
            Credit c(providerFile(true, false));
            const auto enrollment = pausedBeforeCredit(c, 1);
            {
                LiveIntake live(c, enrollment);
                QCOMPARE(live.drive(), IntakeState::held);
                QVERIFY(stoppedEach(c, live.settled(), 1, 2));
            }
            c.reopen();
            LiveIntake live(c, enrollment);
            QCOMPARE(live.drive(), IntakeState::held);
            QVERIFY(stoppedEach(c, live.settled(), 1, 4));
            creditedAfterPause(c, live, 1, "U5", 4);
        });
    }
    // #1944, sqlite-setup-sections-v1.md §5: what the program hands to a new child or release at
    // its admission. No rule of a file makes a child today, so the row asks that source itself.
    // That a child keeps what it got has c1026kChildContextIsMca1 and
    // c1026oRolledBackCaptureIsNotReused of rules-007.
    void L31_new_children() {
        row([] {
            Credit c;
            const rs::RootCapture frozen{c.file.rules, {"A"}};
            auto source = live_arrival::children(*c.r.program, frozen);
            const auto admitted = [&] {
                std::optional<rs::RootCapture> found;
                c.work([&](auto &s) { found.emplace(source.in_force(s).value()); });
                return found.value();
            };
            // The one rule that adds this time, by A and under the version of `x`.
            const auto adds = [](const rs::RootCapture &root, const live_rules::Live &x,
                                 const char *time) {
                const auto &data = root.configuration.data();
                if (data.configuration_ref != x.ref.toStdString() || data.rules.size() != 1 ||
                    root.authors != std::vector<std::string>{"A"})
                    return false;
                const auto &action =
                    std::get<core::RuleDeltaAction>(data.rules[0].actions.at(0).payload);
                return std::get<core::RuleFixedDelta>(action.delta).original_decimal == time;
            };
            const auto start = live_arrival::at_start(c);
            const auto first = admitted();
            QVERIFY(adds(first, start, "5000"));
            const auto x = live_arrival::saves(c, live_arrival::more_time(c));
            const auto second = admitted();
            QVERIFY(adds(second, x, "7000"));
            const auto none = live_arrival::saves(c, live_rules::live(c.r.bytes, 2));
            const auto third = admitted();
            QVERIFY(third.configuration.data().configuration_ref == none.ref.toStdString() &&
                    third.configuration.data().rules.empty() && third.authors.empty());
            QVERIFY(adds(first, start, "5000") && adds(second, x, "7000"));
        });
    }
    // #1944: a credit that a pause stopped keeps the rules of its receipt.
    void L32_old_credit_after_a_pause() {
        row([] {
            Credit c(providerFile(true, false));
            LiveIntake live(c, pausedBeforeCredit(c, 1));
            QCOMPARE(live.drive(), IntakeState::held);
            QVERIFY(stoppedEach(c, live.settled(), 1, 2));
            live_arrival::saves(c, live_arrival::more_time(c));
            creditedAfterPause(c, live, 1, "U3", 2);
            QVERIFY(credited(c));
        });
    }
    void P5_overflow_stays_stopped() {
        row([] {
            Credit c(fileFor(80000, false, "9223372036854775808")); // 2^63 ms
            Cheer lane(c);
            lane.ready();
            c.enter();
            QVERIFY(c.turn(Outcome::rolled_back) && c.turn(Outcome::rolled_back));
            QVERIFY(c.turn(Outcome::idle) && stoppedEach(c, *c.rules, 1, 2));
            c.manual(true);
            c.manual(false);
            QVERIFY(c.turn(Outcome::idle) && stoppedEach(c, *c.rules, 1, 2));
        });
    }
    void P6_received_during_pause() {
        row([] {
            Credit c;
            Cheer lane(c);
            c.manual(true);
            lane.ready(1, 250, 3);
            c.enter();
            QVERIFY(c.turn(Outcome::idle));
            c.manual(false);
            QVERIFY(c.turn(Outcome::idle));
            QCOMPARE(c.r.inspect("SELECT phase,review,application FROM subathon_rule_intake JOIN "
                                 "subathon_contributions USING(contribution_id)"),
                     (SqlRows{{3, 0, 0}}));
            QVERIFY(c.follows(80000) && !c.r.count("subathon_rule_chain_attempts") &&
                    !c.r.count("subathon_app_operations") && !c.r.count("subathon_app_effects"));
        });
    }
    void C10a_credit_replay_restart() {
        row([] {
            Credit c;
            {
                Cheer lane(c);
                lane.ready();
                auto before = c.head();
                c.enter();
                QVERIFY(c.turn(Outcome::committed));
                auto m = sd::clock_head::decode_sas1(c.head().envelope.document);
                QVERIFY(m && m->basis == before.token && credited(c));
                auto token = c.head().token;
                QCOMPARE(lane.receive(), ci::IntakeStatus::exact_replay);
                QVERIFY(c.turn(Outcome::idle) && token == c.head().token && credited(c));
            }
            c.reopen();
            c.enter();
            QVERIFY(c.turn(Outcome::idle) && credited(c));
        });
    }
    // #1624 (a) and (d): the limits of the server program (writer_profile.hpp) and the default
    // ChainStoreLimits, whose 64 places a finished event must free. One host, never restarted.
    void C10c_more_cheers_than_places() {
        row([] {
            constexpr StorageLimits production{136, 4096, 65536, 33554432, 8192, 33554432};
            constexpr int cheers = 65;
            Credit c(fileFor(), true, production);
            Cheer lane(c, true);
            attempt::Generic g(c);
            for (int i = 1; i <= cheers; ++i) {
                lane.ready(i, 250);
                const auto turn = g.host.step();
                if (turn.outcome != Outcome::committed || !creditedEach(c, i))
                    QFAIL(qPrintable(
                        QString("cheer %1: turn outcome %2, %3 credits, %4 effects, main %5 ms")
                            .arg(i)
                            .arg(turn.outcome == Outcome::held ? "held"
                                                               : QString::number(int(turn.outcome)))
                            .arg(c.r.count("subathon_app_operations"))
                            .arg(c.r.count("subathon_app_effects"))
                            .arg(c.head().timer.main_remaining_ms)));
            }
            QVERIFY(g.host.step().outcome == Outcome::idle && g.host.open_chains().empty());
            // (d) The first cheer again, after its chain has left the list.
            const auto token = c.head().token;
            const auto effects = c.r.inspect("SELECT * FROM subathon_app_effects");
            QCOMPARE(lane.receive(1, 250), ci::IntakeStatus::exact_replay);
            QVERIFY(g.host.step().outcome == Outcome::idle && g.host.open_chains().empty());
            QVERIFY(c.head().token == token && creditedEach(c, cheers));
            QCOMPARE(c.r.inspect("SELECT * FROM subathon_app_effects"), effects);
        });
    }
    void C10b_revoked_grant() {
        row([] {
            Credit c;
            Cheer lane(c);
            lane.ready();
            c.enter();
            c.work([](auto &s) {
                auto trust = combined_permission_graph_trust();
                SqlitePermissionGraphUnit graph(s, "I", trust);
                require(graph.replace_grant_from_owner(4, {core::PermissionFactsState::complete,
                                                           {},
                                                           {{"A", {}, {}}, {"B", {}, {}}}}) ==
                            PermissionGraphWrite::staged,
                        "revoke delta GRANT");
            });
            auto result = c.step();
            auto t = std::get_if<rs::Turn>(&result);
            QVERIFY(t && t->outcome == Outcome::committed && t->chain);
            auto rows = std::get<RuleReview>(c.rules->review(t->chain)).rows;
            QVERIFY(rows && rows->units.size() == 1 && rows->units.front().pass);
            auto &rules = rows->units.front().pass->rules;
            QVERIFY(rules.size() == 1 && rules.front().accepted.empty() && rules.front().stop &&
                    rules.front().stop->refusal == core::RuleActionRefusal::authorization_hold);
            QVERIFY(c.follows(80000) && !c.r.count("subathon_app_effects"));
        });
    }
    void C11a_cap() {
        row([] {
            Credit c(fileFor(80000, true));
            Cheer lane(c);
            lane.ready();
            c.enter();
            QVERIFY(c.turn(Outcome::committed));
            QVERIFY(c.follows(82000));
            QCOMPARE(c.r.inspect("SELECT component_kind,units FROM subathon_app_components ORDER "
                                 "BY component_kind"),
                     (SqlRows{{0, 2000}, {1, 0}, {5, 3000}}));
        });
    }
    void C11b_heartbeat_unmatched_restart() {
        row([] {
            Credit c(fileFor(80000, true));
            {
                Cheer lane(c);
                lane.ready();
                precredit(c);
                auto before = c.head();
                require(c.follows(82000) &&
                            std::holds_alternative<sd::LiveCut>(c.r.program->project(before)),
                        "adopt capped head");
                // N14: after adoption one wake rereads the revision, the rearmed wake writes W5.
                require(c.r.fire({5000, 6000}) && c.r.fire({5000, 6000}), "resync and heartbeat");
                auto slot = awaitResult<sd::LiveReadOutcome>([&](auto done) {
                    require(sd::LiveClockStore::read(*c.r.writer, done) == StorageError::none,
                            "slot read");
                });
                require(slot.cut && slot.cut->heartbeat && slot.cut->heartbeat->elapsed_ms == 5000,
                        "durable heartbeat");
                lane.ready(2, 249);
                c.enter();
                QVERIFY(c.turn(Outcome::committed));
                auto m = sd::clock_head::decode_sas1(c.head().envelope.document);
                QVERIFY(m && m->basis == before.token && m->clock.observed_utc_ms == 6000 &&
                        m->clock.observation_ref !=
                            sd::clock_head::decode_sas1(before.envelope.document)
                                ->clock.observation_ref);
                QVERIFY(m->clock.segments.size() == 2 &&
                        m->clock.segments.front().elapsed_ms == 5000 &&
                        m->clock.segments.back().elapsed_ms == 0);
                QVERIFY(c.follows(77000) && c.r.count("subathon_app_effects") == 1 &&
                        c.r.count("subathon_rule_chain_units") == 2);
            }
            c.r.now = {0, 16000};
            c.reopen();
            QVERIFY(c.follows(77000));
        });
    }
    void liveFixedDecimal_data() {
        QTest::addColumn<QByteArray>("amount");
        QTest::addColumn<bool>("points");
        QTest::addColumn<int>("mainAfter");
        QTest::addColumn<int>("scoreAfter");
        QTest::newRow("time_half_even") << QByteArray("1000.5") << false << 81000 << 0;
        QTest::newRow("time_whole") << QByteArray("2500.0") << false << 82500 << 0;
        QTest::newRow("score_half_even") << QByteArray("1000.5") << true << 80000 << 1000;
        QTest::newRow("score_whole") << QByteArray("2500.0") << true << 80000 << 2500;
    }
    void liveFixedDecimal() {
        QFETCH(QByteArray, amount);
        QFETCH(bool, points);
        QFETCH(int, mainAfter);
        QFETCH(int, scoreAfter);
        row([&] {
            Credit c(fileFor(80000, false, amount, points));
            Cheer lane(c, true);
            lane.ready();
            require(c.enter().status == rs::ChainRefusal::none, "started host");
            QVERIFY(c.turn(Outcome::committed));
            const auto head = c.head();
            QCOMPARE(head.timer.main_remaining_ms, mainAfter);
            QCOMPARE(head.balances.at(0).units, scoreAfter);
            QVERIFY(c.follows(mainAfter, scoreAfter));
        });
    }
    void reviewedCredit_data() {
        QTest::addColumn<QByteArray>("example");
        const QByteArray cases =
            "A B_accept B_reject C_zero D_64 D_65 E_running E_capped F_score F_grant "
            "F_revision F_pause F_hold F_reviewer G_session G_verb G_disclosure "
            "G_absent G_grant G_restored G_author H_finished H_finished_zero "
            "H_evidence H_valuation H_settlement H_recovery H_repeated H_ordinary "
            "H_financial I_receipt I_cid I_installation I_live I_rejected I_claimed "
            "I_withheld I_context J_group J_unknown J_generated K L_journal "
            "L_after_credit L_sample M_busy M_rollback N_file N_paused";
        for (const auto &name : cases.split(' '))
            QTest::newRow(name.constData()) << name;
    }
    void reviewedCredit() {
        QFETCH(QByteArray, example);
        row([&] { preview::run(example); });
    }
    void reviewedDecision_data() {
        QTest::addColumn<int>("index");
        for (int i = 0; i < int(decision::rows.size()); ++i)
            QTest::newRow(decision::rows[i].name) << i;
    }
    void reviewedDecision() {
        QFETCH(int, index);
        row(decision::rows[index].run);
    }
    void reviewedAttempt_data() {
        QTest::addColumn<int>("index");
        for (int i = 0; i < int(attempt::rows.size()); ++i)
            QTest::newRow(attempt::rows[i].name.c_str()) << i;
    }
    void reviewedAttempt() {
        QFETCH(int, index);
        row(attempt::rows[index].run);
    }
    void C11c_debt_first() { debtCase(false); }
    void reviewedGraceDebt() { debtCase(true); }
    // #1588 part C: sqlite-timer-adjustments-v1.md, C01 to C15.
    void correction_C01_after_heartbeat() { row(correction::C01); }
    void correction_C02_debt_then_grace() { row(correction::C02); }
    void correction_C03_paused() { row(correction::C03); }
    void correction_C04_cap_and_restart() { row(correction::C04); }
    void correction_C05_changed_intent() { row(correction::C05); }
    void correction_C06_same_revision() { row(correction::C06); }
    void correction_C07_one_grant() { row(correction::C07); }
    void correction_C08_removed_right() { row(correction::C08); }
    void correction_C09_lost_commit_answer() { row(correction::C09); }
    void correction_C10_rolled_back() { row(correction::C10); }
    void correction_C11_damaged_record() { row(correction::C11); }
    void correction_C12_not_running() { row(correction::C12); }
    void correction_C13_negative_policy() { row(correction::C13); }
    void correction_C14_signed_minimum() { row(correction::C14); }
    void correction_C15_beside_a_credit() { row(correction::C15); }
    // #1845 part A: timer-limit-proposals-v1.md, A01 to A10.
    void limits_A01_read_and_revision() { row(timer_limits::A01); }
    void limits_A02_lower_maximum() { row(timer_limits::A02); }
    void limits_A03_no_reduction() { row(timer_limits::A03); }
    void limits_A04_after_heartbeat() { row(timer_limits::A04); }
    void limits_A05_beside_a_credit() { row(timer_limits::A05); }
    void limits_A06_paused_to_zero() { row(timer_limits::A06); }
    void limits_A07_in_grace() { row(timer_limits::A07); }
    void limits_A08_paused_fixed_end() { row(timer_limits::A08); }
    void limits_A09_end_already_reached() { row(timer_limits::A09); }
    void limits_A10_finished_or_other_cut() { row(timer_limits::A10); }

  private:
    static void debtCase(bool previewDebt) {
        row([=] {
            Credit c(fileFor(2000));
            Payment p(c, true);
            require(p.original() && c.follows(7000), "prior reversible 5000");
            c.r.now = {5000, 6000};
            auto correction = receipt(c, "correction", "nonfinancial-correction");
            c.work([&](auto &s) {
                auto b = fin::File::receipt_application(s, correction, "reverse");
                auto cut = fixtureCut(c, b.advanced_before);
                require(cut.advanced.timer.main_remaining_ms == 2000, "2000 remaining");
                auto q = fin::request(fin::Unit::milliseconds, -5000, "main");
                fin::File::retain_plan(s, b.intent.plan,
                                       fin::File::plain_capture(correction, {}, {q}));
                b.intent.kind = ApplicationOperationKind::reversal;
                b.intent.reversal_ref = "reverse";
                b.reversals.push_back({1,
                                       {fin::original, 1, fin::CK::main_delta},
                                       0,
                                       0,
                                       5000,
                                       -5000,
                                       1,
                                       5000,
                                       0,
                                       true});
                b.effects.push_back({1,
                                     ApplicationArithmeticRole::time_reversal,
                                     fin::Unit::milliseconds,
                                     -5000,
                                     -5000,
                                     0,
                                     {},
                                     fin::Policy::CarryTimeDebt,
                                     core::TimeReversalDisposition::Applied,
                                     "accepted reversal",
                                     {{fin::CK::main_delta, -2000, {}},
                                      {fin::CK::debt_delta, 3000, {}},
                                      {fin::CK::unapplied_time, 0, {}}}});
                b.after.timer.main_remaining_ms = 0;
                b.after.timer.phase = core::CountdownPhase::Grace;
                b.after.time_debt_ms = 3000;
                bindCut(b, cut);
                b.transitions = {core::TimerTransition::MainExpired,
                                 core::TimerTransition::GraceStarted};
                require(SqliteApplicationBundleStore(s).stage(b).disposition ==
                            SqliteBundleStageDisposition::staged,
                        "accept reversal");
            });
            require(c.follows(0, 0, 3000) && c.head().timer.phase == core::CountdownPhase::Grace &&
                        c.head().timer.grace_remaining_ms == 120000,
                    "accepted CarryTimeDebt reversal into fresh Grace");
            if (previewDebt) {
                Cheer held(c, true);
                c.manual(true);
                held.ready(1, 250, 3);
                c.enter();
                preview::Review review(c);
                review.q.subject = {{1}, {3}};
                review.checkPair(review.q.subject);
                preview::timeAward(review.award(), 5000, 2000, 3000, 0);
                return;
            }
            Cheer lane(c);
            lane.ready();
            c.enter();
            QVERIFY(c.turn(Outcome::committed));
            QVERIFY(c.follows(2000) && c.head().timer.phase == core::CountdownPhase::Main);
            QCOMPARE(
                c.r.inspect(
                    R"(SELECT component_kind,units FROM subathon_app_components JOIN subathon_rule_chain_units USING(operation_scope,operation_ref) ORDER BY component_kind)"),
                (SqlRows{{0, 2000}, {1, -3000}, {5, 0}}));
        });
    }
};
// CREDIT_PART runs one part of the rows, in their order here: `limits` those whose name begins so,
// `first` the others up to the last row before J_clear of reviewedDecision, `second` from there on.
// Without it the program runs every row.
int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    CreditTests tests;
    QTEST_SET_MAIN_SOURCE_PATH
    auto arguments = app.arguments();
    if (qEnvironmentVariableIsSet("CREDIT_PART")) {
        const auto part = qgetenv("CREDIT_PART");
        if (part != "first" && part != "second" && part != "limits")
            qFatal("CREDIT_PART is first, second or limits");
        bool second = false, any = false;
        const auto add = [&](const QByteArray &row) {
            const char *own = second ? "second" : "first";
            if (part != (row.startsWith("limits_") ? "limits" : own))
                return;
            arguments += QString::fromLatin1(row);
            any = true;
        };
        const auto *rows = tests.metaObject();
        for (int i = rows->methodOffset(); i < rows->methodCount(); ++i) {
            const auto row = rows->method(i);
            const auto name = row.name();
            if (row.methodType() != QMetaMethod::Slot || row.access() != QMetaMethod::Private ||
                row.parameterCount() || name.endsWith("_data") || name == "init")
                continue;
            if (name != "reviewedDecision") {
                add(name);
                continue;
            }
            for (const auto &one : decision::rows) {
                second = second || qstrcmp(one.name, "J_clear") == 0;
                add(name + ':' + one.name);
            }
        }
        if (!second) // In every part: otherwise the second would be empty and the first whole.
            qFatal("CREDIT_PART misses its boundary row");
        if (!any) // Without a name the program would run every row.
            qFatal("CREDIT_PART selects no row");
    }
    return QTest::qExec(&tests, arguments);
}
#include "credit_tests.moc"
