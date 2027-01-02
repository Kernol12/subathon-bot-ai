// SPDX-License-Identifier: GPL-3.0-or-later
// RULES-007 examples C1-C43, C30b, C38b and A1 (776.33). Expected values come from
// docs/contracts/rule-chain-state-v1.md §7, r3 G1-G10 and specification v0.45.
// Part (b) targets (776.86, RULES-008), split by sub-PR (1026.3 Q6): server_rules_007_chain
// runs RulesChainState (b1), server_rules_007_recovery runs RulesChainRecovery (b2).
// Author permissions ([69] I1026-AUTH, spec l.369-371): every row with actions has its rules
// authored by `author` (configure()'s default), whom FakeAuthority grants USE and GRANT for each
// bound action's exact request tuple (delta, modifier activation, chat and emit actions);
// FakeActions answers the owner-side execution, target and capability checks with permit, true and
// supported. Only c1026a to c1026d and #1113's b1113a to b1113d (a recording port) script
// otherwise; each states its own.
#include "chain_state_cases.hpp"

#include <QScopeGuard>
#include <QSqlError>

namespace {
// #1142: operate on the disposable file only while both owners are stopped.
void stopped_sql(Scenario &s, auto work) {
    s.host.reset();
    s.writer.reset();
    const auto name = "rules007-order-" + s.path();
    const auto cleanup = qScopeGuard([&] { QSqlDatabase::removeDatabase(name); });
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    db.setDatabaseName(s.path());
    require(db.open(), "Open the stopped store");
    QSqlQuery q(db);
    require(q.exec("PRAGMA foreign_keys=ON") && q.exec("PRAGMA foreign_keys") && q.next() &&
                q.value(0).toInt() == 1,
            "Enable foreign keys");
    q.finish();
    work(q);
}

// VACUUM need not renumber rows. First force and verify the opposite physical order.
void check_order(Scenario &s, const QString &table, const QString &key,
                 const std::vector<std::string> &keys, auto check) {
    const auto before = s.rows("R");
    stopped_sql(s, [&](QSqlQuery &q) {
        const auto select =
            QString("SELECT rowid,%1 FROM subathon_rule_chain_%2 ORDER BY rowid").arg(key, table);
        require(q.exec(select), "Read physical IDs");
        std::vector<qint64> ids;
        for (const auto &expected : keys) {
            require(q.next() && q.value(1).toByteArray().toStdString() == expected,
                    "Physical order matches the scripted inserts");
            const auto id = q.value(0).toLongLong();
            require(id > (ids.empty() ? 0 : ids.back()), "Positive increasing rowids");
            ids.push_back(id);
        }
        require(!q.next() && !q.lastError().isValid(), "Exactly the scripted rows");
        require(q.exec(QString("UPDATE subathon_rule_chain_%1 SET rowid=-rowid").arg(table)) &&
                    q.numRowsAffected() == int(keys.size()),
                "Reverse only the target table");
        require(q.exec(select + " DESC"), "Read reversed IDs");
        for (std::size_t i = 0; i < keys.size(); ++i)
            require(q.next() && q.value(0).toLongLong() == -ids[i] &&
                        q.value(1).toByteArray().toStdString() == keys[i],
                    "Each key has its negated rowid");
        require(!q.next() && !q.lastError().isValid(), "No extra rows after reversal");
    });
    CHAIN_OK(s.restart());
    const auto reversed = s.rows("R");
    stopped_sql(s, [](QSqlQuery &q) {
        require(q.exec("VACUUM"), "Vacuum the reversed store");
        require(q.exec("PRAGMA foreign_key_check") && !q.next() && !q.lastError().isValid(),
                "Foreign keys intact after VACUUM");
    });
    CHAIN_OK(s.restart());
    const auto vacuumed = s.rows("R");
    check(before, "before reversal");
    check(reversed, "after rowid reversal");
    check(vacuumed, "after VACUUM");
}

const std::vector<std::string> failed_units{"U1", "U2", "U3", "U4", "U5",
                                            "U6", "U7", "U8", "U9", "U10"};

core::ReceiptId ten_rollbacks(Scenario &s) {
    const auto receipt = s.arrive("R", milestones());
    for (std::size_t i = 0; i < failed_units.size(); ++i) {
        if (i >= 2) { // [75,79,80]: only the first retry is automatic.
            const auto held = s.review();
            require(held.size() == 1 && held.front().receipt == receipt &&
                        held.front().reason == HoldReason::automatic_attempts_stopped &&
                        held.front().attempt_unit == failed_units[i - 1],
                    "Current stopped first unit");
            const Decision decision{"retry-" + std::to_string(i), "operator"};
            require(s.host->resume(held.front(), decision) == ChainRefusal::none,
                    "Release one more attempt");
        }
        require(s.fail_next_unit() == ChainRefusal::none &&
                    s.step().outcome == TurnOutcome::rolled_back,
                "Known first-unit rollback");
    }
    require(s.scalar("SELECT count(*) FROM subathon_rule_chain_roots") == 0 &&
                s.rows("R").units.empty(),
            "No root or committed unit");
    return receipt;
}
} // namespace

namespace {
// The case bodies. RulesChainState below runs each one as a slot through guard() (776.95).
struct ChainCases {
    void attemptsFollowWriteOrder() {
        Scenario s;
        CHAIN_OK(s.vn());
        const auto receipt = ten_rollbacks(s);
        check_order(s, "attempts", "unit_ref", failed_units, [&](const ChainRows &r, auto phase) {
            QCOMPARE(r.attempts.size(), failed_units.size());
            for (std::size_t i = 0; i < failed_units.size(); ++i) {
                const auto &a = r.attempts[i];
                QVERIFY2(a.unit == failed_units[i] && a.receipt == receipt && a.anchor == "R",
                         phase);
            }
        });
    }

    void closuresFollowAttemptOrder() {
        Scenario s;
        CHAIN_OK(s.vn());
        ten_rollbacks(s);
        check_order(s, "closures", "unit_ref", failed_units, [](const ChainRows &r, auto phase) {
            QCOMPARE(r.closures.size(), failed_units.size());
            for (std::size_t i = 0; i < failed_units.size(); ++i) {
                const auto &c = r.closures[i];
                QVERIFY2(c.unit == failed_units[i] && c.kind == ClosureKind::rolled_back &&
                             !c.decision,
                         phase);
            }
        });
    }

    void pendingPrecedesFinalCancellation() {
        QFETCH(bool, applied);
        Scenario s;
        CHAIN_OK(s.vn());
        // A pass with no matching rules has the cancellation pass shape (§6).
        s.arrive("R", applied ? configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r", 1)})})
                              : milestones());
        stage(s, "R", {"M2"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        s.group("O2-R", GroupState::released);
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto event = s.event("R", 1);
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto units = s.rows("R").units;
        QVERIFY(units.size() == 3 && units[2].unit == "U3" && units[2].anchor == event &&
                units[2].pass && units[2].pass->rules.empty() == applied);
        const auto finalKind = applied ? CancellationKind::applied : CancellationKind::voided;
        // Seed only the read model. Reset itself belongs to #1027.
        stopped_sql(s, [&](QSqlQuery &q) {
            require(q.prepare("INSERT INTO subathon_rule_chain_cancellations(installation_ref,"
                              "root_ref,event_ref,kind,unit_ref,decision_ref) VALUES(?,?,?,?,?,?)"),
                    "Prepare cancellation fixture");
            for (const auto kind : {CancellationKind::pending, finalKind}) {
                q.bindValue(0, QByteArray("I"));
                q.bindValue(1, QByteArray("R"));
                q.bindValue(2, QByteArray::fromStdString(event));
                q.bindValue(3, int(kind));
                q.bindValue(4, kind == CancellationKind::applied
                                   ? QVariant(QByteArray("U3"))
                                   : QVariant(QMetaType::fromType<QByteArray>()));
                q.bindValue(5, QByteArray("reset-decision"));
                require(q.exec() && q.numRowsAffected() == 1, "Seed cancellation");
            }
        });
        CHAIN_OK(s.restart());
        const auto unit = applied ? std::optional<std::string>{"U3"} : std::nullopt;
        check_order(s, "cancellations", "kind", {"1", applied ? "0" : "2"},
                    [&](const ChainRows &r, auto phase) {
                        const auto &c = r.cancellations;
                        QCOMPARE(c.size(), std::size_t{2});
                        QVERIFY2(c[0].event == event && c[0].kind == CancellationKind::pending &&
                                     !c[0].unit,
                                 phase);
                        QVERIFY2(c[1].event == event && c[1].kind == finalKind && c[1].unit == unit,
                                 phase);
                    });
    }

    void occurrencesFollowReleaseThenRank() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-a", "a")}),
                                            rule("A", Kind::named_event, "a", {add("a", 1)})}));
        stage(s, "R", {"M3"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto child = s.event("R", 1);
        stage(s, child, {"M2", "M1"});
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto second = "O2-" + child;
        const auto first = "O1-" + child;
        s.group(second, GroupState::released);
        s.group(first, GroupState::released);
        const auto pair = s.step();
        QVERIFY(pair.outcome == TurnOutcome::committed &&
                pair.purpose == UnitPurpose::released_occurrences && pair.anchor == child);
        s.group("O3-R", GroupState::released);
        const auto last = s.step();
        QVERIFY(last.outcome == TurnOutcome::committed &&
                last.purpose == UnitPurpose::released_occurrences && last.anchor == "R");

        const std::vector<chain::MilestoneOccurrence> expected{
            {"U2", second, 0}, {"U2", first, 1}, {"U1", "O3-R", 0}};
        check_order(s, "occurrences", "occurrence_ref", {second, first, "O3-R"},
                    [&](const ChainRows &r, auto phase) {
                        QCOMPARE(r.occurrences.size(), expected.size());
                        for (std::size_t i = 0; i < expected.size(); ++i) {
                            const auto &o = r.occurrences[i];
                            QVERIFY2(o.occurrence == expected[i] &&
                                         o.disposition == OccurrenceDisposition::admitted &&
                                         o.event == r.events.at(i + 2).event.binding.event,
                                     phase);
                        }
                    });
    }

    void c1CommittedRestartKeepsCutoffAndDuplicate() {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", g10());
        s.run();
        const auto audits = s.audits().size();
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
        QCOMPARE(s.audits().size(), audits);
        QCOMPARE(count(s.notices(), [](auto &n) { return n.kind == NoticeKind::cutoff; }),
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
        CHAIN_OK(s.crash_restart());
        const auto r = s.rows("R");
        QCOMPARE(s.credit(s.event("R", 1)), 5);
        QCOMPARE(r.events.size(), std::size_t{3});
        QVERIFY(r.cutoff && r.cutoff->reason == chain::CutoffReason::count);
        QCOMPARE(count(s.audits(), [](auto &a) { return a.kind == AuditKind::cutoff; }),
                 std::size_t{1});
        QCOMPARE(count(s.notices(), [](auto &n) { return n.kind == NoticeKind::cutoff; }),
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
            CHAIN_OK(s.crash_restart());
            QVERIFY(s.host->begin_disposition(s.key("R"), e1) ==
                    chain::BeginDisposition::in_flight_hold);
            const auto held = s.review();
            QCOMPARE(held.size(), std::size_t{1});
            QVERIFY(held.at(0).reason == HoldReason::open_attempt &&
                    held.at(0).offers == (std::vector{Offer::resume, Offer::end_chain}));
            if (resume) {
                CHAIN_OK(s.host->resume(held.at(0), operator_decision));
                s.run();
                QCOMPARE(s.credit(e1), 5);
                QVERIFY(decided(s.rows("R"), held.at(0).attempt_unit, ClosureKind::resumed));
                QVERIFY(has(s.audits(), AuditKind::decision));
            } else {
                const std::vector keys{s.key("R")};
                CHAIN_OK(s.host->end_chains(keys, operator_decision));
                QCOMPARE(s.credit(e1), 0);
                const auto r = s.rows("R");
                QVERIFY(r.terminal && decided(r, held.at(0).attempt_unit, ClosureKind::abandoned));
                QVERIFY(r.ends.size() == 1 && r.ends.at(0).kind == EndKind::operator_end &&
                        r.ends.at(0).decision == operator_decision.decision_ref);
                QVERIFY(has(s.audits(), AuditKind::decision));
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
        QVERIFY(!has(s.audits(), AuditKind::conflict)); // no reconcile_unit after RolledBack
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
    // T44 of streamelements-live-tips-v1 (#1971): FakeArrivals has no pages and hands over no
    // contribution, so a payment with the rates F from it is refused before anything is written.
    void t44RatesWithoutPagesConflict() {
        Scenario s;
        CHAIN_OK(s.vn());
        const auto rules =
            configure({32, 256}, {rule("P", Kind::payment_received, {}, {add("p", 5000)}),
                                  rule("S", Kind::cheer, {}, {add("s", 7000)})});
        const auto payment = s.arrive("PAID", rules);
        auto &arrival = s.arrivals.seeds.back().arrival;
        arrival.kind = Kind::payment_received;
        arrival.facts = {core::RuleMoney{core::RuleMoneyField::source_amount, {"5.04", "USD"}}};
        // 1 EUR = 1.20 USD = 0.80 GBP.
        arrival.arrival_rates = core::make_effective_rate_snapshot(
            {"F",
             {},
             {},
             {{{"O", "P", "C", "R", "E", {}, {}, {}, {}},
               {{"EUR", "USD", "1.20"}, {"EUR", "GBP", "0.80"}}}},
             {},
             {core::FetchedRateConstraint{"O", 1}, core::FetchedRateConstraint{"O", 2}},
             {{{{"EUR", "1", "1"}, {"GBP", "4", "5"}, {"USD", "6", "5"}}}}});
        s.arrive("NEXT", rules);
        const auto stored = [&s] {
            QStringList out;
            for (const auto *table :
                 {"rule_chain_roots", "rule_chain_captures", "rule_chain_events",
                  "rule_chain_units", "rule_chain_attempts", "plan_headers", "plan_revisions"})
                out += QString("%1 %2").arg(table).arg(
                    s.scalar(QString("SELECT count(*) FROM subathon_%1").arg(table)));
            return out;
        };
        const auto before = stored();
        const auto refused = s.step();
        QCOMPARE(stored(), before);
        QVERIFY(refused.outcome == TurnOutcome::conflict && refused.chain == s.key("PAID"));
        const auto held = s.review();
        QVERIFY(held.size() == 1 && held[0].receipt == payment &&
                held[0].cause == StopCause::conflict);
        const auto served = s.step();
        QVERIFY(served.outcome == TurnOutcome::committed && served.chain == s.key("NEXT"));
        QCOMPARE(s.credit("NEXT"), 7000);
        QVERIFY(s.step().outcome == TurnOutcome::idle);
        const auto after = stored();
        CHAIN_OK(s.restart());
        QVERIFY(s.step().outcome == TurnOutcome::conflict);
        QCOMPARE(stored(), after);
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
        QCOMPARE(count(s.audits(), [](auto &a) { return a.kind == AuditKind::cutoff; }),
                 std::size_t{1});
        const auto notices = s.notices();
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
        QVERIFY(has(s.audits(), AuditKind::conflict));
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
        QCOMPARE(count(s.notices(), [](auto &n) { return n.kind == NoticeKind::closure_ceiling; }),
                 std::size_t{1});
    }
    void c20UpdateRollbackLosesChainRowsOnly() {
        Scenario s;
        const auto k = s.arrive("R", milestones());
        const auto backup = s.path() + ".pre-vn";
        s.copy_store(s.path(), backup);
        s.expect_arrival();
        CHAIN_OK(s.vn());
        s.run();
        QCOMPARE(s.credit("R"), 5000);
        s.copy_store(backup, s.path());
        s.expect_arrival();
        CHAIN_OK(s.vn());
        QVERIFY(!s.host->rows(s.key("R")));
        QVERIFY(std::holds_alternative<chain::VerifiedNew>(s.host->select(k)));
        s.run();
        QCOMPARE(s.credit("R"), 5000);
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
        CHAIN_OK(s.crash_restart());
        QVERIFY(s.run().empty());
        const auto held = s.review();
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
        // Q1026-C25 (1026.15, ADR-0012 revised baseline): R's E1 runs exactly once, after the
        // clearance; its pass units are counted by anchor, not R's unit total (E1's own child
        // also passes, §6 step 3).
        const auto r_e1 = s.event("R", 1);
        const auto passes_of_e1 = [&] {
            return count(s.rows("R").units, [&](const UnitRow &u) {
                return u.purpose == UnitPurpose::event_pass && u.anchor == r_e1;
            });
        };
        QCOMPARE(passes_of_e1(), std::size_t{0}); // no unit before the clearance
        QVERIFY(s.actions.dispatched.empty());
        const auto held = s.review();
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
        QCOMPARE(passes_of_e1(), std::size_t{1}); // was: R's units.size() == 2 (1026.15)
        // 1026.16: no rollback is injected here, so no C7 retry can add an attempt. E1 ran once:
        // exactly one attempt anchored on it, with no closure (the pass-unit index guards the pass
        // count; these lines guard against a second run).
        const auto after = s.rows("R");
        std::vector<std::string> e1_attempts;
        for (const auto &a : after.attempts)
            if (a.anchor == r_e1)
                e1_attempts.push_back(a.unit);
        QCOMPARE(e1_attempts.size(), std::size_t{1});
        QCOMPARE(count(after.closures,
                       [&](const ClosureRow &c) {
                           return std::ranges::find(e1_attempts, c.unit) != e1_attempts.end();
                       }),
                 std::size_t{0});
        QCOMPARE(s.credit(s.event("RK", 1)), 7000);
        QCOMPARE(s.credit(s.event("RK", 2)), 7000);
        QCOMPARE(s.actions.dispatched.size(), std::size_t{1});
        QCOMPARE(s.credit("RK"), 60000);
    }
    void c27PreVnIntakeWithoutConfigurationIsHeld() {
        Scenario s;
        const auto k = s.arrive("R", milestones(), false);
        s.expect_arrival();
        CHAIN_OK(s.vn());
        QVERIFY(s.run().empty());
        const auto held = s.review();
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
        CHAIN_OK(s.crash_restart());
        QVERIFY(!s.review().empty());
        const auto item = s.review().at(0); // [79]: resume names the held item
        const auto attempt = item.attempt_unit;
        CHAIN_OK(s.host->resume(item, operator_decision));
        s.run();
        const auto again = s.host->resume(item, operator_decision); // the duplicate guard
        QVERIFY(again != ChainRefusal::none && again != ChainRefusal::not_implemented);
        s.run();
        const auto r = s.rows("R");
        QCOMPARE(s.credit("R"), 5000);
        QVERIFY(count(r.closures, [](auto &c) { return c.kind == ClosureKind::resumed; }) == 1 &&
                r.units.size() == 1);
        QVERIFY(decided(r, attempt, ClosureKind::resumed));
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
        QVERIFY(has(s.audits(), AuditKind::decision));
    }
    void c36BoundedInternalReceiptIdentity();
    void c63OperationScopeAndKeysFollowTheContract();
    void a776StartRecoversTerminalChainAndClearedMarker();
    void c36bInternalReceiptHasOneAttemptAndStaysRefused();
    void c776a1PortThatEndsStartupSessionIsUnavailable();
    void c1026aDeniedActionStopsAtItsPosition();
    void c1026bUnavailableAuthorityStopsAtItsPosition();
    void c1026cOwnerDeniedExecutionStopsAtItsPosition();
    void c1026dSilentTargetOwnerStopsUnresolvedInput();
    void c1026eRepeatedRollbackHoldsUnitUntilRestart();
    void c1026fUnreadableChainHasNoRows();
    void c1026gFailureAfterCommitStopsAllTurns();
    void c1026hUndecodableChildConfigurationHasNoRows();
    void c1026iSecondStartIsRefusedAndKeepsHolds();
    void c1026jScratchOpenCapacityHoldIsCapacityHold();
    void c1026kChildContextIsMca1();
    void c1026lCutoffNoticeDocumentIsFramed();
    void c1026mUnavailableGroupsHoldTheChain();
    void c1026nOwnBytesCapacityHoldAtBeginIsHeld();
    void c1026oRolledBackCaptureIsNotReused();
    void c1026pNoTurnBeforeStart();
    void c1026qLostReadRollbackAckFailsClosed();
    void c1026rForeignThrowBeforeCommitIsConflict();
    void c1026sUnknownPassFormatIsUnreadable();
    void c1026tChainUnreadableMidSessionIsNotRun();
    void c1026uReleaseOwnerUnavailableInUnitHolds();
    void c1026vCouldBeginIsNullopt();
    void c1026wReadersSayUnavailable();
    void c1026xUnreadableChainIsListedPerChain();
    void c1026yResumeReleasesOneAttemptAfterRollbacks();
    void c1026ybConflictHoldIsListedAndReleasedOnce();
    void c1026zDecisionsNotOfferedWriteNothing();
    void c1026zbWithheldJobSurvivesRestart();
    void c1026zcQueuedJobDispatchesOnceAfterRestart();
    void c1026zdSendingJobIsNotDispatchedAgain();
    void c1026zeUnavailableDispatchReadIsHeldAndListed();
    void c1026zfUnavailableReadHoldsNewJobsInOrder();
    void c1026zgCapacityHeldChainIsListedAsLoadReportsIt();
    void c1026zgbOversizedChainIsListedAsLoadReportsIt();
    void c1026zlResumeNamesTheChainKeyedItem();
    void c1026zmResumeIsRefusedWhereReviewOffersOnlyEnd();
    void c1026znStoppedHoldWithUnreadableHistoryIsNotReleased();
    void c1026zoStoppedHoldAfterCapacityRestartIsNotReleased();
    void c1026zpEndChainsReadFailureIsUnavailable();
    void c1026zqTypedGroupUnavailableChainIsListed();
    void c1026zrRepeatedEndKeyIsNotOffered();
    void c1026zsGroupHoldIsListedOnlyWhileTheOwnerCannotAnswer();
    void c1026ztPendingEventChainHeldByGroupOwnerIsListed();
    void c1026zuCapacityHeldChainIsNotAGroupHold();
    void c1026zvMarkerHoldPrecedesGroupOwnerRead();
    void c1026zwStopHoldPrecedesGroupOwnerTerminalityRead();
    void c1026zxStoppedChainResumesWithoutGroupOwnerRead();
    void c1026zyStopPrecedesRestoreMarker();
    void c1026zhResumeNamesTheHeldItem();
    void c1026ziUnavailableHoldIsReleasedWithItsCause();
    void c1026zjBusyDecisionIsRetriedWithoutStopping();
    void c1026zkClosedWriterDecisionStops();
    void b1113aFixedMillisecondsDeltaBindsItsOperation();
    void b1113bFixedMicroPointsDeltaBindsItsOperation();
    void b1113cCalculationDeltaIsUnresolvedAndNotAsked();
    void b1113dConfiguredDefaultSenderIsUnresolvedAndNotAsked();
    void b1121aCreditFoldsIntoTheUnitOperation();
    void b1121bRolledBackAttemptCreditsOnceOnRetry();
    void b1121cHeldCreditAppliesOnceAfterResume();
    void b1121dOwnerDispatchIsNotHeld();
    void h1336aHeartbeatUnitWithoutEffectsCommitsTheCut();
    void h1336bUnitWithoutEffectsBeforeAHeartbeatTakesTheCut();
    void h1336cCreditThenLivePauseCommits();
    void h1336dClockUnavailableHoldsAUnitWithoutEffects();
    void h1336eUnadvancedCutReusesTheHead();
};
} // namespace

#include "chain_state_pr2a.hpp"

namespace {
// C36 (V776T-6). A 4096-byte root and a 4096-byte caller-supplied occurrence ref (776.51):
// each internal receipt is (subathon.internal, installation I, namespace, 776.50 digest), the
// chain row keeps the full occurrence ref, RULES-007's own child event refs are non-empty and at
// most 4096 bytes, the identity round-trips through the receipt reader, and a digest already
// bound to another tuple is a typed conflict. Child operation refs and the cutoff notice
// (§3.3, [52], §5 step 3) are asserted only as far as the contract fixes them (776.71 (b)):
// 64 lowercase hex, pairwise distinct, stable across a restart, and one notice per cutoff.
// Their derivation tuples are gate G776-2.
void ChainCases::c36BoundedInternalReceiptIdentity() {
    Scenario s;
    CHAIN_OK(s.vn());
    const std::string released(4096, 'q'), occurrence(4096, 'o');
    s.arrive(released, milestones());
    s.milestones.plan[released] = {{occurrence, "M1", 1}};
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    s.group(occurrence, GroupState::released);
    s.run();
    const auto q = s.rows(released);
    QVERIFY(q.occurrences.size() == 1 && q.occurrences[0].occurrence.occurrence == occurrence &&
            q.occurrences[0].event);
    const auto &x1 = *q.occurrences[0].event;
    QVERIFY(!x1.empty() && x1.size() <= 4096);
    const auto x1_row =
        std::ranges::find_if(q.events, [&](auto &e) { return e.event.binding.event == x1; });
    QVERIFY(x1_row != q.events.end());
    QVERIFY(stored_identity(s, x1_row->receipt) == internal("rule-chain.event", released, x1));
    const auto release = std::ranges::find_if(
        q.units, [](auto &u) { return u.purpose == UnitPurpose::released_occurrences; });
    QVERIFY(release != q.units.end());
    QVERIFY(stored_identity(s, release->receipt) ==
            internal("rule-chain.release", released, release->unit));
    const auto hex64 = [](const std::string &ref) {
        return ref.size() == 64 && std::ranges::all_of(ref, [](char c) {
                   return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
               });
    };
    std::set<std::string> operations;
    std::map<std::string, std::string> by_unit; // unit_ref -> operation_ref (V776P2a-4)
    for (std::size_t i = 0; i < q.units.size(); ++i) {
        QVERIFY(i == 0 || hex64(q.units[i].operation_ref)); // children here; the first unit is
        operations.insert(q.units[i].operation_ref);        // pinned by c63 (776.88)
        by_unit[q.units[i].unit] = q.units[i].operation_ref;
    }
    QCOMPARE(operations.size(), q.units.size());
    CHAIN_OK(s.restart());
    std::map<std::string, std::string> reread;
    for (const auto &u : s.rows(released).units)
        reread[u.unit] = u.operation_ref;
    QVERIFY(reread == by_unit);       // each unit keeps its own operation ref
    const std::string cut(4096, 'c'); // C12's G7 depth shape at the 4096-byte root.
    s.arrive(cut,
             configure({2, 256}, {rule("S", Kind::cheer, {}, {spawn("a", "a"), spawn("b", "b")}),
                                  rule("A", Kind::named_event, "a", {spawn("a2", "a2")}),
                                  rule("B", Kind::named_event, "b", {spawn("b2", "b2")})}));
    s.run();
    const auto notices = s.notices();
    QCOMPARE(count(notices, [&](auto &n) { return n.chain == s.key(cut); }), std::size_t{1});
    QVERIFY(std::ranges::any_of(notices, [&](auto &n) {
        return n.chain == s.key(cut) && n.kind == NoticeKind::cutoff && n.ordinal == 3;
    }));

    const std::string root(4096, 'r');
    s.arrive(root, milestones({add("r", 1), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto child = s.rows(root).events.at(1);
    const auto &event = child.event.binding.event;
    QVERIFY(!event.empty() && event.size() <= 4096);
    const auto identity = internal("rule-chain.event", root, event);
    QVERIFY(stored_identity(s, child.receipt) == identity);
    std::optional<core::ReceiptId> found; // Round trip through the receipt reader.
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            SqliteReceiptRepository readers(adopt_active_receipt_session, session);
            if (const auto record = readers.begin()->find(identity))
                found = record->id;
            return QVariant(1);
        },
        10000);
    QVERIFY(found == child.receipt);
    CHAIN_OK(s.corrupt(root, event, Corruption::foreign_digest));
    QVERIFY(s.step().outcome == TurnOutcome::conflict);
}
} // namespace

// G776-2 pins, contract [63] (776.80, 776.85, 776.88). Keys derived here, not by the codec: the
// namespace and each byte-string field through Encode::b (u32 big-endian length, then bytes),
// an integer field through Encode::u32 alone; lowercase hex SHA-256.
#include <subathon/server/delivery_jobs.hpp>
#include <subathon/server/rule_action_owner.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>

#include "../support/sas1_document.hpp"
#include "live_clock_store.hpp"

namespace {
QByteArray be32(quint32 value) {
    QByteArray bytes;
    for (int shift = 24; shift >= 0; shift -= 8)
        bytes.append(char((value >> shift) & 0xff));
    return bytes;
}
QByteArray field(std::string_view value) {
    return be32(quint32(value.size())) + QByteArray(value.data(), qsizetype(value.size()));
}
std::string key63(std::string_view ns, std::string_view root, const QByteArray &last) {
    return QCryptographicHash::hash(field(ns) + field(root) + last, QCryptographicHash::Sha256)
        .toHex()
        .toStdString();
}
std::string operation_key(std::string_view root, std::string_view unit) {
    return key63("rule-chain.operation", root, field(unit));
}
std::string notice_key(std::string_view root, quint32 ordinal) {
    return key63("rule-chain.cutoff-notice", root, be32(ordinal));
}

// Every unit of C12's chain, the root's first unit included, has operation scope I (the
// installation) and the [63] operation ref; the cutoff unit's operation carries the notice job,
// read back through the shipped job owner (SqliteDeliveryJobStore::lookup).
void ChainCases::c63OperationScopeAndKeysFollowTheContract() {
    // Oracle self-check against the contract's worked examples, byte for byte.
    QCOMPARE(operation_key("root-1", "unit-2"),
             std::string("7e59367fb05390bc3c850f3b97da46a649b22a89279c3b9871a255d33c198c34"));
    QCOMPARE(notice_key("root-1", 3),
             std::string("27458e150565f685abbffb471d343b601b9390d36076c42ca0309aa359445861"));
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R",
             configure({2, 256}, {rule("S", Kind::cheer, {}, {spawn("a", "a"), spawn("b", "b")}),
                                  rule("A", Kind::named_event, "a", {spawn("a2", "a2")}),
                                  rule("B", Kind::named_event, "b", {spawn("b2", "b2")})}));
    s.run();
    const auto r = s.rows("R");
    QVERIFY(r.cutoff && r.cutoff->last.ordinal == 3 && !r.units.empty());
    // The root's first unit is among them: the event_pass unit anchored on R's root event (§3:
    // the ordinal-0 event_ref is the root_ref), so the loop covers it (I776T-1).
    QVERIFY(std::ranges::any_of(r.units, [](const UnitRow &u) {
        return u.purpose == UnitPurpose::event_pass && u.anchor == "R";
    }));
    for (const auto &u : r.units) {
        QCOMPARE(u.operation_ref, operation_key("R", u.unit));
        QCOMPARE(s.scalar("SELECT count(*) FROM subathon_rule_chain_units WHERE "
                          "installation_ref=? AND root_ref=? AND unit_ref=? AND "
                          "operation_scope=? AND operation_ref=?",
                          {QByteArray("I"), QByteArray("R"), QByteArray::fromStdString(u.unit),
                           QByteArray("I"), QByteArray::fromStdString(u.operation_ref)}),
                 qint64(1));
    }
    bool found = false, cut_unit_checked = false;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            const auto unit = session.execute(
                {"SELECT unit_ref FROM subathon_rule_chain_cutoffs WHERE installation_ref=? AND "
                 "root_ref=?",
                 {QByteArray("I"), QByteArray("R")}});
            if (unit.size() == 1) {
                const auto ref = unit[0][0].toByteArray().toStdString();
                // The cutoff unit is one of the units checked above (V776T-3).
                cut_unit_checked =
                    std::ranges::any_of(r.units, [&](const UnitRow &u) { return u.unit == ref; });
                found = SqliteDeliveryJobStore(session)
                            .lookup({{"I", operation_key("R", ref)}, notice_key("R", 3)})
                            .has_value();
            }
            return QVariant(1);
        },
        10000);
    QVERIFY(cut_unit_checked);
    QVERIFY(found);
}
} // namespace

namespace {
// 776.95: a fixture check that throws (qt_test_support::require) fails only its own row, as
// QtTest would otherwise abort the executable at the first escaping exception.
struct GuardedCases : ChainCases {
    void guard(void (ChainCases::*row)()) {
        try {
            (this->*row)();
        } catch (const std::exception &error) {
            QTest::qFail(error.what(), __FILE__, __LINE__);
        } catch (...) {
            QTest::qFail("Unknown exception", __FILE__, __LINE__);
        }
    }
};

// RULES-008 sub-PR b1 (advisor 1026.3 Q6): persistence, the §5 unit protocol and internal
// receipts. Executable server_rules_007_chain.
class RulesChainState : public QObject, GuardedCases {
    Q_OBJECT
  private slots:
    void attemptsFollowWriteOrder() { guard(&ChainCases::attemptsFollowWriteOrder); }
    void closuresFollowAttemptOrder() { guard(&ChainCases::closuresFollowAttemptOrder); }
    void pendingPrecedesFinalCancellation_data() {
        QTest::addColumn<bool>("applied");
        QTest::newRow("applied") << true;
        QTest::newRow("voided") << false;
    }
    void pendingPrecedesFinalCancellation() {
        guard(&ChainCases::pendingPrecedesFinalCancellation);
    }
    void occurrencesFollowReleaseThenRank() {
        guard(&ChainCases::occurrencesFollowReleaseThenRank);
    }
    void c1CommittedRestartKeepsCutoffAndDuplicate() {
        guard(&ChainCases::c1CommittedRestartKeepsCutoffAndDuplicate);
    }
    void c2PendingChildResumesWithoutRepeatingRoot() {
        guard(&ChainCases::c2PendingChildResumesWithoutRepeatingRoot);
    }
    void c3LostAckCommittedResolvesAfterRestart() {
        guard(&ChainCases::c3LostAckCommittedResolvesAfterRestart);
    }
    void c5UnreadableHistoryIsUnavailable() {
        guard(&ChainCases::c5UnreadableHistoryIsUnavailable);
    }
    void c6OperationWithoutRootIsUnavailable() {
        guard(&ChainCases::c6OperationWithoutRootIsUnavailable);
    }
    void c7KnownRollbackClosesWithoutReconcile() {
        guard(&ChainCases::c7KnownRollbackClosesWithoutReconcile);
    }
    void c8SecondRootForOccurrenceConflicts() {
        guard(&ChainCases::c8SecondRootForOccurrenceConflicts);
    }
    void t44RatesWithoutPagesConflict() { guard(&ChainCases::t44RatesWithoutPagesConflict); }
    void c12OneCutoffAuditAndNotice() { guard(&ChainCases::c12OneCutoffAuditAndNotice); }
    void c13MaximaRefuseAndRetainOldLimits() {
        guard(&ChainCases::c13MaximaRefuseAndRetainOldLimits);
    }
    void c14SecondPassUnitRollsBackWhole() { guard(&ChainCases::c14SecondPassUnitRollsBackWhole); }
    void c16BoundsSuppressHoldAndRefuse() { guard(&ChainCases::c16BoundsSuppressHoldAndRefuse); }
    void a1CaptureAtAuthorMaximumAcceptedOneByteOverRefused() {
        guard(&ChainCases::a1CaptureAtAuthorMaximumAcceptedOneByteOverRefused);
    }
    void c17PrepareCommitsOrClosesUnit() { guard(&ChainCases::c17PrepareCommitsOrClosesUnit); }
    void c18NamedCapacityHoldRetriesOnceAfterReport() {
        guard(&ChainCases::c18NamedCapacityHoldRetriesOnceAfterReport);
    }
    void c20UpdateRollbackLosesChainRowsOnly() {
        guard(&ChainCases::c20UpdateRollbackLosesChainRowsOnly);
    }
    void c23ChildCarriesAdmissionModifierContext() {
        guard(&ChainCases::c23ChildCarriesAdmissionModifierContext);
    }
    void c36BoundedInternalReceiptIdentity() {
        guard(&ChainCases::c36BoundedInternalReceiptIdentity);
    }
    void c63OperationScopeAndKeysFollowTheContract() {
        guard(&ChainCases::c63OperationScopeAndKeysFollowTheContract);
    }
    void c36bInternalReceiptHasOneAttemptAndStaysRefused() {
        guard(&ChainCases::c36bInternalReceiptHasOneAttemptAndStaysRefused);
    }
    void c1026aDeniedActionStopsAtItsPosition() {
        guard(&ChainCases::c1026aDeniedActionStopsAtItsPosition);
    }
    void c1026bUnavailableAuthorityStopsAtItsPosition() {
        guard(&ChainCases::c1026bUnavailableAuthorityStopsAtItsPosition);
    }
    void c1026cOwnerDeniedExecutionStopsAtItsPosition() {
        guard(&ChainCases::c1026cOwnerDeniedExecutionStopsAtItsPosition);
    }
    void c1026dSilentTargetOwnerStopsUnresolvedInput() {
        guard(&ChainCases::c1026dSilentTargetOwnerStopsUnresolvedInput);
    }
    void b1113aFixedMillisecondsDeltaBindsItsOperation() {
        guard(&ChainCases::b1113aFixedMillisecondsDeltaBindsItsOperation);
    }
    void b1113bFixedMicroPointsDeltaBindsItsOperation() {
        guard(&ChainCases::b1113bFixedMicroPointsDeltaBindsItsOperation);
    }
    void b1113cCalculationDeltaIsUnresolvedAndNotAsked() {
        guard(&ChainCases::b1113cCalculationDeltaIsUnresolvedAndNotAsked);
    }
    void b1113dConfiguredDefaultSenderIsUnresolvedAndNotAsked() {
        guard(&ChainCases::b1113dConfiguredDefaultSenderIsUnresolvedAndNotAsked);
    }
    void b1121aCreditFoldsIntoTheUnitOperation() {
        guard(&ChainCases::b1121aCreditFoldsIntoTheUnitOperation);
    }
    void b1121bRolledBackAttemptCreditsOnceOnRetry() {
        guard(&ChainCases::b1121bRolledBackAttemptCreditsOnceOnRetry);
    }
    void h1336aHeartbeatUnitWithoutEffectsCommitsTheCut() {
        guard(&ChainCases::h1336aHeartbeatUnitWithoutEffectsCommitsTheCut);
    }
    void h1336bUnitWithoutEffectsBeforeAHeartbeatTakesTheCut() {
        guard(&ChainCases::h1336bUnitWithoutEffectsBeforeAHeartbeatTakesTheCut);
    }
    void h1336cCreditThenLivePauseCommits() {
        guard(&ChainCases::h1336cCreditThenLivePauseCommits);
    }
    void h1336dClockUnavailableHoldsAUnitWithoutEffects() {
        guard(&ChainCases::h1336dClockUnavailableHoldsAUnitWithoutEffects);
    }
    void h1336eUnadvancedCutReusesTheHead() {
        guard(&ChainCases::h1336eUnadvancedCutReusesTheHead);
    }
    void c1026eRepeatedRollbackHoldsUnitUntilRestart() {
        guard(&ChainCases::c1026eRepeatedRollbackHoldsUnitUntilRestart);
    }
    void c1026fUnreadableChainHasNoRows() { guard(&ChainCases::c1026fUnreadableChainHasNoRows); }
    void c1026gFailureAfterCommitStopsAllTurns() {
        guard(&ChainCases::c1026gFailureAfterCommitStopsAllTurns);
    }
    void c1026hUndecodableChildConfigurationHasNoRows() {
        guard(&ChainCases::c1026hUndecodableChildConfigurationHasNoRows);
    }
    void c1026iSecondStartIsRefusedAndKeepsHolds() {
        guard(&ChainCases::c1026iSecondStartIsRefusedAndKeepsHolds);
    }
    void c1026jScratchOpenCapacityHoldIsCapacityHold() {
        guard(&ChainCases::c1026jScratchOpenCapacityHoldIsCapacityHold);
    }
    void c1026kChildContextIsMca1() { guard(&ChainCases::c1026kChildContextIsMca1); }
    void c1026lCutoffNoticeDocumentIsFramed() {
        guard(&ChainCases::c1026lCutoffNoticeDocumentIsFramed);
    }
    void c1026mUnavailableGroupsHoldTheChain() {
        guard(&ChainCases::c1026mUnavailableGroupsHoldTheChain);
    }
    void c1026nOwnBytesCapacityHoldAtBeginIsHeld() {
        guard(&ChainCases::c1026nOwnBytesCapacityHoldAtBeginIsHeld);
    }
    void c1026oRolledBackCaptureIsNotReused() {
        guard(&ChainCases::c1026oRolledBackCaptureIsNotReused);
    }
    void c1026pNoTurnBeforeStart() { guard(&ChainCases::c1026pNoTurnBeforeStart); }
    void c1026qLostReadRollbackAckFailsClosed() {
        guard(&ChainCases::c1026qLostReadRollbackAckFailsClosed);
    }
    void c1026rForeignThrowBeforeCommitIsConflict() {
        guard(&ChainCases::c1026rForeignThrowBeforeCommitIsConflict);
    }
    void c1026sUnknownPassFormatIsUnreadable() {
        guard(&ChainCases::c1026sUnknownPassFormatIsUnreadable);
    }
    void c1026tChainUnreadableMidSessionIsNotRun() {
        guard(&ChainCases::c1026tChainUnreadableMidSessionIsNotRun);
    }
    void c1026uReleaseOwnerUnavailableInUnitHolds() {
        guard(&ChainCases::c1026uReleaseOwnerUnavailableInUnitHolds);
    }
};

// RULES-008 sub-PR b2 (1026.3 Q6): startup recovery and operator decisions. The same case
// bodies, run by executable server_rules_007_recovery (RULES_007_CHAIN_RECOVERY).
class RulesChainRecovery : public QObject, GuardedCases {
    Q_OBJECT
  private slots:
    void c4LostAckAbsentHoldsThenResumeOrEnd() {
        guard(&ChainCases::c4LostAckAbsentHoldsThenResumeOrEnd);
    }
    void c24FirstUnitCrashHeldByReceipt() { guard(&ChainCases::c24FirstUnitCrashHeldByReceipt); }
    void c25RestoreMarkerHoldsGenerationUntilClearance() {
        guard(&ChainCases::c25RestoreMarkerHoldsGenerationUntilClearance);
    }
    void c27PreVnIntakeWithoutConfigurationIsHeld() {
        guard(&ChainCases::c27PreVnIntakeWithoutConfigurationIsHeld);
    }
    void c28FirstUnitResumeAppliesOnce() { guard(&ChainCases::c28FirstUnitResumeAppliesOnce); }
    void c31BatchEndWithOneDecision() { guard(&ChainCases::c31BatchEndWithOneDecision); }
    void a776StartRecoversTerminalChainAndClearedMarker() {
        guard(&ChainCases::a776StartRecoversTerminalChainAndClearedMarker);
    }
    void c776a1PortThatEndsStartupSessionIsUnavailable() {
        guard(&ChainCases::c776a1PortThatEndsStartupSessionIsUnavailable);
    }
    void c1026vCouldBeginIsNullopt() { guard(&ChainCases::c1026vCouldBeginIsNullopt); }
    void c1026wReadersSayUnavailable() { guard(&ChainCases::c1026wReadersSayUnavailable); }
    void c1026xUnreadableChainIsListedPerChain() {
        guard(&ChainCases::c1026xUnreadableChainIsListedPerChain);
    }
    void c1026yResumeReleasesOneAttemptAfterRollbacks() {
        guard(&ChainCases::c1026yResumeReleasesOneAttemptAfterRollbacks);
    }
    void c1026ybConflictHoldIsListedAndReleasedOnce() {
        guard(&ChainCases::c1026ybConflictHoldIsListedAndReleasedOnce);
    }
    void c1026zDecisionsNotOfferedWriteNothing() {
        guard(&ChainCases::c1026zDecisionsNotOfferedWriteNothing);
    }
    void c1026zbWithheldJobSurvivesRestart() {
        guard(&ChainCases::c1026zbWithheldJobSurvivesRestart);
    }
    void c1026zcQueuedJobDispatchesOnceAfterRestart() {
        guard(&ChainCases::c1026zcQueuedJobDispatchesOnceAfterRestart);
    }
    void c1026zdSendingJobIsNotDispatchedAgain() {
        guard(&ChainCases::c1026zdSendingJobIsNotDispatchedAgain);
    }
    void c1026zeUnavailableDispatchReadIsHeldAndListed() {
        guard(&ChainCases::c1026zeUnavailableDispatchReadIsHeldAndListed);
    }
    void c1026zfUnavailableReadHoldsNewJobsInOrder() {
        guard(&ChainCases::c1026zfUnavailableReadHoldsNewJobsInOrder);
    }
    void c1026zgCapacityHeldChainIsListedAsLoadReportsIt() {
        guard(&ChainCases::c1026zgCapacityHeldChainIsListedAsLoadReportsIt);
    }
    void c1026zgbOversizedChainIsListedAsLoadReportsIt() {
        guard(&ChainCases::c1026zgbOversizedChainIsListedAsLoadReportsIt);
    }
    void c1026zlResumeNamesTheChainKeyedItem() {
        guard(&ChainCases::c1026zlResumeNamesTheChainKeyedItem);
    }
    void c1026zmResumeIsRefusedWhereReviewOffersOnlyEnd() {
        guard(&ChainCases::c1026zmResumeIsRefusedWhereReviewOffersOnlyEnd);
    }
    void c1026znStoppedHoldWithUnreadableHistoryIsNotReleased() {
        guard(&ChainCases::c1026znStoppedHoldWithUnreadableHistoryIsNotReleased);
    }
    void c1026zoStoppedHoldAfterCapacityRestartIsNotReleased() {
        guard(&ChainCases::c1026zoStoppedHoldAfterCapacityRestartIsNotReleased);
    }
    void c1026zpEndChainsReadFailureIsUnavailable() {
        guard(&ChainCases::c1026zpEndChainsReadFailureIsUnavailable);
    }
    void c1026zqTypedGroupUnavailableChainIsListed() {
        guard(&ChainCases::c1026zqTypedGroupUnavailableChainIsListed);
    }
    void c1026zrRepeatedEndKeyIsNotOffered() {
        guard(&ChainCases::c1026zrRepeatedEndKeyIsNotOffered);
    }
    void c1026zsGroupHoldIsListedOnlyWhileTheOwnerCannotAnswer() {
        guard(&ChainCases::c1026zsGroupHoldIsListedOnlyWhileTheOwnerCannotAnswer);
    }
    void c1026ztPendingEventChainHeldByGroupOwnerIsListed() {
        guard(&ChainCases::c1026ztPendingEventChainHeldByGroupOwnerIsListed);
    }
    void c1026zuCapacityHeldChainIsNotAGroupHold() {
        guard(&ChainCases::c1026zuCapacityHeldChainIsNotAGroupHold);
    }
    void c1026zvMarkerHoldPrecedesGroupOwnerRead() {
        guard(&ChainCases::c1026zvMarkerHoldPrecedesGroupOwnerRead);
    }
    void c1026zwStopHoldPrecedesGroupOwnerTerminalityRead() {
        guard(&ChainCases::c1026zwStopHoldPrecedesGroupOwnerTerminalityRead);
    }
    void c1026zxStoppedChainResumesWithoutGroupOwnerRead() {
        guard(&ChainCases::c1026zxStoppedChainResumesWithoutGroupOwnerRead);
    }
    void c1026zyStopPrecedesRestoreMarker() {
        guard(&ChainCases::c1026zyStopPrecedesRestoreMarker);
    }
    void c1026zhResumeNamesTheHeldItem() { guard(&ChainCases::c1026zhResumeNamesTheHeldItem); }
    void c1026ziUnavailableHoldIsReleasedWithItsCause() {
        guard(&ChainCases::c1026ziUnavailableHoldIsReleasedWithItsCause);
    }
    void c1026zjBusyDecisionIsRetriedWithoutStopping() {
        guard(&ChainCases::c1026zjBusyDecisionIsRetriedWithoutStopping);
    }
    void c1026zkClosedWriterDecisionStops() {
        guard(&ChainCases::c1026zkClosedWriterDecisionStops);
    }
    void b1121cHeldCreditAppliesOnceAfterResume() {
        guard(&ChainCases::b1121cHeldCreditAppliesOnceAfterResume);
    }
    void b1121dOwnerDispatchIsNotHeld() { guard(&ChainCases::b1121dOwnerDispatchIsNotHeld); }
};
} // namespace

// 776.93 / a776 revised baseline (I1026-A776, ADR-0012): part (a)'s row
// a776StartRefusesExistingChainUntilPartB (upgrade_tests.cpp) pinned the interim `unavailable`
// for a present chain; from part (b) on, startup recovers it (§6 steps 2-3, [66]). The seed is
// a776's chain, plus a restore marker with its clearance (N776B-1). It is terminal under §6
// step 3 from its rows alone: the ordinal-0 event R0 has its pass, unit U0 (purpose 0, anchor
// R0); U0's attempt is closed by that unit row; and U0 staged no group, so no occurrence row is
// owed. No `_ends` row is needed. The marker has a clearance, so step 2 holds nothing. The
// configuration, capture and pass documents are opaque bytes: this row asserts nothing about
// selecting or loading such a chain (C5 covers an unreadable history, c5 above).
namespace {
QByteArray bytes(const char *text) { return QByteArray(text); }
void ChainCases::a776StartRecoversTerminalChainAndClearedMarker() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.host.reset();
    const auto seeded = qt_test_support::run_work(
        *s.writer,
        [](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            const auto receipt =
                session.execute({"SELECT receipt_id FROM subathon_receipts", {}}).at(0).at(0);
            const auto I = bytes("I"), R = bytes("R0"), U = bytes("U0");
            for (const auto &insert : std::vector<SqlStatement>{
                     {"INSERT INTO subathon_rule_chain_configurations VALUES(?,?,?)",
                      {I, bytes("cfg-seed"), bytes("C")}},
                     {"INSERT INTO subathon_rule_chain_captures VALUES(?,?,?,?,?)",
                      {I, R, bytes("cap-0"), bytes("cfg-seed"), bytes("P")}},
                     {"INSERT INTO subathon_rule_chain_attempts(installation_ref,root_ref,"
                      "unit_ref,purpose,anchor_ref,receipt_id,normalized_occurrence_ref) "
                      "VALUES(?,?,?,0,?,?,?)",
                      {I, R, U, R, receipt, bytes("norm-R0")}},
                     {"INSERT INTO subathon_rule_chain_units(installation_ref,root_ref,unit_ref,"
                      "sequence,purpose,anchor_ref,receipt_id,operation_scope,operation_ref,"
                      "pass_format,pass_document) VALUES(?,?,?,0,0,?,?,?,?,0,?)",
                      {I, R, U, R, receipt, bytes(seed::operation_scope),
                       bytes(seed::operation_ref), bytes("D")}},
                     {"INSERT INTO subathon_rule_chain_events(installation_ref,root_ref,"
                      "event_ref,ordinal,depth,capture_ref,unit_ref,receipt_id) "
                      "VALUES(?,?,?,0,0,?,?,?)",
                      {I, R, R, bytes("cap-0"), U, receipt}},
                     {"INSERT INTO subathon_rule_chain_roots VALUES(?,?,?,?,32,256,1,1,1,?)",
                      {I, R, bytes("norm-R0"), bytes("adm-R0"), U}},
                     {"INSERT INTO subathon_restore_markers VALUES(?)", {bytes("marker-0")}},
                     {"INSERT INTO subathon_rule_chain_clearances VALUES(?,?)",
                      {bytes("marker-0"), bytes("decision-0")}}})
                (void)session.execute(insert);
            session.commit();
            return QVariant(1);
        },
        10000);
    QVERIFY(seeded.transaction == TransactionOutcome::committed && seeded.error == WorkError::none);
    const auto counts = [&s] {
        std::vector<qint64> out;
        for (const auto *table : {"roots", "events", "attempts", "closures", "units", "occurrences",
                                  "cutoffs", "configurations", "captures", "ends", "cancellations",
                                  "replays", "reearnings", "clearances"})
            out.push_back(
                s.scalar(QString("SELECT count(*) FROM subathon_rule_chain_%1").arg(table)));
        out.push_back(s.scalar("SELECT count(*) FROM subathon_restore_markers"));
        out.push_back(s.scalar("SELECT count(*) FROM subathon_receipts"));
        out.push_back(s.scalar("SELECT count(*) FROM subathon_app_operations"));
        return out;
    };
    const auto before = counts();
    QCOMPARE(before.front(), qint64(1));
    QCOMPARE(before.at(13), qint64(1)); // the clearance
    CHAIN_OK(s.restart());
    QVERIFY(s.host->open_chains().empty()); // terminal: not opened (§6 step 3)
    QVERIFY(s.review().empty());            // cleared marker: nothing held (step 2)
    QVERIFY(s.run().empty());               // no runnable work
    s.host.reset();
    QVERIFY(counts() == before);
}
} // namespace

// I776A-1 / I776A-6 (§3.3): every internal receipt the chain writes, for child events
// (rule-chain.event) and for the release unit (rule-chain.release), has exactly one attempt,
// ordinal 1 and disposition 0, from the internal write path. The public intake still refuses
// such an identity (invalid_identity, as c21e on a seeded receipt) and appends no attempt.
namespace {
void ChainCases::c36bInternalReceiptHasOneAttemptAndStaysRefused() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    s.group("O1-R", GroupState::released);
    s.run();
    const auto r = s.rows("R");
    std::vector<core::ReceiptId> receipts; // E1, E1's child and X1, then the release unit
    for (const auto &e : r.events)
        if (e.event.ordinal > 0)
            receipts.push_back(e.receipt);
    for (const auto &u : r.units)
        if (u.purpose == UnitPurpose::released_occurrences)
            receipts.push_back(u.receipt);
    QCOMPARE(receipts.size(), std::size_t{4});
    const auto attempts = [&s](core::ReceiptId id, const char *filter) {
        return s.scalar(QString("SELECT count(*) FROM subathon_receipt_attempts WHERE "
                                "receipt_id=?%1")
                            .arg(filter),
                        {encode_receipt_uint64(id.value)});
    };
    for (const auto id : receipts) {
        QCOMPARE(stored_identity(s, id).origin.provider, std::string(reserved));
        QCOMPARE(attempts(id, ""), qint64(1));
        QCOMPARE(attempts(id, " AND ordinal=1 AND disposition=0"), qint64(1));
    }
    auto input = Scenario::receipt("Z", reserved);
    input.identity = stored_identity(s, receipts.front());
    std::optional<SqliteReceiptInputError> refused;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            SqliteReceiptRepository repository(ctx);
            try {
                (void)ReceiptIntake(repository).ingest(input);
            } catch (const SqliteReceiptInputFailure &failure) {
                refused = failure.error();
            }
            return QVariant(1);
        },
        10000);
    QVERIFY(refused == SqliteReceiptInputError::invalid_identity);
    QCOMPARE(attempts(receipts.front(), ""), qint64(1));
}

// C776A-1 and [66]: the arrival port only reads on the host's session and never ends it. This
// port commits that session on every call. If start() consults it, start() fails closed with
// `unavailable`; it may also not consult it at all. The honest port then starts the same store,
// a pending intake included, with `none`.
class CommittingArrivals final : public ArrivalPort {
  public:
    explicit CommittingArrivals(ArrivalPort &inner) : inner_(inner) {}
    int calls = 0;
    std::vector<Arrival> pending(const SqliteWorkSession &s) override {
        end(s);
        return inner_.pending(s);
    }
    Resolved resolve(const SqliteWorkSession &s, core::ReceiptId id) override {
        end(s);
        return inner_.resolve(s, id);
    }
    std::optional<RootCapture> in_force(const SqliteWorkSession &s) override {
        end(s);
        return inner_.in_force(s);
    }

  private:
    ArrivalPort &inner_;
    void end(const SqliteWorkSession &s) {
        ++calls;
        s.commit();
    }
};
void ChainCases::c776a1PortThatEndsStartupSessionIsUnavailable() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    s.host.reset();
    CommittingArrivals port(s.arrivals);
    {
        RuleChainHost host(*s.writer, "I", HostPorts{port, s.actions, s.milestones}, s.limits);
        const auto started = host.start();
        QVERIFY2(port.calls == 0 || started == ChainRefusal::unavailable, name(started));
    }
    CHAIN_OK(s.restart());
}
} // namespace

// I1026-AUTH ([69], 1026.4; spec l.369-371). Expected values from the core's check order
// (rule_actions.hpp: author USE and GRANT first; the first refusal stops that rule and prevents
// its submission) and [69]'s fail-closed rule: a refused action stops its own rule at its
// position with no effect, earlier accepted actions keep theirs, the other selected rules run,
// and the unit commits its pass.
namespace {
// Author `limited` holds no grant for a request that binds chat route `route` (fixture chat());
// `author` holds every grant. S stops at its chat (position 1, authorization_hold) after its
// +5000 and before its emit; U's +700 runs.
void ChainCases::c1026aDeniedActionStopsAtItsPosition() {
    Scenario s;
    s.authority.denied["limited"] = {"route"};
    CHAIN_OK(s.vn());
    auto capture = configure(
        {32, 256}, {rule("S", Kind::cheer, {}, {add("r", 5000), chat("c"), spawn("to-a", "a")}),
                    rule("U", Kind::cheer, {}, {add("u", 700)})});
    capture.authors.at(0) = "limited";
    s.arrive("R", capture);
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto r = s.rows("R");
    QCOMPARE(r.events.size(), std::size_t{1}); // S's emit comes after its stop: no child
    QVERIFY(r.units.size() == 1 && r.units.at(0).pass && r.units.at(0).pass->rules.size() == 2);
    const auto &stopped = r.units.at(0).pass->rules.at(0);
    QVERIFY(stopped.captured_index == 0 && stopped.accepted.size() == 1 && stopped.stop &&
            stopped.stop->position == 1 &&
            stopped.stop->refusal == core::RuleActionRefusal::authorization_hold);
    QVERIFY(stopped.stop->detail &&
            stopped.stop->detail->channel == core::RuleAuthorityChannel::use); // T1026AUTH-4
    const auto &other = r.units.at(0).pass->rules.at(1);
    QVERIFY(other.captured_index == 1 && other.accepted.size() == 1 && !other.stop);
    QCOMPARE(s.credit("R"), 5700);
    QCOMPARE(s.scalar("SELECT count(*) FROM rules007_jobs"), qint64(0)); // no chat job
    QVERIFY(s.run().empty());
}
// Author `unknown` gets no facts from the port: S stops at its first action (position 0,
// authority_unavailable) with no effect and no child; U (author `author`) runs its +700. With
// no port at all, U stops the same way and nothing is credited.
void ChainCases::c1026bUnavailableAuthorityStopsAtItsPosition() {
    for (const bool port : {true, false}) {
        Scenario s;
        s.authority.unavailable.insert("unknown");
        if (!port)
            s.authority_port = nullptr;
        CHAIN_OK(s.vn());
        auto capture =
            configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r", 5000), spawn("to-a", "a")}),
                                  rule("U", Kind::cheer, {}, {add("u", 700)})});
        capture.authors.at(0) = "unknown";
        s.arrive("R", capture);
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto r = s.rows("R");
        QCOMPARE(r.events.size(), std::size_t{1});
        QVERIFY(r.units.size() == 1 && r.units.at(0).pass && r.units.at(0).pass->rules.size() == 2);
        const auto unavailable_at_0 = [](const core::RuleConsumedActions &rule) {
            return rule.accepted.empty() && rule.stop && rule.stop->position == 0 &&
                   rule.stop->refusal == core::RuleActionRefusal::authority_unavailable;
        };
        QVERIFY(unavailable_at_0(r.units.at(0).pass->rules.at(0)));
        const auto &other = r.units.at(0).pass->rules.at(1);
        QVERIFY(port ? other.accepted.size() == 1 && !other.stop : unavailable_at_0(other));
        QCOMPARE(s.credit("R"), port ? 700 : 0);
        QVERIFY(s.run().empty());
    }
}
// [69] (1026.5 (1)): the owner's execution gate denies S's chat. Author `author` holds every
// grant, so the stop comes from the owner-side gate: S stops at its chat (position 1,
// authorization_hold, channel execution) after its +5000 and before its emit; U's +700 runs.
void ChainCases::c1026cOwnerDeniedExecutionStopsAtItsPosition() {
    Scenario s;
    s.actions.deny_execution = [](const core::RuleBoundAction &bound) {
        return std::holds_alternative<core::RuleChatAction>(bound.payload);
    };
    CHAIN_OK(s.vn());
    s.arrive("R", configure({32, 256}, {rule("S", Kind::cheer, {},
                                             {add("r", 5000), chat("c"), spawn("to-a", "a")}),
                                        rule("U", Kind::cheer, {}, {add("u", 700)})}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto r = s.rows("R");
    QCOMPARE(r.events.size(), std::size_t{1});
    QVERIFY(r.units.size() == 1 && r.units.at(0).pass && r.units.at(0).pass->rules.size() == 2);
    const auto &stopped = r.units.at(0).pass->rules.at(0);
    QVERIFY(stopped.captured_index == 0 && stopped.accepted.size() == 1 && stopped.stop &&
            stopped.stop->position == 1 &&
            stopped.stop->refusal == core::RuleActionRefusal::authorization_hold &&
            stopped.stop->detail &&
            stopped.stop->detail->channel == core::RuleAuthorityChannel::execution);
    const auto &other = r.units.at(0).pass->rules.at(1);
    QVERIFY(other.captured_index == 1 && other.accepted.size() == 1 && !other.stop);
    QCOMPARE(s.credit("R"), 5700);
    QCOMPARE(s.scalar("SELECT count(*) FROM rules007_jobs"), qint64(0));
    QVERIFY(s.run().empty());
}
// [69] and 1026.6: an owner without a target check (checks_target() false) gives the core no
// target check, so an action stops before submission with unresolved_input
// (rule_actions.cpp:247-248), never invalid_target. checks_target() answers for the owner, so
// every rule of the unit stops at its first action: author `author` holds every grant and
// execution and capability permit, so the target check is the first refusal. Nothing is
// applied, no child is admitted, and the unit commits its pass.
void ChainCases::c1026dSilentTargetOwnerStopsUnresolvedInput() {
    Scenario s;
    s.actions.silent_target = true;
    CHAIN_OK(s.vn());
    s.arrive("R",
             configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r", 5000), spawn("to-a", "a")}),
                                   rule("U", Kind::cheer, {}, {add("u", 700)})}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto r = s.rows("R");
    QCOMPARE(r.events.size(), std::size_t{1}); // S's emit is never checked: no child
    QVERIFY(r.units.size() == 1 && r.units.at(0).pass && r.units.at(0).pass->rules.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        const auto &stopped = r.units.at(0).pass->rules.at(i);
        QVERIFY(stopped.captured_index == i && stopped.accepted.empty() && stopped.stop &&
                stopped.stop->position == 0 &&
                stopped.stop->refusal == core::RuleActionRefusal::unresolved_input);
    }
    QCOMPARE(s.credit("R"), 0);
    QVERIFY(s.run().empty());
}
// #1113 B1-B4 (rule_action_authority.hpp catalog table, advisor 1113.1 D2 and D3): the request
// the host binds for each action. The recording port keeps every request it is asked about and
// answers nothing, so each asked action stops at its position with authority_unavailable and no
// owner runs; the unit commits its pass.
class RecordingAuthority final : public AuthorityPort {
  public:
    std::vector<core::PermissionRequest> requests;
    std::optional<core::RuleActionAuthorityFacts> facts(const SqliteWorkSession &, std::string_view,
                                                        const core::PermissionRequest &r) override {
        requests.push_back(r);
        return std::nullopt;
    }
};
core::RuleActionDefinition delta(core::RuleDeltaUnit unit, std::string target,
                                 std::variant<core::RuleFixedDelta, core::RuleCalculation> amount) {
    auto id = "d-" + target; // Action refs are unique within the configuration.
    return {std::move(id), "v1", core::RuleDeltaAction{unit, std::move(target), std::move(amount)}};
}
// One rule per action (S, then U), all authored by `author`; returns each rule's stop.
std::vector<core::RuleStop> bound_stops(RecordingAuthority &port,
                                        std::vector<core::RuleActionDefinition> actions) {
    Scenario s;
    s.authority_port = &port;
    require(s.vn() == ChainRefusal::none, "vN store");
    std::vector<core::RuleDefinition> rules;
    for (std::size_t i = 0; i < actions.size(); ++i)
        rules.push_back(rule(i == 0 ? "S" : "U", Kind::cheer, {}, {std::move(actions[i])}));
    s.arrive("R", configure({32, 256}, std::move(rules)));
    require(s.step().outcome == TurnOutcome::committed, "The unit commits its pass");
    const auto r = s.rows("R");
    require(r.units.size() == 1 && r.units.at(0).pass &&
                r.units.at(0).pass->rules.size() == actions.size(),
            "One pass with every rule");
    std::vector<core::RuleStop> stops;
    for (const auto &consumed : r.units.at(0).pass->rules) {
        require(consumed.accepted.empty() && consumed.stop.has_value(),
                "Each rule stops at its action");
        stops.push_back(*consumed.stop);
    }
    return stops;
}
bool at_0(const core::RuleStop &stop, core::RuleActionRefusal refusal) {
    return stop.position == 0 && stop.refusal == refusal;
}
const auto unavailable = core::RuleActionRefusal::authority_unavailable;
const auto unresolved = core::RuleActionRefusal::unresolved_input;
// The one request the port was asked about binds target `target` and one amount.
bool asked_once(const RecordingAuthority &port, const char *target) {
    if (port.requests.size() != 1)
        return false;
    const auto &r = port.requests.front();
    return r.resources.size() == 1 && r.resources.front().slot == "target" &&
           r.resources.front().resource == target && r.quantities.size() == 1 &&
           r.quantities.front().slot == "amount";
}
// B1: a fixed milliseconds delta to timer-a binds rule.delta.milliseconds, target timer-a,
// amount 5000 in milliseconds.
void ChainCases::b1113aFixedMillisecondsDeltaBindsItsOperation() {
    RecordingAuthority port;
    const auto stops = bound_stops(
        port, {delta(core::RuleDeltaUnit::milliseconds, "timer-a", core::RuleFixedDelta{"5000"})});
    QVERIFY(stops.size() == 1 && at_0(stops.at(0), unavailable));
    QVERIFY(asked_once(port, "timer-a"));
    const auto &r = port.requests.front();
    QCOMPARE(r.operation, std::string("rule.delta.milliseconds"));
    QCOMPARE(r.quantities.front().unit, std::string("milliseconds"));
    QVERIFY(r.quantities.front().value.numerator == "5000" &&
            r.quantities.front().value.denominator == "1");
}
// B2: a fixed micro_points delta to track-a binds rule.delta.micro_points, unit micro_points.
void ChainCases::b1113bFixedMicroPointsDeltaBindsItsOperation() {
    RecordingAuthority port;
    const auto stops = bound_stops(
        port, {delta(core::RuleDeltaUnit::micro_points, "track-a", core::RuleFixedDelta{"250"})});
    QVERIFY(stops.size() == 1 && at_0(stops.at(0), unavailable));
    QVERIFY(asked_once(port, "track-a"));
    const auto &r = port.requests.front();
    QCOMPARE(r.operation, std::string("rule.delta.micro_points"));
    QCOMPARE(r.quantities.front().unit, std::string("micro_points"));
    QVERIFY(r.quantities.front().value.numerator == "250" &&
            r.quantities.front().value.denominator == "1");
}
// B3 [D3]: S's calculation delta stops at its position with unresolved_input and is never bound;
// the port is asked only about U's fixed delta to timer-u.
void ChainCases::b1113cCalculationDeltaIsUnresolvedAndNotAsked() {
    RecordingAuthority port;
    const auto stops = bound_stops(
        port, {delta(core::RuleDeltaUnit::milliseconds, "timer-a", core::RuleCalculation{"calc"}),
               delta(core::RuleDeltaUnit::milliseconds, "timer-u", core::RuleFixedDelta{"700"})});
    QVERIFY(stops.size() == 2 && at_0(stops.at(0), unresolved) && at_0(stops.at(1), unavailable));
    QVERIFY(asked_once(port, "timer-u"));
}
// B4 [D3]: S's chat with the configured-default sender stops at its position with
// unresolved_input and is never bound; the port is asked only about U's fixed delta.
void ChainCases::b1113dConfiguredDefaultSenderIsUnresolvedAndNotAsked() {
    RecordingAuthority port;
    const auto stops = bound_stops(
        port,
        {core::RuleActionDefinition{
             "c", "v1",
             core::RuleChatAction{"route", core::RuleChatSender::configured_default, "tpl", {}}},
         delta(core::RuleDeltaUnit::milliseconds, "timer-u", core::RuleFixedDelta{"700"})});
    QVERIFY(stops.size() == 2 && at_0(stops.at(0), unresolved) && at_0(stops.at(1), unavailable));
    QVERIFY(asked_once(port, "timer-u"));
}
// #1121 B1-B4 (the #1121 PR examples table, rows B; rule_action_owner.hpp): the production owner
// ServerFileRuleActions in the host, on head H of the credit base (main 3600000, debt 0, the
// track-a score balance) with clock K (advances 0 ms; paused only where the row says). File F:
// R = W (H's configuration), timer-a, track-a, no cap. FakeAuthority grants the author's
// request. Rule S credits a fixed +60000 ms to timer-a, so the expected head main after one
// credit is 3600000 + 60000 = 3660000 and its observation {60000, 60000, 0, 0, 3660000}.
class CreditClock final : public RuleCreditClock {
  public:
    bool paused = false;
    std::optional<RuleCreditCut> advance(const SqliteWorkSession &,
                                         const ApplicationStateSnapshot &head) override {
        return RuleCreditCut{head, {}, {}, paused};
    }
};
ServerFileResolution credit_file() {
    return ServerFileConfiguration{
        .configuration_ref = "W",
        .file_ref = "W/file",
        .rules_document = {},
        .file_document = {},
        .currency = "EUR",
        .timer = {.timer_ref = "timer-a",
                  .initial_main_ms = 3600000,
                  .maximum_main_ms = std::nullopt,
                  .config = {}},
        .streamelements_settlement = {},
        .milestones = {.track_ref = "track-a", .targets = {}},
        .rules = core::validate_rule_configuration({"W", {}, {}}),
    };
}
// Declared in this order so the host (in `s`) ends before the owner it borrows.
struct CreditRig {
    ServerFileResolution file = credit_file();
    CreditClock clock;
    ServerFileRuleActions owner{file, clock};
    Scenario s{ChainStoreLimits{}, v23_credit_base()};
    CreditRig() { s.action_port = &owner; }
};
RootCapture credit_rule() {
    return configure({32, 256}, {rule("S", Kind::cheer, {},
                                      {delta(core::RuleDeltaUnit::milliseconds, "timer-a",
                                             core::RuleFixedDelta{"60000"})})});
}
ApplicationStateSnapshot app_head(Scenario &s) {
    std::optional<ApplicationStateSnapshot> head;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            head = SqliteApplicationBundleStore(session).read_state();
            session.rollback();
            return QVariant(1);
        },
        10000);
    require(head.has_value(), "The application head reads");
    return *head;
}
std::optional<RecordedApplicationBundle> unit_operation(Scenario &s, const std::string &unit) {
    std::optional<RecordedApplicationBundle> out;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            out = SqliteApplicationBundleStore(session).lookup({"I", operation_key("R", unit)});
            session.rollback();
            return QVariant(1);
        },
        10000);
    return out;
}
// Every stored effect row, and the Main credit of all of them together.
qint64 effect_rows(Scenario &s) {
    return s.scalar("SELECT count(*) FROM main.subathon_app_effects");
}
qint64 main_credit(Scenario &s) {
    return s.scalar("SELECT COALESCE(SUM(units),0) FROM main.subathon_app_components WHERE "
                    "component_kind=0");
}
bool one_time_credit(const RecordedApplicationBundle &op) {
    if (op.effects.size() != 1)
        return false;
    const auto &e = op.effects.front();
    return e.request_ordinal == 1 &&
           e.arithmetic_role == ApplicationArithmeticRole::time_addition &&
           e.unit == core::RequestedUnit::milliseconds && e.requested_units == 60000 &&
           e.components.size() == 3 &&
           e.components[0].kind == ApplicationComponentKind::main_delta &&
           e.components[0].units == 60000 &&
           e.components[1].kind == ApplicationComponentKind::debt_delta &&
           e.components[1].units == 0 &&
           e.components[2].kind == ApplicationComponentKind::cap_limited_time &&
           e.components[2].units == 0;
}
// B1: the accepted credit is in the unit's own operation and the head; the pass observes the
// same credit; a restart finds nothing to run and leaves the head as it is.
void ChainCases::b1121aCreditFoldsIntoTheUnitOperation() {
    CreditRig rig;
    auto &s = rig.s;
    CHAIN_OK(s.vn());
    s.arrive("R", credit_rule());
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto op = unit_operation(s, "U1");
    QVERIFY(op.has_value());
    QVERIFY(one_time_credit(*op));
    const auto head = app_head(s);
    QCOMPARE(head.timer.main_remaining_ms, std::int64_t{3660000});
    const auto r = s.rows("R");
    QVERIFY(r.units.size() == 1 && r.units.at(0).pass && r.units.at(0).pass->rules.size() == 1);
    const auto &accepted = r.units.at(0).pass->rules.at(0).accepted;
    QCOMPARE(accepted.size(), std::size_t{1});
    const auto *observed = std::get_if<core::RuleEffectObservation>(&accepted.at(0).observed);
    QVERIFY(observed);
    QCOMPARE(observed->effect_ref, std::string("d-timer-a#1"));
    const auto *time = std::get_if<core::RuleTimeObservation>(&observed->change);
    QVERIFY(time);
    QVERIFY((*time == core::RuleTimeObservation{60000, 60000, 0, 0, 3660000}));
    CHAIN_OK(s.restart());
    QVERIFY(s.step().outcome == TurnOutcome::idle);
    const auto again = app_head(s);
    QCOMPARE(again.token, head.token);
    QCOMPARE(again.timer.main_remaining_ms, std::int64_t{3660000});
    QCOMPARE(effect_rows(s), qint64(1));
}
// B2: the unit's first attempt is rolled back by the writer: no effect after the rollback, and
// exactly one +60000 after the automatic retry.
void ChainCases::b1121bRolledBackAttemptCreditsOnceOnRetry() {
    CreditRig rig;
    auto &s = rig.s;
    CHAIN_OK(s.vn());
    s.arrive("R", credit_rule());
    CHAIN_OK(s.fail_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::rolled_back);
    QCOMPARE(effect_rows(s), qint64(0));
    QCOMPARE(app_head(s).timer.main_remaining_ms, std::int64_t{3600000});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    QCOMPARE(effect_rows(s), qint64(1));
    QCOMPARE(main_credit(s), qint64(60000));
    QCOMPARE(app_head(s).timer.main_remaining_ms, std::int64_t{3660000});
    QVERIFY(s.run().empty());
    QCOMPARE(effect_rows(s), qint64(1));
}
// B3 (advisor 1121.1 D4 condition, 1121.2 option A): K paused. The owner's numeric_hold rolls the
// unit back, it is retried once, and then waits as automatic_attempts_stopped (cause
// writer_rollback) with no effect and the head unchanged at every point. After K unpauses, Resume
// releases one attempt: exactly one +60000, never two.
void ChainCases::b1121cHeldCreditAppliesOnceAfterResume() {
    CreditRig rig;
    auto &s = rig.s;
    rig.clock.paused = true;
    CHAIN_OK(s.vn());
    const auto receipt = s.arrive("R", credit_rule());
    QVERIFY(s.step().outcome == TurnOutcome::rolled_back);
    QCOMPARE(effect_rows(s), qint64(0));
    QCOMPARE(app_head(s).timer.main_remaining_ms, std::int64_t{3600000});
    QVERIFY(s.step().outcome == TurnOutcome::rolled_back);
    QCOMPARE(effect_rows(s), qint64(0));
    QVERIFY(s.run().empty());
    const auto items = s.review();
    const auto item = std::ranges::find_if(items, [&](const HeldItem &i) {
        return i.reason == HoldReason::automatic_attempts_stopped && i.receipt == receipt;
    });
    QVERIFY(item != items.end());
    QVERIFY(item->cause == StopCause::writer_rollback);
    QVERIFY(item->offers == std::vector<Offer>{Offer::resume});
    QCOMPARE(effect_rows(s), qint64(0));
    QCOMPARE(app_head(s).timer.main_remaining_ms, std::int64_t{3600000});
    rig.clock.paused = false;
    CHAIN_OK(s.host->resume(*item, operator_decision));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    QCOMPARE(effect_rows(s), qint64(1));
    QCOMPARE(main_credit(s), qint64(60000));
    QCOMPARE(app_head(s).timer.main_remaining_ms, std::int64_t{3660000});
    QVERIFY(s.run().empty());
    QCOMPARE(effect_rows(s), qint64(1));
    QCOMPARE(app_head(s).timer.main_remaining_ms, std::int64_t{3660000});
}
// B4 (D6): the owner's recovery read answers, so review() lists no dispatch_unavailable item.
void ChainCases::b1121dOwnerDispatchIsNotHeld() {
    CreditRig rig;
    auto &s = rig.s;
    CHAIN_OK(s.vn());
    s.arrive("R", credit_rule());
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto items = s.review();
    QVERIFY(std::ranges::none_of(
        items, [](const HeldItem &i) { return i.reason == HoldReason::dispatch_unavailable; }));
}
// #1336 H1-H5 (the #1336 PR examples table, rows H; rule_action_owner.hpp "UNIT EFFECTS",
// rule_chain_state.hpp): the production owner in the host on head A of the SAS1 base, with #836's
// live clock store (main) for the heartbeat and the Manual pause. Head A: token A, configuration
// W, Timer (1,0,3600000,0,0), debt 0, balances [(2,track-a,0)], envelope SAS1{W; -; C,O,0,[]; P;
// (1,0,3600000,0,0); 0; [(2,track-a,0)]}: clock lineage C, observation O, UTC 0 and policy P are
// those of the base's slot document (storage_003 slot_document). Clock K is shaped as #1328's
// LiveRuleCreditClock and cuts at elapsed 1500: advanced = the head (its token kept) with Main
// 3600000 - 1500 = 3598500 and SAS1{W; A; C,O1,1500,segments; P; that timer; 0; [(2,track-a,0)]},
// explanation clock-observation-v1; segments [(1000,1000,0),(500,1500,0)] after the heartbeat,
// [(1500,1500,0)] without one. The heartbeat is LiveClockStore::checkpoint at elapsed 1000, UTC
// 1000 on S(1, 1): slot Main 3600000 - 1000 = 3599000. Rule N matches and has only a chat action,
// which the owner's execution gate refuses before any apply(); rule S is B1's +60000 ms. The
// unit's operation is op = operation_key("R", "U1").
namespace sd = subathon::server::detail;
using sas1_document::Seg;
const std::string clock_cut = "clock-observation-v1";
core::TimerState sas1_timer(std::int64_t main) {
    return {core::TimerLifecycle::Active, core::CountdownPhase::Main, main, 0, false};
}
std::vector<ApplicationBalance> track_a() {
    return {{ApplicationBalanceKind::score, "track-a", 0}};
}
ApplicationStateSnapshot head_a() {
    return {"A",
            {sas1_document::state_format,
             sas1_document::encode(
                 {"W", std::nullopt, "C", "O", 0, {}, "P", sas1_timer(3600000), 0, track_a()})},
            "W",
            sas1_timer(3600000),
            0,
            track_a()};
}
const QString &v23_sas1_base() {
    static const storage_003_fixture::DisposableFile file;
    static const bool built = [] {
        build_v23_base(file, head_a());
        return true;
    }();
    static_cast<void>(built);
    static const QString path = file.path();
    return path;
}
const std::vector<Seg> after_heartbeat{{1000, 1000, false}, {500, 1500, false}};
const std::vector<Seg> without_heartbeat{{1500, 1500, false}};
class LiveShapedClock final : public RuleCreditClock {
  public:
    bool heartbeat = true;
    bool unavailable = false;
    std::optional<RuleCreditCut> advance(const SqliteWorkSession &,
                                         const ApplicationStateSnapshot &head) override {
        if (unavailable)
            return std::nullopt;
        RuleCreditCut cut{head, clock_cut, {}, false};
        cut.advanced.timer.main_remaining_ms -= 1500;
        cut.advanced.envelope.document =
            sas1_document::encode({head.configuration_ref, head.token, "C", "O1", 1500,
                                   heartbeat ? after_heartbeat : without_heartbeat, "P",
                                   cut.advanced.timer, head.time_debt_ms, head.balances});
        return cut;
    }
};
// Declared in this order so the host (in `s`) ends before the owner it borrows.
template <class Clock> struct Sas1Rig {
    ServerFileResolution file = credit_file();
    Clock clock;
    ServerFileRuleActions owner{file, clock};
    Scenario s{ChainStoreLimits{}, v23_sas1_base()};
    Sas1Rig() { s.action_port = &owner; }
};
RootCapture chat_rule() { return configure({32, 256}, {rule("N", Kind::cheer, {}, {chat("n")})}); }
RootCapture unmatched_rule() {
    return configure({32, 256}, {rule("N", Kind::named_event, "never", {chat("n")})});
}
const sd::LiveConfig live_config{
    "W", {core::TimerEndMode::Grace, 0, core::GraceReuse::Fresh, std::nullopt}};
// One live clock store work on the scenario's writer, between host turns.
sd::LiveOutcome
live(Scenario &s,
     const std::function<StorageError(SqliteWriter &, sd::LiveClockStore::Done)> &enqueue) {
    auto out = std::make_shared<std::optional<sd::LiveOutcome>>();
    require(enqueue(*s.writer, [out](sd::LiveOutcome o) { out->emplace(std::move(o)); }) ==
                StorageError::none,
            "The live clock work is admitted");
    require(QTest::qWaitFor([out] { return out->has_value(); }, 10000),
            "The live clock work completes");
    return std::move(**out);
}
qint64 slot_value(Scenario &s, const QString &column) {
    return s.scalar("SELECT " + column + " FROM main.subathon_clock_checkpoint");
}
void heartbeat(Scenario &s) {
    const auto out = live(s, [](SqliteWriter &w, sd::LiveClockStore::Done done) {
        return sd::LiveClockStore::checkpoint(
            w, {{"A", 1}, live_config, {"O-heartbeat", "C", 1000, 1000}}, std::move(done));
    });
    require(out.transaction == TransactionOutcome::committed &&
                out.refused == sd::LiveRefusal::none && out.write == sd::LiveWrite::heartbeat,
            "The heartbeat commits as a heartbeat");
    require(slot_value(s, "main_ms") == 3599000, "The heartbeat's slot Main is 3599000");
}
// One host turn whose outcome must be `expected`; the actual outcome is named on failure.
#define EXPECT_TURN(scenario, expected)                                                            \
    do {                                                                                           \
        static const char *names_[] = {"idle",     "committed", "rolled_back",                     \
                                       "conflict", "held",      "stopped"};                        \
        const auto outcome_ = (scenario).step().outcome;                                           \
        QVERIFY2(outcome_ == (expected),                                                           \
                 qPrintable(QString("turn outcome %1").arg(names_[int(outcome_)])));               \
    } while (false)
#define EXPECT_SNAPSHOT(actual, expected, what)                                                    \
    do {                                                                                           \
        const auto diff_ = sas1_document::snapshot_difference(actual, expected, what);             \
        QVERIFY2(diff_.isEmpty(), qPrintable("Snapshot differs at " + diff_));                     \
    } while (false)
// The head after H1/H2's unit: the cut's typed row and SAS1 (basis A) under the unit's token.
ApplicationStateSnapshot cut_head(const std::string &token, const std::vector<Seg> &segments,
                                  std::int64_t main) {
    return {
        token,
        {sas1_document::state_format, sas1_document::encode({"W", "A", "C", "O1", 1500, segments,
                                                             "P", sas1_timer(main), 0, track_a()})},
        "W",
        sas1_timer(main),
        0,
        track_a()};
}
// H1 (failure path 1): after a heartbeat, a unit without effects commits the cut: head =
// {rule-chain.state:op, SAS1{W; A; C,O1,1500,[(1000,1000,0),(500,1500,0)]; P; (1,0,3598500,0,0);
// 0; [(2,track-a,0)]}, typed the same}; the bundle's advanced_before is that state under
// rule-chain.advanced:op; slot Main 3598500, revision 1 + 1 = 2.
void ChainCases::h1336aHeartbeatUnitWithoutEffectsCommitsTheCut() {
    Sas1Rig<LiveShapedClock> rig;
    auto &s = rig.s;
    CHAIN_OK(s.vn());
    heartbeat(s);
    s.arrive("R", chat_rule());
    EXPECT_TURN(s, TurnOutcome::committed);
    const auto op = operation_key("R", "U1");
    EXPECT_SNAPSHOT(app_head(s), cut_head("rule-chain.state:" + op, after_heartbeat, 3598500),
                    "head");
    const auto bundle = unit_operation(s, "U1");
    QVERIFY(bundle.has_value());
    EXPECT_SNAPSHOT(bundle->advanced_before,
                    cut_head("rule-chain.advanced:" + op, after_heartbeat, 3598500),
                    "advanced_before");
    QCOMPARE(bundle->advance_explanation, clock_cut);
    QVERIFY(bundle->effects.empty());
    QVERIFY(bundle->transitions.empty());
    QCOMPARE(slot_value(s, "main_ms"), qint64(3598500));
    QCOMPARE(slot_value(s, "revision"), qint64(2));
}
// H2 (path 1, no heartbeat yet): the unit commits the cut with segments [(1500,1500,0)] and
// observation O1 (today the head keeps A's observation O).
void ChainCases::h1336bUnitWithoutEffectsBeforeAHeartbeatTakesTheCut() {
    Sas1Rig<LiveShapedClock> rig;
    auto &s = rig.s;
    rig.clock.heartbeat = false;
    CHAIN_OK(s.vn());
    s.arrive("R", chat_rule());
    EXPECT_TURN(s, TurnOutcome::committed);
    const auto op = operation_key("R", "U1");
    EXPECT_SNAPSHOT(app_head(s), cut_head("rule-chain.state:" + op, without_heartbeat, 3598500),
                    "head");
    const auto bundle = unit_operation(s, "U1");
    QVERIFY(bundle.has_value());
    EXPECT_SNAPSHOT(bundle->advanced_before,
                    cut_head("rule-chain.advanced:" + op, without_heartbeat, 3598500),
                    "advanced_before");
    QCOMPARE(bundle->advance_explanation, clock_cut);
    QCOMPARE(slot_value(s, "main_ms"), qint64(3598500));
    QCOMPARE(slot_value(s, "revision"), qint64(2));
}
// H3 (failure path 2 and the next live semantic write): after a heartbeat, rule S's credit
// commits: head Main 3598500 + 60000 = 3658500, its SAS1 H1's with that timer, one effect as B1.
// Then LiveClockStore::set_manual_pause(on) on that head (expected {its token, revision 2},
// lineage C, elapsed 0 since the head) commits as a semantic write with no refusal.
void ChainCases::h1336cCreditThenLivePauseCommits() {
    Sas1Rig<LiveShapedClock> rig;
    auto &s = rig.s;
    CHAIN_OK(s.vn());
    heartbeat(s);
    s.arrive("R", credit_rule());
    EXPECT_TURN(s, TurnOutcome::committed);
    const auto token = "rule-chain.state:" + operation_key("R", "U1");
    EXPECT_SNAPSHOT(app_head(s), cut_head(token, after_heartbeat, 3658500), "head");
    const auto bundle = unit_operation(s, "U1");
    QVERIFY(bundle.has_value());
    QVERIFY(one_time_credit(*bundle));
    const auto pause = live(s, [&](SqliteWriter &w, sd::LiveClockStore::Done done) {
        return sd::LiveClockStore::set_manual_pause(
            w, {{token, 2}, live_config, {"O-pause", "C", 2000, 0}, true}, std::move(done));
    });
    QVERIFY(pause.transaction == TransactionOutcome::committed);
    QVERIFY(pause.refused == sd::LiveRefusal::none);
    QVERIFY(pause.write == sd::LiveWrite::semantic);
}
// H4 (D6, addendum A1): no heartbeat, K answers nullopt and no rule matches the event, so no
// apply() asks K: the unit holds, rolls back, is retried once and rolls back again; review()
// lists automatic_attempts_stopped (cause writer_rollback, offers [resume]); the head is A, whole.
void ChainCases::h1336dClockUnavailableHoldsAUnitWithoutEffects() {
    Sas1Rig<LiveShapedClock> rig;
    auto &s = rig.s;
    rig.clock.unavailable = true;
    CHAIN_OK(s.vn());
    const auto receipt = s.arrive("R", unmatched_rule());
    EXPECT_TURN(s, TurnOutcome::rolled_back);
    EXPECT_TURN(s, TurnOutcome::rolled_back);
    QVERIFY(s.run().empty());
    const auto items = s.review();
    const auto item = std::ranges::find_if(items, [&](const HeldItem &i) {
        return i.reason == HoldReason::automatic_attempts_stopped && i.receipt == receipt;
    });
    QVERIFY(item != items.end());
    QVERIFY(item->cause == StopCause::writer_rollback);
    QVERIFY(item->offers == std::vector<Offer>{Offer::resume});
    EXPECT_SNAPSHOT(app_head(s), head_a(), "head");
}
// H5 (D4 reuse): #1121's CreditClock (advanced = the head, explanation empty) and rule S: the
// unit commits; the recorded advanced_before is head A, whole (token A); the explanation is
// empty; after's typed Main is 3600000 + 60000 = 3660000.
void ChainCases::h1336eUnadvancedCutReusesTheHead() {
    Sas1Rig<CreditClock> rig;
    auto &s = rig.s;
    CHAIN_OK(s.vn());
    s.arrive("R", credit_rule());
    EXPECT_TURN(s, TurnOutcome::committed);
    const auto bundle = unit_operation(s, "U1");
    QVERIFY(bundle.has_value());
    EXPECT_SNAPSHOT(bundle->advanced_before, head_a(), "advanced_before");
    QVERIFY(bundle->advance_explanation.empty());
    QCOMPARE(bundle->after.timer.main_remaining_ms, std::int64_t{3660000});
}
// I1026-RB (advisor 1026.8 point 3, conditions a-c): a writer-reported rollback (C7) is retried
// automatically once; the same unit rolled back again is held, only that unit and its chain
// (a). It keeps its two kind 0 closures, stays non-terminal and gets no conflict audit (b), and
// another chain still commits (a). A restart releases it: exactly one new attempt (c).
void ChainCases::c1026eRepeatedRollbackHoldsUnitUntilRestart() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R1", configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-one", "one")}),
                                         rule("T", Kind::named_event, "one", {add("t", 5)})}));
    QVERIFY(s.step().outcome == TurnOutcome::committed); // R1's first unit admits E1
    const auto e1 = s.event("R1", 1);
    for (int i = 0; i < 2; ++i) { // E1's pass, then its one automatic retry
        CHAIN_OK(s.fail_next_unit());
        const auto turn = s.step();
        QVERIFY(turn.outcome == TurnOutcome::rolled_back && turn.chain == s.key("R1") &&
                turn.anchor == e1);
    }
    s.arrive("R2", configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r2", 1)})}));
    const auto other = s.step(); // E1 is held, so the next unit is R2's
    QVERIFY(other.outcome == TurnOutcome::committed && other.chain == s.key("R2"));
    QVERIFY(s.run().empty());
    const auto held = s.rows("R1");
    const auto on_e1 = [&](const ChainRows &r) {
        return count(r.attempts, [&](auto &a) { return a.anchor == e1; });
    };
    QVERIFY(held.units.size() == 1 && !held.terminal && on_e1(held) == 2);
    QVERIFY(held.closures.size() == 2 && std::ranges::all_of(held.closures, [](auto &c) {
                return c.kind == ClosureKind::rolled_back && !c.decision;
            }));
    QVERIFY(!has(s.audits(), AuditKind::conflict));
    QCOMPARE(s.credit(e1), 0);
    CHAIN_OK(s.restart());
    const auto resumed = s.run();
    QVERIFY(resumed.size() == 1 && resumed.at(0).outcome == TurnOutcome::committed &&
            resumed.at(0).anchor == e1);
    QCOMPARE(on_e1(s.rows("R1")), std::size_t{3});
    QCOMPARE(s.credit(e1), 5);
}
// Unknown never becomes a known value (advisor 1026.9; AGENTS.md): a chain whose stored
// documents do not decode is history_unavailable to load() (C5), so its durable read-back has no
// rows either, rather than rows with an empty pass, context or default limits.
void ChainCases::c1026fUnreadableChainHasNoRows() {
    for (const auto c : {Corruption::undecodable_pass, Corruption::missing_capture}) {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        CHAIN_OK(s.corrupt("R", s.event("R", 1), c));
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::history_unavailable);
        QVERIFY(!s.host->rows(s.key("R")));
    }
}
// Advisor 1026.8 point 4 and §5: after COMMIT, an outcome the host cannot classify fails closed
// and stops every chain turn until a restart. The contract defines no error channel for it
// (step() is not noexcept and ActionOwner::dispatch has none), so this row takes the failure to
// reach step()'s caller. R's first unit commits (+5000, admits E1, queues a chat job); its
// dispatch throws. No later turn runs, and nothing beyond that committed unit is written.
void ChainCases::c1026gFailureAfterCommitStopsAllTurns() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), chat("c"), spawn("to-a", "a")}));
    s.actions.throw_on_dispatch = true;
    bool surfaced = false;
    try {
        (void)s.step();
    } catch (const std::runtime_error &) {
        surfaced = true;
    }
    QVERIFY(surfaced);
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    QVERIFY(s.run().empty());
    const auto r = s.rows("R");
    QVERIFY(r.units.size() == 1 && r.events.size() == 2 && r.attempts.size() == 1 &&
            r.closures.empty());
    QCOMPARE(s.credit("R"), 5000);
    QCOMPARE(s.credit(r.events.at(1).event.binding.event), 0);
}
// R1026b1-6 (unknown never becomes known, advisor 1026.9): R's child event takes the
// configuration in force at its admission (§3.3, [16]), here R2's configuration. When that
// configuration's stored document no longer reads (over its bound, C16), load(R) refuses
// (§4 Reads: bounds before decoding, resource_limit), so R's read-back has no rows either.
void ChainCases::c1026hUndecodableChildConfigurationHasNoRows() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-one", "one")}),
                                        rule("T", Kind::named_event, "one", {add("t", 5)})}));
    s.arrive("R2", configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r2", 1)})}));
    // 1: R's first unit admits E1 under the configuration in force, R2's (cfg-2); 2: E1's pass;
    // 3: R2's first unit.
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    QVERIFY(s.rows("R").events.size() == 2 && s.rows("R2").events.size() == 1);
    CHAIN_OK(s.corrupt("R2", "R2", Corruption::oversized_configuration));
    QVERIFY(s.host->load(s.key("R")) == ChainRefusal::resource_limit);
    QVERIFY(!s.host->rows(s.key("R")));
}
// R1026b1-8 (advisor 1026.8 point 4, 1026.11, I1026-RB c): only a restart, a new host on a reopened
// writer, releases the stopped latch and the holds. A second start() on the same host after a
// completed start is refused (taken here as `unavailable`: startup does not run, [66]), and the
// hold and the latch survive it.
void ChainCases::c1026iSecondStartIsRefusedAndKeepsHolds() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R1", configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-one", "one")}),
                                         rule("T", Kind::named_event, "one", {add("t", 5)})}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    for (int i = 0; i < 2; ++i) { // E1's pass is rolled back twice: held (I1026-RB)
        CHAIN_OK(s.fail_next_unit());
        QVERIFY(s.step().outcome == TurnOutcome::rolled_back);
    }
    QVERIFY(s.host->start() == ChainRefusal::unavailable);
    QVERIFY(s.run().empty()); // still held
    QCOMPARE(s.credit(s.event("R1", 1)), 0);
    s.arrive("R2", milestones({add("r", 5000), chat("c")}));
    s.actions.throw_on_dispatch = true;
    bool surfaced = false;
    try {
        (void)s.step(); // R2's first unit commits; its dispatch fails after COMMIT: stopped
    } catch (const std::runtime_error &) {
        surfaced = true;
    }
    QVERIFY(surfaced);
    QVERIFY(s.host->start() == ChainRefusal::unavailable);
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
}
// R1026b1-4 (ii): begin_disposition opens the chain in a scratch core as load() does. With a
// profile whose owned bytes cannot hold the chain, load() is capacity_hold (C16, §4 Reads), and
// begin_disposition reports the same hold, not history_unavailable.
void ChainCases::c1026jScratchOpenCapacityHoldIsCapacityHold() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto e1 = s.event("R", 1);
    auto tight = s.limits;
    tight.profile.owned_bytes = 1;
    CHAIN_OK(s.restart(tight));
    QVERIFY(s.host->load(s.key("R")) == ChainRefusal::capacity_hold);
    QVERIFY(s.host->begin_disposition(s.key("R"), e1) == chain::BeginDisposition::capacity_hold);
}
} // namespace

// 1026.12 Q1026-CTX: a child's internal receipt references a new MCA1 arrival-context record
// (§3.3 Context), written by the shipped modifier_capture_detail::encode from what the host
// holds: the receipt identity and arrival and the issued event (event, root, parent). The cut,
// decision, original and successor are absent, never defaulted.
#include "modifier_capture_codec.hpp"

namespace {
void ChainCases::c1026kChildContextIsMca1() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    // R2's configuration is the one in force when R's first unit admits E1 (§3.3, [16]), so the
    // context links E1 to it, not to R's own configuration.
    const auto second = configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r2", 1)})});
    const auto in_force = second.configuration.data().configuration_ref;
    s.arrive("R2", second);
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto child = s.rows("R").events.at(1);
    const auto &e1 = child.event.binding.event;
    std::optional<core::ReceiptRecord> receipt;
    std::optional<RetainedDocument> document;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            receipt = read_receipt(session, child.receipt);
            if (receipt)
                document = SqliteRetainedContextStore(session).find(
                    {RetainedKind::arrival_context,
                     receipt->original_arrival.modifier_context_ref});
            return QVariant(1);
        },
        10000);
    QVERIFY(receipt && document);
    std::optional<modifier_capture_detail::DecodedCapture> decoded;
    try {
        core::ModifierStackLimits limits{262144, 262144, 65536}; // modifier_capture.cpp:401
        decoded = modifier_capture_detail::decode(*document, false, limits);
    } catch (...) {
    }
    QVERIFY(decoded);
    QVERIFY(decoded->identity == internal("rule-chain.event", "R", e1));
    QVERIFY(decoded->arrival == receipt->original_arrival);
    QCOMPARE(decoded->arrival.configuration_ref, in_force);
    QVERIFY(document->configuration && document->configuration->reference == in_force);
    QVERIFY(decoded->event.event_ref == e1 && decoded->event.root_ref == "R" &&
            decoded->event.parent_ref == std::optional<std::string>("R"));
    QVERIFY(!decoded->cut && !decoded->decision);
}

// 1026.12: the cutoff notice job's document (RCN1, job-internal) is framed losslessly: the magic,
// then the root ref and the cutoff's last event ref, each as a u32 big-endian length and its
// bytes, then that event's ordinal as a u32 big-endian. Built here from that layout (C12 shape).
void ChainCases::c1026lCutoffNoticeDocumentIsFramed() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R",
             configure({2, 256}, {rule("S", Kind::cheer, {}, {spawn("a", "a"), spawn("b", "b")}),
                                  rule("A", Kind::named_event, "a", {spawn("a2", "a2")}),
                                  rule("B", Kind::named_event, "b", {spawn("b2", "b2")})}));
    s.run();
    const auto r = s.rows("R");
    QVERIFY(r.cutoff && r.cutoff->last.ordinal == 3);
    std::optional<QByteArray> body;
    (void)qt_test_support::run_work(
        *s.writer,
        [&](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            const auto unit = session.execute(
                {"SELECT unit_ref FROM subathon_rule_chain_cutoffs WHERE installation_ref=? AND "
                 "root_ref=?",
                 {QByteArray("I"), QByteArray("R")}});
            if (unit.size() == 1) {
                const auto ref = unit[0][0].toByteArray().toStdString();
                if (const auto job = SqliteDeliveryJobStore(session).lookup(
                        {{"I", operation_key("R", ref)}, notice_key("R", 3)}))
                    body = job->action_document;
            }
            return QVariant(1);
        },
        10000);
    QVERIFY(body);
    QCOMPARE(*body,
             QByteArray("RCN1") + field("R") + field(r.cutoff->last.binding.event) + be32(3));
}

// 1026.12 Q1026-GRP: a release and terminality read a source unit's groups from the group owner
// (MilestonePort::staged). An owner that cannot answer holds the chain: no release unit runs and
// the chain is not terminal, as it would be if it had no groups.
void ChainCases::c1026mUnavailableGroupsHoldTheChain() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    stage(s, "R", {"M1"});
    s.milestones.staged_unavailable = true;
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    s.group("O1-R", GroupState::released);
    QVERIFY(s.run().empty());
    const auto r = s.rows("R");
    QVERIFY(r.occurrences.empty() && r.units.size() == 1 && !r.terminal);
    QVERIFY(s.host->open_chains() == std::vector{s.key("R")}); // It keeps its place (#1624).
}

// R1026b1-1 (§4 Reads, C18): a capacity hold is retried after capacity frees, never a conflict.
// The smallest owned-bytes budget at which load(R) opens is found through load() itself; under it
// the chain opens but its next pass cannot begin. That turn is held: no attempt, no closure and no
// conflict audit, and it stays held after capacity is reported while the budget is unchanged.
// With the default budget the same pass commits.
void ChainCases::c1026nOwnBytesCapacityHoldAtBeginIsHeld() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto e1 = s.event("R", 1);
    const auto defaults = s.limits; // restart(l) overwrites s.limits
    std::size_t refused = 1, opens = defaults.profile.owned_bytes;
    while (opens - refused > 1) {
        const auto mid = refused + (opens - refused) / 2;
        auto probe = defaults;
        probe.profile.owned_bytes = mid;
        CHAIN_OK(s.restart(probe));
        (s.host->load(s.key("R")) == ChainRefusal::none ? opens : refused) = mid;
    }
    auto tight = defaults;
    tight.profile.owned_bytes = opens;
    CHAIN_OK(s.restart(tight));
    QVERIFY(s.host->load(s.key("R")) == ChainRefusal::none);
    const auto held = s.step();
    QVERIFY(held.outcome == TurnOutcome::held && held.chain == s.key("R"));
    s.host->capacity_reported();
    QVERIFY(s.step().outcome == TurnOutcome::held);
    const auto r = s.rows("R");
    QVERIFY(r.closures.empty() && count(r.attempts, [&](auto &a) { return a.anchor == e1; }) == 0);
    QVERIFY(!has(s.audits(), AuditKind::conflict));
    CHAIN_OK(s.restart(defaults));
    const auto pass = s.step();
    QVERIFY(pass.outcome == TurnOutcome::committed && pass.anchor == e1);
    QCOMPARE(s.credit(e1), 7000);
}
} // namespace

// Codex fix round 1 (verification of a75c5deb, session 01a2371a).
namespace {
// V1026b1-1 (§3.3, [16]; §5 step 2): a rolled-back unit admitted nothing, so its retry captures
// the configuration in force at the retry and writes its own capture row. E1's pass proposes E2
// and writes E2's capture and event, then the group owner's stage() fails with a SQL error, so
// the writer rolls the unit back (a C7 known rollback). R2's arrival then makes R2's
// configuration the one in force. The automatic retry commits, and E2's stored capture names
// R2's configuration.
void ChainCases::c1026oRolledBackCaptureIsNotReused() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R",
             configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-one", "one")}),
                                   rule("T", Kind::named_event, "one", {spawn("to-two", "two")})}));
    QVERIFY(s.step().outcome == TurnOutcome::committed); // R's first unit admits E1
    const auto e1 = s.event("R", 1);
    s.milestones.fail_stage = true;
    const auto failed = s.step();
    QVERIFY(failed.outcome == TurnOutcome::rolled_back && failed.anchor == e1);
    QCOMPARE(s.rows("R").events.size(), std::size_t{2});
    const auto second = configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r2", 1)})});
    const auto in_force = second.configuration.data().configuration_ref;
    s.arrive("R2", second);
    const auto retry = s.step(); // R's pending pass comes before R2's first unit (§6 order)
    QVERIFY(retry.outcome == TurnOutcome::committed && retry.anchor == e1);
    const auto r = s.rows("R");
    QCOMPARE(r.events.size(), std::size_t{3});
    const auto &e2 = r.events.at(2).event.binding;
    QCOMPARE(s.scalar("SELECT count(*) FROM subathon_rule_chain_captures WHERE installation_ref=? "
                      "AND root_ref=? AND capture_ref=? AND configuration_ref=?",
                      {QByteArray("I"), QByteArray("R"), QByteArray::fromStdString(e2.capture),
                       QByteArray::fromStdString(in_force)}),
             qint64(1));
}
// V1026b1-2 ([66]): until start() has completed, no turn may run. A host on a vN store with a
// pending intake that was never started runs no turn (outcome stopped) and writes nothing; once
// started, the same host runs the first unit.
void ChainCases::c1026pNoTurnBeforeStart() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    s.host.reset();
    RuleChainHost host(*s.writer, "I", HostPorts{s.arrivals, s.actions, s.milestones, &s.authority},
                       s.limits);
    QVERIFY(host.step().outcome == TurnOutcome::stopped);
    QVERIFY(!host.rows(s.key("R")));
    QCOMPARE(s.credit("R"), 0);
    CHAIN_OK(host.start());
    QVERIFY(host.step().outcome == TurnOutcome::committed);
    QCOMPARE(s.credit("R"), 5000);
}
// V1026b1-3 (§5 step 4, C3): a read whose read-only rollback is not acknowledged has no known
// end, so nothing it read is returned. The next ROLLBACK's acknowledgement is lost (the writer's
// own seam): a turn fails closed (stopped, also on the next step), and load() is unavailable
// rather than `none`. A restart reads the committed rows.
void ChainCases::c1026qLostReadRollbackAckFailsClosed() {
    for (const bool turn : {true, false}) {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r", 5)})}));
        QVERIFY(s.step().outcome == TurnOutcome::committed); // nothing is left to run
        QVERIFY(faults::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *s.writer, faults::WorkControlFault::lose_next_rollback_ack) ==
                StorageError::none);
        if (turn) {
            QVERIFY(s.step().outcome == TurnOutcome::stopped);
            QVERIFY(s.step().outcome == TurnOutcome::stopped);
        } else {
            QVERIFY(s.host->load(s.key("R")) == ChainRefusal::unavailable);
        }
        CHAIN_OK(s.crash_restart());
        QCOMPARE(s.rows("R").units.size(), std::size_t{1});
        QCOMPARE(s.credit("R"), 5);
    }
}
// V1026b1-4 (1026.8 (4), §5 step 2): an owner failure before COMMIT is deterministic whatever its
// type, so a throw outside std::exception closes E1's pass as a conflict, as C17: one kind 0
// closure without a decision, a conflict audit, no effect and no automatic retry.
void ChainCases::c1026rForeignThrowBeforeCommitIsConflict() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto e1 = s.event("R", 1);
    s.actions.throw_foreign = true; // E1's pass: A's +7000 throws, once
    const auto turn = s.step();
    QVERIFY(turn.outcome == TurnOutcome::conflict && turn.anchor == e1);
    const auto r = s.rows("R");
    QVERIFY(r.units.size() == 1 && r.closures.size() == 1 &&
            r.closures.at(0).kind == ClosureKind::rolled_back && !r.closures.at(0).decision);
    QVERIFY(has(s.audits(), AuditKind::conflict));
    QVERIFY(s.run().empty());
    QCOMPARE(s.credit(e1), 0);
}
// V1026b1-5 (a) (§3.1, C5): pass_format names the pass codec; the only one is RCP1, format 0
// (rule_chain_codec.hpp). A pass row with any other format is unreadable history even when its
// bytes are RCP1: load() is history_unavailable, there are no rows, the receipt selects
// Unavailable, and after a restart E1's pass does not run.
void ChainCases::c1026sUnknownPassFormatIsUnreadable() {
    Scenario s;
    CHAIN_OK(s.vn());
    const auto k = s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto e1 = s.event("R", 1);
    QCOMPARE(s.scalar("UPDATE subathon_rule_chain_units SET pass_format=1 WHERE "
                      "installation_ref=? AND root_ref=? AND anchor_ref=? RETURNING 1",
                      {QByteArray("I"), QByteArray("R"), QByteArray("R")}),
             qint64(1));
    QVERIFY(s.host->load(s.key("R")) == ChainRefusal::history_unavailable);
    QVERIFY(!s.host->rows(s.key("R")));
    CHAIN_OK(s.restart());
    QVERIFY(std::holds_alternative<chain::Unavailable>(s.host->select(k)));
    QVERIFY(s.run().empty());
    QCOMPARE(s.credit(e1), 0);
}
// V1026b1-5 (b) (C5, 1026.11, T1026b1-2): a chain open in the host whose history stops reading
// mid-session is not run from what the host cached; it is held as load() reports it, before any
// attempt. E1's capture, or the pass of the unit that admitted E1, stops decoding: E1's pass does
// not run, no attempt is written and load() is history_unavailable.
void ChainCases::c1026tChainUnreadableMidSessionIsNotRun() {
    for (const auto c : {Corruption::missing_capture, Corruption::undecodable_pass}) {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto e1 = s.event("R", 1);
        CHAIN_OK(s.corrupt("R", e1, c));
        for (const auto &turn : s.run())
            QVERIFY(turn.outcome != TurnOutcome::committed);
        QCOMPARE(s.credit(e1), 0);
        QCOMPARE(s.scalar("SELECT count(*) FROM subathon_rule_chain_attempts WHERE "
                          "installation_ref=? AND root_ref=?",
                          {QByteArray("I"), QByteArray("R")}),
                 qint64(1));
        QVERIFY(s.host->load(s.key("R")) == ChainRefusal::history_unavailable);
    }
}
// V1026b1-6 (1026.12 Q1026-GRP): a group owner that cannot answer holds the chain, also inside
// the release unit's own transaction. The owner answers staged() when the release is chosen and
// not inside the unit: the unit rolls back and is held. Its attempt is closed with kind 0 and no
// decision (so it is not an open attempt), nothing else is written, there is no conflict audit,
// and no automatic attempt follows. After a restart with an owner that answers, O1-R is released.
void ChainCases::c1026uReleaseOwnerUnavailableInUnitHolds() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    s.group("O1-R", GroupState::released);
    s.milestones.staged_unavailable_in_unit = true;
    const auto held = s.step();
    QVERIFY(held.outcome == TurnOutcome::held && held.purpose == UnitPurpose::released_occurrences);
    const auto r = s.rows("R");
    QVERIFY(r.units.size() == 1 && r.occurrences.empty() && !r.terminal);
    QVERIFY(r.closures.size() == 1 && r.closures.at(0).kind == ClosureKind::rolled_back &&
            !r.closures.at(0).decision);
    QVERIFY(!has(s.audits(), AuditKind::conflict));
    QVERIFY(s.run().empty());
    s.milestones.staged_unavailable_in_unit = false;
    CHAIN_OK(s.restart());
    s.run();
    QVERIFY(disposition(s.rows("R"), "O1-R") == OccurrenceDisposition::admitted);
    QCOMPARE(s.credit(s.event("R", 1)), 1000);
}
} // namespace

// RULES-008 sub-PR b2 (advisor 1026.13): Recovery review, operator decisions and the readers.
// These rows run in server_rules_007_recovery.
namespace {
// The review item for `root`'s chain, if any.
const HeldItem *held_chain(const std::vector<HeldItem> &held, const chain::ChainKey &key) {
    const auto found =
        std::ranges::find_if(held, [&](const HeldItem &h) { return h.chain == key; });
    return found == held.end() ? nullptr : &*found;
}
std::size_t attempts_on(const ChainRows &r, const std::string &anchor) {
    return count(r.attempts, [&](auto &a) { return a.anchor == anchor; });
}
bool decision_audit(const std::vector<Audit> &audits, const Decision &d) {
    return std::ranges::any_of(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.ref == d.decision_ref &&
               a.principal == d.principal;
    });
}

// [74] (1026.12 Q1026-BD): an event that could begin is nullopt, never not_admitted. An event not
// in the history stays not_admitted, and E1 after its pass is duplicate_event (C1).
void ChainCases::c1026vCouldBeginIsNullopt() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto e1 = s.event("R", 1);
    QVERIFY(!s.host->begin_disposition(s.key("R"), e1).has_value());
    QVERIFY(s.host->begin_disposition(s.key("R"), "no-such-event") ==
            chain::BeginDisposition::not_admitted);
    QVERIFY(s.step().outcome == TurnOutcome::committed); // E1's pass
    QVERIFY(s.host->begin_disposition(s.key("R"), e1) == chain::BeginDisposition::duplicate_event);
}
// [73] (1026.10 point 5, 1026.13 Q1026-N): a reader whose read has no known end is unavailable
// (nullopt), never an empty list. The read-only rollback's acknowledgement is lost through the
// writer's own seam, as in c1026q: review(), then notices(), then audits(), each on its own store.
void ChainCases::c1026wReadersSayUnavailable() {
    for (int reader = 0; reader < 3; ++reader) {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r", 5)})}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        QVERIFY(faults::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                    *s.writer, faults::WorkControlFault::lose_next_rollback_ack) ==
                StorageError::none);
        if (reader == 0)
            QVERIFY(!s.host->review().has_value());
        else if (reader == 1)
            QVERIFY(!s.host->notices().has_value());
        else
            QVERIFY(!s.host->audits().has_value());
    }
}
// [76] (1026.13 Q1026-VIS, 1026.11 T1026b1-2): a chain whose history stops reading is listed in
// review() as its own history_unavailable item, mid-session and after a restart. It has a roots
// row, so end_chain is offered. Other held work stays visible: after the restart, R2's crashed
// first unit is listed too (C24).
void ChainCases::c1026xUnreadableChainIsListedPerChain() {
    for (const bool restart : {false, true}) {
        Scenario s;
        CHAIN_OK(s.vn());
        s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
        QVERIFY(s.step().outcome == TurnOutcome::committed);
        const auto e1 = s.event("R", 1);
        std::optional<core::ReceiptId> k2;
        if (restart)
            k2 = s.arrive("R2", milestones());
        CHAIN_OK(s.corrupt("R", e1, Corruption::missing_capture));
        if (restart) {
            CHAIN_OK(s.crash_next_unit()); // R is skipped (V1026b1-5 b); R2's first unit crashes
            QVERIFY(s.step().outcome == TurnOutcome::stopped);
            CHAIN_OK(s.crash_restart());
        }
        const auto held = s.review();
        const auto *r = held_chain(held, s.key("R"));
        QVERIFY(r && r->reason == HoldReason::history_unavailable &&
                r->offers == std::vector{Offer::end_chain});
        if (restart)
            QVERIFY(std::ranges::any_of(held, [&](const HeldItem &h) {
                return h.receipt == k2 && h.reason == HoldReason::first_unit;
            }));
    }
}
// [75] (1026.13 Q1026-HOLD, 1026.8 (3b)/(3c), §4 l.172-173): E1's unit rolled back twice is held
// (I1026-RB). review() lists it as automatic_attempts_stopped with offers resume and end_chain
// (R1 has a roots row). Another chain still commits. Resume releases exactly one further
// attempt, a new attempt row; when that one rolls back the unit is held again. A second resume
// lets the pass commit. No closure carries a decision; each decision audit keeps its ref and
// principal ([77]).
void ChainCases::c1026yResumeReleasesOneAttemptAfterRollbacks() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R1", configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-one", "one")}),
                                         rule("T", Kind::named_event, "one", {add("t", 5)})}));
    QVERIFY(s.step().outcome == TurnOutcome::committed); // R1's first unit admits E1
    const auto e1 = s.event("R1", 1);
    for (int i = 0; i < 2; ++i) {
        CHAIN_OK(s.fail_next_unit());
        QVERIFY(s.step().outcome == TurnOutcome::rolled_back);
    }
    auto held = s.review();
    const auto *item = held_chain(held, s.key("R1"));
    QVERIFY(item && item->reason == HoldReason::automatic_attempts_stopped &&
            item->offers == (std::vector{Offer::resume, Offer::end_chain}));
    QVERIFY(item->cause == StopCause::writer_rollback); // [80]
    QVERIFY(s.run().empty());
    s.arrive("R2", configure({32, 256}, {rule("S", Kind::cheer, {}, {add("r2", 1)})}));
    const auto other = s.run();
    QVERIFY(other.size() == 1 && other.at(0).outcome == TurnOutcome::committed &&
            other.at(0).chain == s.key("R2"));
    CHAIN_OK(s.host->resume(*item, operator_decision));
    CHAIN_OK(s.fail_next_unit());
    const auto once = s.run();
    QVERIFY(once.size() == 1 && once.at(0).outcome == TurnOutcome::rolled_back &&
            once.at(0).anchor == e1);
    QCOMPARE(attempts_on(s.rows("R1"), e1), std::size_t{3});
    held = s.review();
    item = held_chain(held, s.key("R1"));
    QVERIFY(item && item->reason == HoldReason::automatic_attempts_stopped);
    const Decision second{"decision-2", "operator-2"};
    CHAIN_OK(s.host->resume(*item, second));
    const auto passed = s.run();
    QVERIFY(passed.size() == 1 && passed.at(0).outcome == TurnOutcome::committed &&
            passed.at(0).anchor == e1);
    const auto r = s.rows("R1");
    QCOMPARE(attempts_on(r, e1), std::size_t{4});
    QVERIFY(r.closures.size() == 3 && std::ranges::all_of(r.closures, [](auto &c) {
                return c.kind == ClosureKind::rolled_back && !c.decision;
            }));
    QCOMPARE(s.credit(e1), 5);
    const auto audits = s.audits();
    QVERIFY(decision_audit(audits, operator_decision) && decision_audit(audits, second));
}
// [75]: a conflict (C17) also stops automatic attempts until a restart or an operator action
// (§4 l.172-173). review() lists it with offers resume and end_chain; one resume lets E1's pass
// run once more, and it commits (+7000).
void ChainCases::c1026ybConflictHoldIsListedAndReleasedOnce() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto e1 = s.event("R", 1);
    s.actions.bad_observation = true; // once
    QVERIFY(s.step().outcome == TurnOutcome::conflict);
    const auto held = s.review();
    const auto *item = held_chain(held, s.key("R"));
    QVERIFY(item && item->reason == HoldReason::automatic_attempts_stopped &&
            item->offers == (std::vector{Offer::resume, Offer::end_chain}));
    QVERIFY(item->cause == StopCause::conflict); // [80]
    CHAIN_OK(s.host->resume(*item, operator_decision));
    const auto turns = s.run();
    QVERIFY(!turns.empty() && turns.at(0).outcome == TurnOutcome::committed &&
            turns.at(0).anchor == e1);
    QCOMPARE(s.credit(e1), 7000);
}
// Decisions that are not offered write nothing (§6, C24): End chain on a first unit without a
// roots row is not_offered, and its attempt stays open with no closure and no `_ends` row. A
// clearance for an unknown marker, or for a marker already cleared, is not_offered; one
// clearance row remains.
void ChainCases::c1026zDecisionsNotOfferedWriteNothing() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    CHAIN_OK(s.crash_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    const std::vector keys{s.key("R")};
    QVERIFY(s.host->end_chains(keys, operator_decision) == ChainRefusal::not_offered);
    const auto r = s.host->rows(s.key("R"));
    QVERIFY(r && r->attempts.size() == 1 && r->closures.empty() && r->ends.empty());
    QVERIFY(s.host->clear_marker("no-such-marker", operator_decision) == ChainRefusal::not_offered);
    CHAIN_OK(FakeRestoreOwner::write_marker(*s.host, "marker-1"));
    CHAIN_OK(s.host->clear_marker("marker-1", operator_decision));
    QVERIFY(s.host->clear_marker("marker-1", operator_decision) == ChainRefusal::not_offered);
    QCOMPARE(s.scalar("SELECT count(*) FROM subathon_rule_chain_clearances"), qint64(1));
}
// Q1026-WD (1026.13; §6 step 2, C19, C25): a job committed under an uncleared restore marker is
// withheld, also across a restart, and dispatches exactly once after the clearance, never
// before it; a later restart does not dispatch it again. RK's first unit (its own credit)
// queues chat job RK/hello (FakeActions names jobs event/action).
void ChainCases::c1026zbWithheldJobSurvivesRestart() {
    Scenario s;
    CHAIN_OK(s.vn());
    CHAIN_OK(FakeRestoreOwner::write_marker(*s.host, "marker-1"));
    s.arrive("RK", milestones({add("r", 60000), chat("hello")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    QVERIFY(s.actions.dispatched.empty());
    CHAIN_OK(s.restart());
    QVERIFY(s.run().empty());
    QVERIFY(s.actions.dispatched.empty());
    CHAIN_OK(s.host->clear_marker("marker-1", operator_decision));
    s.run();
    QVERIFY(s.actions.dispatched == std::vector<std::string>{"RK/hello"});
    CHAIN_OK(s.restart());
    s.run();
    QCOMPARE(s.actions.dispatched.size(), std::size_t{1});
    QCOMPARE(s.credit("RK"), 60000);
}
} // namespace

// [78] (1026.14 Q1026-WD; specification l.144: persisted queued state, no blind replay). Jobs
// still queued after a restart are dispatched exactly once; claimed (sending) jobs never again.
namespace {
// RK's first unit commits (+60000) and its dispatch fails as the row scripts; the failure reaches
// step()'s caller (I1026-EXC) and the host stops until a restart.
bool commit_then_fail_dispatch(Scenario &s) {
    try {
        (void)s.step();
    } catch (const std::runtime_error &) {
        return true;
    }
    return false;
}
// (b) No marker: the crash falls between the unit's COMMIT and its dispatch, so RK/hello is still
// queued. After the restart it is dispatched once, and a later restart does not repeat it.
void ChainCases::c1026zcQueuedJobDispatchesOnceAfterRestart() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("RK", milestones({add("r", 60000), chat("hello")}));
    s.actions.throw_on_dispatch = true; // before the claim
    QVERIFY(commit_then_fail_dispatch(s));
    QVERIFY(s.actions.dispatched.empty() && s.actions.claimed.empty());
    s.actions.throw_on_dispatch = false;
    CHAIN_OK(s.restart());
    s.run();
    QVERIFY(s.actions.dispatched == std::vector<std::string>{"RK/hello"});
    CHAIN_OK(s.restart());
    s.run();
    QCOMPARE(s.actions.dispatched.size(), std::size_t{1});
    QCOMPARE(s.credit("RK"), 60000);
}
// (c) RK queues RK/one then RK/two. RK/one's claim commits and its start fails, so it is sending;
// RK/two is never reached and stays queued. After the restart only RK/two is dispatched, once;
// RK/one stays on the delivery owner's recover() path.
void ChainCases::c1026zdSendingJobIsNotDispatchedAgain() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("RK", milestones({add("r", 60000), chat("one"), chat("two")}));
    s.actions.claim_then_throw = true;
    QVERIFY(commit_then_fail_dispatch(s));
    QVERIFY(s.actions.dispatched.empty() && s.actions.claimed == std::set<std::string>{"RK/one"});
    CHAIN_OK(s.restart());
    s.run();
    QVERIFY(s.actions.dispatched == std::vector<std::string>{"RK/two"});
    QVERIFY((s.actions.claimed == std::set<std::string>{"RK/one", "RK/two"}));
}
// (d) The owner cannot answer its recovery read: nothing is dispatched, and review() lists the held
// dispatch (dispatch_unavailable, no chain, no offers). When the owner answers again, after a
// restart, RK/hello is dispatched once.
void ChainCases::c1026zeUnavailableDispatchReadIsHeldAndListed() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("RK", milestones({add("r", 60000), chat("hello")}));
    s.actions.throw_on_dispatch = true;
    QVERIFY(commit_then_fail_dispatch(s));
    s.actions.throw_on_dispatch = false;
    s.actions.undispatched_unavailable = true;
    CHAIN_OK(s.restart());
    s.run();
    QVERIFY(s.actions.dispatched.empty());
    const auto held = s.review();
    QVERIFY(std::ranges::any_of(held, [](const HeldItem &h) {
        return h.reason == HoldReason::dispatch_unavailable && !h.chain && h.offers.empty();
    }));
    s.actions.undispatched_unavailable = false;
    CHAIN_OK(s.restart());
    s.run();
    QVERIFY(s.actions.dispatched == std::vector<std::string>{"RK/hello"});
}
// R1026b2-3 (1026.14 condition 2, [78]: nullopt holds dispatch; queued jobs go out once each, in
// committed order). RK/hello is left queued by a failed dispatch; after the restart the owner
// cannot answer its recovery read. RQ's first unit then commits and queues RQ/later: it is held
// too, not dispatched ahead of RK/hello. Once the owner answers, both go out once, RK/hello first.
void ChainCases::c1026zfUnavailableReadHoldsNewJobsInOrder() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("RK", milestones({add("r", 60000), chat("hello")}));
    s.actions.throw_on_dispatch = true;
    QVERIFY(commit_then_fail_dispatch(s));
    s.actions.throw_on_dispatch = false;
    s.actions.undispatched_unavailable = true;
    CHAIN_OK(s.restart());
    s.arrive("RQ", milestones({add("q", 1000), chat("later")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed); // RQ's first unit
    QVERIFY(s.run().empty());
    QVERIFY(s.actions.dispatched.empty());
    s.actions.undispatched_unavailable = false;
    s.run();
    QVERIFY((s.actions.dispatched == std::vector<std::string>{"RK/hello", "RQ/later"}));
    QCOMPARE(s.credit("RQ"), 1000);
}
} // namespace

// Initial-review fix round 1 (review of 22f0a37f, session 26d1223e; advisor 1026.17).
namespace {
// R1026b2-2 ([81], 1026.11 T1026b1-2): review() lists a chain the host does not open at startup,
// as load() reports it: one over the owned-bytes budget (capacity_hold, c1026zg), and one whose
// configuration document is over its bound (resource_limit, c1026zgb; T1026b2-F4: two rows, so
// each records its own red). Each is a history_unavailable item carrying load()'s answer, with
// end_chain (it has a roots row, [76]).
void unopened_chain_is_listed(const bool capacity) {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    if (capacity) {
        auto tight = s.limits;
        tight.profile.owned_bytes = 1;
        CHAIN_OK(s.restart(tight));
    } else {
        CHAIN_OK(s.corrupt("R", "R", Corruption::oversized_configuration));
        CHAIN_OK(s.restart());
    }
    const auto expected = capacity ? ChainRefusal::capacity_hold : ChainRefusal::resource_limit;
    QVERIFY(s.host->load(s.key("R")) == expected);
    const auto held = s.review();
    const auto *r = held_chain(held, s.key("R"));
    QVERIFY(r && r->reason == HoldReason::history_unavailable && r->load == expected &&
            r->offers == std::vector{Offer::end_chain});
}
void ChainCases::c1026zgCapacityHeldChainIsListedAsLoadReportsIt() {
    unopened_chain_is_listed(true);
}
void ChainCases::c1026zgbOversizedChainIsListedAsLoadReportsIt() {
    unopened_chain_is_listed(false);
}
// [79] (1026.17 Q1026-RES; T1026b2-F1): the chain-keyed half. Chains A and B each crash in E1's
// pass, so both hold an open attempt U2 (refs are per chain, §3). Resuming A's item resumes only
// A (+7000 on A's E1); B stays listed with resume and end_chain. A copy of B's item carrying A's
// key is not_offered, since A is no longer held: it never resolves to B. Then B's own item
// resumes B.
void ChainCases::c1026zlResumeNamesTheChainKeyedItem() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("A", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto a1 = s.event("A", 1);
    CHAIN_OK(s.crash_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    s.arrive("B", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto b1 = s.event("B", 1);
    CHAIN_OK(s.crash_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    auto held = s.review();
    const auto *a = held_chain(held, s.key("A"));
    const auto *b = held_chain(held, s.key("B"));
    QVERIFY(a && b && a->reason == HoldReason::open_attempt &&
            b->reason == HoldReason::open_attempt && a->attempt_unit == b->attempt_unit);
    CHAIN_OK(s.host->resume(*a, operator_decision));
    s.run();
    QCOMPARE(s.credit(a1), 7000);
    QCOMPARE(s.credit(b1), 0);
    held = s.review();
    b = held_chain(held, s.key("B"));
    QVERIFY(b && b->reason == HoldReason::open_attempt &&
            b->offers == (std::vector{Offer::resume, Offer::end_chain}) &&
            !held_chain(held, s.key("A")));
    auto foreign = *b;
    foreign.chain = s.key("A");
    QVERIFY(s.host->resume(foreign, operator_decision) == ChainRefusal::not_offered);
    CHAIN_OK(s.host->resume(*b, Decision{"decision-2", "operator"}));
    s.run();
    QCOMPARE(s.credit(b1), 7000);
    QCOMPARE(s.credit(a1), 7000);
}
// V1026b2-1 (Codex fix round 1; §6 offers, [79], [81]): resume acts only where review() offers
// Resume now. R's E1 pass crashes, leaving an open attempt, and after a restart review() offers
// resume and end_chain for it. After a restart with an owned-bytes budget the core cannot meet,
// R's history no longer opens (load() capacity_hold), so review() lists it as history_unavailable
// with end_chain only. Resume with the item read earlier is not_offered and writes nothing: E1's
// attempt stays open with no closure, and nothing is credited.
void ChainCases::c1026zmResumeIsRefusedWhereReviewOffersOnlyEnd() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto e1 = s.event("R", 1);
    CHAIN_OK(s.crash_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    const auto before = s.review();
    const auto *open = held_chain(before, s.key("R"));
    QVERIFY(open && open->reason == HoldReason::open_attempt &&
            open->offers == (std::vector{Offer::resume, Offer::end_chain}));
    const auto earlier = *open;
    auto tight = s.limits;
    tight.profile.owned_bytes = 1;
    CHAIN_OK(s.crash_restart(tight));
    QVERIFY(s.host->load(s.key("R")) == ChainRefusal::capacity_hold);
    const auto now = s.review();
    const auto *listed = held_chain(now, s.key("R"));
    QVERIFY(listed && listed->reason == HoldReason::history_unavailable &&
            listed->offers == std::vector{Offer::end_chain});
    QVERIFY(s.host->resume(earlier, operator_decision) == ChainRefusal::not_offered);
    const auto r = s.rows("R");
    QCOMPARE(attempts_on(r, e1), std::size_t{1});
    QVERIFY(r.closures.empty());
    QCOMPARE(s.credit(e1), 0);
    QCOMPARE(s.credit("R"), 5000);
}
// V1026b2-4 (Codex fix round 2; [83], [80], [81]): a stopped hold is released only where review()
// offers Resume now. Both rows start from E1's unit rolled back twice (I1026-RB), which review()
// lists as automatic_attempts_stopped with resume; the row keeps that item. Then the chain stops
// offering Resume, and the earlier item is not_offered with nothing changed: no release (the
// next turns run nothing), no decision audit, and no new attempt or closure.
namespace {
struct StoppedHold {
    std::string e1;
    HeldItem item;
};
StoppedHold stopped_hold(Scenario &s) {
    s.arrive("R1", configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-one", "one")}),
                                         rule("T", Kind::named_event, "one", {add("t", 5)})}));
    require(s.step().outcome == TurnOutcome::committed, "R1's first unit admits E1");
    const auto e1 = s.event("R1", 1);
    for (int i = 0; i < 2; ++i) {
        require(s.fail_next_unit() == ChainRefusal::none, "Arm the unit failure");
        require(s.step().outcome == TurnOutcome::rolled_back, "E1's pass rolls back");
    }
    const auto held = s.review();
    const auto *item = held_chain(held, s.key("R1"));
    require(item && item->reason == HoldReason::automatic_attempts_stopped &&
                item->offers == (std::vector{Offer::resume, Offer::end_chain}),
            "E1's unit is a stopped hold offering resume");
    return {e1, *item};
}
std::size_t decision_audits(Scenario &s) {
    return count(s.audits(), [](const Audit &a) { return a.kind == AuditKind::decision; });
}
qint64 rows_of(Scenario &s, const char *table) {
    return s.scalar(QString("SELECT count(*) FROM subathon_rule_chain_%1 WHERE "
                            "installation_ref=? AND root_ref=?")
                        .arg(table),
                    {QByteArray("I"), QByteArray("R1")});
}
} // namespace
// Its history stops reading mid-session (E1's capture no longer decodes), so review() lists R1 as
// history_unavailable with end_chain only.
void ChainCases::c1026znStoppedHoldWithUnreadableHistoryIsNotReleased() {
    Scenario s;
    CHAIN_OK(s.vn());
    const auto hold = stopped_hold(s);
    CHAIN_OK(s.corrupt("R1", hold.e1, Corruption::missing_capture));
    const auto now = s.review();
    const auto *listed = held_chain(now, s.key("R1"));
    QVERIFY(listed && listed->reason == HoldReason::history_unavailable &&
            listed->offers == std::vector{Offer::end_chain});
    const auto audits = decision_audits(s);
    const auto attempts = rows_of(s, "attempts");
    const auto closures = rows_of(s, "closures");
    QVERIFY(s.host->resume(hold.item, operator_decision) == ChainRefusal::not_offered);
    QVERIFY(s.run().empty());
    QCOMPARE(decision_audits(s), audits);
    QCOMPARE(rows_of(s, "attempts"), attempts);
    QCOMPARE(rows_of(s, "closures"), closures);
    QCOMPARE(s.credit(hold.e1), 0);
}
// After a restart with an owned-bytes budget R1 cannot meet, R1 does not open (load()
// capacity_hold) and review() lists it as history_unavailable with end_chain only. A stopped hold
// is the host's own state, so the restart has also cleared it; the earlier item names nothing held.
void ChainCases::c1026zoStoppedHoldAfterCapacityRestartIsNotReleased() {
    Scenario s;
    CHAIN_OK(s.vn());
    const auto hold = stopped_hold(s);
    auto tight = s.limits;
    tight.profile.owned_bytes = 1;
    CHAIN_OK(s.restart(tight));
    QVERIFY(s.host->load(s.key("R1")) == ChainRefusal::capacity_hold);
    const auto now = s.review();
    const auto *listed = held_chain(now, s.key("R1"));
    QVERIFY(listed && listed->reason == HoldReason::history_unavailable &&
            listed->offers == std::vector{Offer::end_chain});
    const auto attempts = rows_of(s, "attempts");
    const auto closures = rows_of(s, "closures");
    QVERIFY(s.host->resume(hold.item, operator_decision) == ChainRefusal::not_offered);
    QVERIFY(s.run().empty());
    QCOMPARE(decision_audits(s), std::size_t{0});
    QCOMPARE(rows_of(s, "attempts"), attempts);
    QCOMPARE(rows_of(s, "closures"), closures);
    QCOMPARE(s.credit(hold.e1), 0);
}
// V1026b2-6 (Codex fix round 3; 1026.19, 1026.21): End chain reads while deciding, before it
// writes: the chain's rows and, for terminality (§6 step 3), the group owner's staged groups. R1 is
// held on a Review group (as C31). When that read fails with a SQL error (a SqliteWorkFailure), the
// decision answers unavailable, not conflict, and writes nothing: no `_ends` row, no closure, no
// decision audit. The host keeps running, and the same decision then commits once.
void ChainCases::c1026zpEndChainsReadFailureIsUnavailable() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R1", milestones());
    stage(s, "R1", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    s.group("O1-R1", GroupState::review);
    const std::vector keys{s.key("R1")};
    s.milestones.fail_staged_sql = true; // the next staged() read, inside end_chains
    QVERIFY(s.host->end_chains(keys, operator_decision) == ChainRefusal::unavailable);
    const auto r = s.rows("R1");
    QVERIFY(r.ends.empty() && r.closures.empty() && !r.terminal);
    QCOMPARE(decision_audits(s), std::size_t{0});
    QVERIFY(s.step().outcome == TurnOutcome::idle);
    CHAIN_OK(s.host->end_chains(keys, operator_decision));
    const auto ended = s.rows("R1");
    QVERIFY(ended.terminal && ended.ends.size() == 1 &&
            ended.ends.at(0).decision == operator_decision.decision_ref);
    QCOMPARE(s.credit("R1"), 5000);
}
// V1026b2-7 (Codex fix round 4; 1026.22, 1026.23, [76]): a typed unavailable answer from a port
// stays a per-item hold, never a missing chain. R's pass is done and its group O1-R is staged and
// awaiting release; R has no open attempt, no stopped hold and no marker. When the group owner
// cannot answer staged() (a typed nullopt), R is neither terminal nor runnable, so review() still
// lists it, under its own reason groups_unavailable with end_chain only ([84], 1026.24); R2's
// crashed first unit stays listed too (C24). Ending R then records that reason in its decision
// audit.
void ChainCases::c1026zqTypedGroupUnavailableChainIsListed() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto k2 = s.arrive("R2", milestones());
    CHAIN_OK(s.crash_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    s.milestones.staged_unavailable = true;
    const auto held = s.review();
    const auto *r = held_chain(held, s.key("R"));
    QVERIFY(r != nullptr);
    QVERIFY(r->reason == HoldReason::groups_unavailable &&
            r->offers == std::vector{Offer::end_chain}); // [84]
    QVERIFY(std::ranges::any_of(held, [&](const HeldItem &h) {
        return h.receipt == k2 && h.reason == HoldReason::first_unit;
    }));
    // [84] (1026.24): ending R through its listed item records the reason in the decision audit.
    const std::vector keys{s.key("R")};
    CHAIN_OK(s.host->end_chains(keys, operator_decision));
    const auto audits = s.audits();
    QVERIFY(std::ranges::any_of(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref &&
               a.reason == HoldReason::groups_unavailable;
    }));
}
// V1026b2-8 (Codex fix round 4; §6 End chain, [40], 1026.23): a batch that names one chain twice is
// not offered as a whole: after the first R the chain is terminal, so the second R is not endable.
// The answer is not_offered and nothing is written: no `_ends` row, no closure, no decision audit.
// The same chain named once is then ended, and its decision audit's reason is nullopt, since
// review() listed no item for R ([84], 1026.25).
void ChainCases::c1026zrRepeatedEndKeyIsNotOffered() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    s.group("O1-R", GroupState::review);
    const std::vector twice{s.key("R"), s.key("R")};
    QVERIFY(s.host->end_chains(twice, operator_decision) == ChainRefusal::not_offered);
    const auto r = s.rows("R");
    QVERIFY(r.ends.empty() && r.closures.empty() && !r.terminal);
    QCOMPARE(decision_audits(s), std::size_t{0});
    // T1026b2-F28: a chain held on a Review group is not a review() item ([84], 1026.25).
    QCOMPARE(count(s.review(), [&](const HeldItem &h) { return h.chain == s.key("R"); }),
             std::size_t{0});
    const std::vector once{s.key("R")};
    CHAIN_OK(s.host->end_chains(once, operator_decision));
    QVERIFY(s.rows("R").terminal && s.rows("R").ends.size() == 1);
    // [84] (1026.25): review() listed no item for R (it waits on a Review group), so the decision
    // audit's reason is nullopt.
    const auto audits = s.audits();
    const auto ended = std::ranges::find_if(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref;
    });
    QVERIFY(ended != audits.end());
    QVERIFY(ended->reason == std::optional<HoldReason>{});
}
// T1026b2-F20 ([84], 1026.24: listed only while staged() is the cause): R's pass is done and its
// group O1-R is staged and awaiting release; no attempt, stop or marker. While the group owner
// answers, R is an ordinary non-terminal chain waiting for its group, not a held item, so
// review() leaves it out. While the owner cannot answer, R is listed exactly once, as
// groups_unavailable. When the owner answers again, R is left out again.
void ChainCases::c1026zsGroupHoldIsListedOnlyWhileTheOwnerCannotAnswer() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto listed = [&] {
        return count(s.review(), [&](const HeldItem &h) { return h.chain == s.key("R"); });
    };
    QCOMPARE(listed(), std::size_t{0}); // the owner answers: R just waits for O1-R
    s.milestones.staged_unavailable = true;
    QCOMPARE(listed(), std::size_t{1});
    const auto held = s.review();
    const auto *r = held_chain(held, s.key("R"));
    QVERIFY(r && r->reason == HoldReason::groups_unavailable);
    s.milestones.staged_unavailable = false;
    QCOMPARE(listed(), std::size_t{0});
}
// V1026b2-11 (Codex fix round 5), revised baseline under ADR-0012 by advisor 1026.28 (§6 restart
// order, [84], 1026.24): groups are released before pending event passes, so while staged()
// answers nullopt the group owner blocks R's next work, though R's pending event already makes it
// non-terminal. R's first unit committed and staged O1-R, and E1 (its child) has no pass yet; R
// has no open attempt, stop or marker. The next turn runs nothing, review() lists R as
// groups_unavailable with end_chain only (the cause of the hold), and ending R records that
// reason in its decision audit.
void ChainCases::c1026ztPendingEventChainHeldByGroupOwnerIsListed() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed); // R's first unit admits E1
    s.milestones.staged_unavailable = true;
    QVERIFY(s.step().outcome == TurnOutcome::idle); // E1's pass waits on the group owner
    const auto held = s.review();
    const auto *r = held_chain(held, s.key("R"));
    QVERIFY(r != nullptr);
    QVERIFY(r->reason == HoldReason::groups_unavailable &&
            r->offers == std::vector{Offer::end_chain});
    const std::vector keys{s.key("R")};
    CHAIN_OK(s.host->end_chains(keys, operator_decision));
    const auto audits = s.audits();
    const auto ended = std::ranges::find_if(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref;
    });
    QVERIFY(ended != audits.end());
    QCOMPARE(ended->reason, std::optional<HoldReason>{HoldReason::groups_unavailable});
}
// V1026b2-14 (round 6, the owner's; §4 held chains, C18, [84], 1026.25, 1026.28, 1026.29): a
// capacity hold is the scheduler's own reason, checked before the group owner, and it is not a
// review() item (capacity holds retry automatically, as for first units). As c1026n, R runs under
// the tightest owned-bytes budget at which it opens: E1's pass cannot begin, so the turn is held
// for capacity. Then the group owner stops answering staged(). review() lists no item for R (in
// particular no groups_unavailable), and ending R records the audit reason nullopt.
void ChainCases::c1026zuCapacityHeldChainIsNotAGroupHold() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    const auto defaults = s.limits; // restart(l) overwrites s.limits
    std::size_t refused = 1, opens = defaults.profile.owned_bytes;
    while (opens - refused > 1) {
        const auto mid = refused + (opens - refused) / 2;
        auto probe = defaults;
        probe.profile.owned_bytes = mid;
        CHAIN_OK(s.restart(probe));
        (s.host->load(s.key("R")) == ChainRefusal::none ? opens : refused) = mid;
    }
    auto tight = defaults;
    tight.profile.owned_bytes = opens;
    CHAIN_OK(s.restart(tight));
    const auto held = s.step();
    QVERIFY(held.outcome == TurnOutcome::held && held.chain == s.key("R")); // the capacity hold
    s.milestones.staged_unavailable = true;
    QCOMPARE(count(s.review(), [&](const HeldItem &h) { return h.chain == s.key("R"); }),
             std::size_t{0});
    const std::vector keys{s.key("R")};
    CHAIN_OK(s.host->end_chains(keys, operator_decision));
    const auto audits = s.audits();
    const auto ended = std::ranges::find_if(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref;
    });
    QVERIFY(ended != audits.end());
    QCOMPARE(ended->reason, std::optional<HoldReason>{});
}
// V1026b2-15 (round 7, the owner's; §4 held chains, §6 step 2, [84], 1026.30, 1026.31): the hold
// precedence is stop, then marker, then capacity, then group, so a marker-held chain is
// classified without reading the group owner. R's first unit committed, staged O1-R and admitted
// E1; then the restore owner records a marker, so E1 waits for the clearance. The next staged()
// read would fail with a SQL error. review() still answers and lists R as restore_marker with E1
// pending, ending R commits and records that reason in its decision audit, and staged() was not
// read (the one-shot failure is still armed).
void ChainCases::c1026zvMarkerHoldPrecedesGroupOwnerRead() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones({add("r", 5000), spawn("to-a", "a")}));
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed); // R's first unit admits E1
    CHAIN_OK(FakeRestoreOwner::write_marker(*s.host, "marker-1"));
    s.milestones.fail_staged_sql = true; // the next staged() read fails with a SQL error
    const auto listing = s.host->review();
    QVERIFY(listing.has_value());
    const auto *r = held_chain(*listing, s.key("R"));
    QVERIFY(r != nullptr);
    QVERIFY(r->reason == HoldReason::restore_marker);
    QVERIFY(r->pending_events == std::vector{s.event("R", 1)});
    const std::vector keys{s.key("R")};
    CHAIN_OK(s.host->end_chains(keys, operator_decision));
    const auto audits = s.audits();
    const auto ended = std::ranges::find_if(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref;
    });
    QVERIFY(ended != audits.end());
    QCOMPARE(ended->reason, std::optional<HoldReason>{HoldReason::restore_marker});
    QVERIFY(s.milestones.fail_staged_sql); // staged() was not read
}
// V1026b2-17 (round 8, the owner's; §4 held chains, §6 step 3, [80], [84], 1026.30, 1026.33): the
// stop is classified before any port read, also on a chain whose events all passed. R's first
// unit committed and staged O1-R; O1-R is released, and its release unit rolls back twice
// (I1026-RB), so R's automatic attempts stop with the cause writer_rollback. Every event of R has
// its pass and no attempt is open, so only the group owner could still decide terminality, and
// the next staged() read would fail with a SQL error. review() still answers and lists R as
// automatic_attempts_stopped, ending R commits and records that reason in its decision audit,
// and staged() was not read (the one-shot failure is still armed).
namespace {
// R stopped on its group release, with every event passed (c1026zw, c1026zx).
void stop_on_release(Scenario &s) {
    s.arrive("R", milestones());
    stage(s, "R", {"M1"});
    require(s.step().outcome == TurnOutcome::committed, "R's first unit stages O1-R");
    s.group("O1-R", GroupState::released);
    for (int i = 0; i < 2; ++i) {
        require(s.fail_next_unit() == ChainRefusal::none, "Arm the unit failure");
        const auto turn = s.step();
        require(turn.outcome == TurnOutcome::rolled_back &&
                    turn.purpose == UnitPurpose::released_occurrences,
                "O1-R's release unit rolls back");
    }
}
} // namespace
void ChainCases::c1026zwStopHoldPrecedesGroupOwnerTerminalityRead() {
    Scenario s;
    CHAIN_OK(s.vn());
    stop_on_release(s);
    s.milestones.fail_staged_sql = true; // the next staged() read fails with a SQL error
    const auto listing = s.host->review();
    QVERIFY(listing.has_value());
    const auto *r = held_chain(*listing, s.key("R"));
    QVERIFY(r != nullptr);
    QVERIFY(r->reason == HoldReason::automatic_attempts_stopped);
    QVERIFY(r->cause == StopCause::writer_rollback);
    QVERIFY(r->pending_events.empty());
    const std::vector keys{s.key("R")};
    CHAIN_OK(s.host->end_chains(keys, operator_decision));
    const auto audits = s.audits();
    const auto ended = std::ranges::find_if(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref;
    });
    QVERIFY(ended != audits.end());
    QCOMPARE(ended->reason, std::optional<HoldReason>{HoldReason::automatic_attempts_stopped});
    QVERIFY(s.milestones.fail_staged_sql); // staged() was not read
}
// V1026b2-17, Resume (round 8 precedence audit; [80], [83], 1026.33): Resume classifies the item
// as review() lists it now, so the same stop is released without reading the group owner. As
// c1026zw, R is stopped on its group release with every event passed; its item is taken from
// review() before the failure is armed. Resuming it commits, the decision audit keeps the cause
// writer_rollback, and staged() was not read. With the owner answering again, exactly one further
// automatic attempt runs: O1-R's release commits and writes O1-R's occurrence row. The release
// admits O1-R's event, so R is terminal only after the remaining turns run its pass.
void ChainCases::c1026zxStoppedChainResumesWithoutGroupOwnerRead() {
    Scenario s;
    CHAIN_OK(s.vn());
    stop_on_release(s);
    const auto held = s.review();
    const auto *item = held_chain(held, s.key("R"));
    QVERIFY(item && item->reason == HoldReason::automatic_attempts_stopped);
    s.milestones.fail_staged_sql = true; // the next staged() read fails with a SQL error
    CHAIN_OK(s.host->resume(*item, operator_decision));
    const auto audits = s.audits();
    QVERIFY(std::ranges::any_of(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref && a.cause == StopCause::writer_rollback;
    }));
    QVERIFY(s.milestones.fail_staged_sql); // staged() was not read
    s.milestones.fail_staged_sql = false;
    const auto release = s.step();
    QVERIFY(release.outcome == TurnOutcome::committed &&
            release.purpose == UnitPurpose::released_occurrences);
    const auto released = s.rows("R");
    QVERIFY(released.occurrences.size() == 1 &&
            released.occurrences.at(0).occurrence.occurrence == "O1-R");
    s.run();
    QVERIFY(s.rows("R").terminal);
}
// Green guard (advisor 1026.34; T1026b2-r8-1, T1026b2-r7-2): the stop precedes the restore marker
// (1026.30, 1026.31; item_of's precedence, rule_chain_host.cpp l.1854-1855). As c1026y, E1's pass
// rolls back twice (I1026-RB), so R's automatic attempts stop with the cause writer_rollback and
// E1 stays pending; then the restore owner records a marker, an uncleared marker with pending
// events. review() lists R once, as automatic_attempts_stopped with cause writer_rollback and
// pending {E1}, and ending R records that reason in its decision audit.
void ChainCases::c1026zyStopPrecedesRestoreMarker() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", configure({32, 256}, {rule("S", Kind::cheer, {}, {spawn("to-one", "one")}),
                                        rule("T", Kind::named_event, "one", {add("t", 5)})}));
    QVERIFY(s.step().outcome == TurnOutcome::committed); // R's first unit admits E1
    for (int i = 0; i < 2; ++i) {
        CHAIN_OK(s.fail_next_unit());
        QVERIFY(s.step().outcome == TurnOutcome::rolled_back);
    }
    CHAIN_OK(FakeRestoreOwner::write_marker(*s.host, "marker-1"));
    const auto held = s.review();
    QCOMPARE(count(held, [&](const HeldItem &h) { return h.chain == s.key("R"); }), std::size_t{1});
    const auto *r = held_chain(held, s.key("R"));
    QVERIFY(r && r->reason == HoldReason::automatic_attempts_stopped);
    QVERIFY(r->cause == StopCause::writer_rollback);
    QVERIFY(r->pending_events == std::vector{s.event("R", 1)});
    const std::vector keys{s.key("R")};
    CHAIN_OK(s.host->end_chains(keys, operator_decision));
    const auto audits = s.audits();
    const auto ended = std::ranges::find_if(audits, [&](const Audit &a) {
        return a.kind == AuditKind::decision && a.chain == s.key("R") &&
               a.ref == operator_decision.decision_ref;
    });
    QVERIFY(ended != audits.end());
    QCOMPARE(ended->reason, std::optional<HoldReason>{HoldReason::automatic_attempts_stopped});
}
// [79] (1026.17 Q1026-RES): two first units R and S each crash with their first attempt open,
// both named U1 (attempt refs are per chain, §3). Resuming R's item resumes only R; S stays listed
// with resume only (C24). An item naming R's receipt once R is resumed is not_offered, never S.
// Then S's own item resumes S.
void ChainCases::c1026zhResumeNamesTheHeldItem() {
    Scenario s;
    CHAIN_OK(s.vn());
    const auto kr = s.arrive("R", milestones());
    CHAIN_OK(s.crash_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    const auto ks = s.arrive("S", milestones());
    CHAIN_OK(s.crash_next_unit());
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    const auto first_unit = [](const std::vector<HeldItem> &held,
                               core::ReceiptId k) -> std::optional<HeldItem> {
        for (const auto &h : held)
            if (h.receipt == k && h.reason == HoldReason::first_unit)
                return h;
        return std::nullopt;
    };
    auto held = s.review();
    const auto r = first_unit(held, kr);
    auto si = first_unit(held, ks);
    QVERIFY(r && si && r->attempt_unit == si->attempt_unit);
    CHAIN_OK(s.host->resume(*r, operator_decision));
    s.run();
    QCOMPARE(s.credit("R"), 5000);
    QCOMPARE(s.credit("S"), 0);
    held = s.review();
    si = first_unit(held, ks);
    QVERIFY(si && si->offers == std::vector{Offer::resume} && !first_unit(held, kr));
    auto foreign = *si;
    foreign.receipt = kr;
    QVERIFY(s.host->resume(foreign, operator_decision) == ChainRefusal::not_offered);
    CHAIN_OK(s.host->resume(*si, Decision{"decision-2", "operator"}));
    s.run();
    QCOMPARE(s.credit("S"), 5000);
    QCOMPARE(s.credit("R"), 5000);
}
// [80] (1026.17 Q1026-REL): an unavailable hold, the group owner unable to answer inside the
// release unit (T1026b1-14), is listed with its cause. A resume releases one attempt, which is
// held again while the owner still cannot answer; once it can, a second resume lets the release
// run (O1-R admitted, +1000). Each release's audit keeps its cause, ref and principal.
void ChainCases::c1026ziUnavailableHoldIsReleasedWithItsCause() {
    Scenario s;
    CHAIN_OK(s.vn());
    s.arrive("R", milestones());
    stage(s, "R", {"M1"});
    QVERIFY(s.step().outcome == TurnOutcome::committed);
    s.group("O1-R", GroupState::released);
    s.milestones.staged_unavailable_in_unit = true;
    QVERIFY(s.step().outcome == TurnOutcome::held);
    auto held = s.review();
    auto item = held_chain(held, s.key("R"));
    QVERIFY(item && item->reason == HoldReason::automatic_attempts_stopped &&
            item->cause == StopCause::groups_unavailable);
    CHAIN_OK(s.host->resume(*item, operator_decision));
    const auto again = s.run();
    QVERIFY(again.size() == 1 && again.at(0).outcome == TurnOutcome::held &&
            again.at(0).purpose == UnitPurpose::released_occurrences);
    held = s.review();
    item = held_chain(held, s.key("R"));
    QVERIFY(item && item->cause == StopCause::groups_unavailable);
    s.milestones.staged_unavailable_in_unit = false;
    const Decision second{"decision-2", "operator-2"};
    CHAIN_OK(s.host->resume(*item, second));
    s.run();
    QVERIFY(disposition(s.rows("R"), "O1-R") == OccurrenceDisposition::admitted);
    QCOMPARE(s.credit(s.event("R", 1)), 1000);
    const auto audits = s.audits();
    for (const auto *d : {&operator_decision, &second})
        QVERIFY(std::ranges::any_of(audits, [&](const Audit &a) {
            return a.kind == AuditKind::decision && a.ref == d->decision_ref &&
                   a.principal == d->principal && a.cause == StopCause::groups_unavailable;
        }));
}
// [82] (1026.17 Q1026-NS; writer-transactions-v1: BEGIN is busy -> not_started, Healthy, no
// replay): a clearance whose BEGIN is busy, because another connection holds the write lock,
// writes nothing and answers unavailable without stopping the host. Tried again after the lock
// is released, it commits once.
void ChainCases::c1026zjBusyDecisionIsRetriedWithoutStopping() {
    Scenario s;
    CHAIN_OK(s.vn());
    CHAIN_OK(FakeRestoreOwner::write_marker(*s.host, "marker-1"));
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", "rules007_busy");
        db.setDatabaseName(s.path());
        require(db.open(), "Open a second connection on the store");
        QSqlQuery lock(db);
        require(lock.exec("BEGIN IMMEDIATE"), "Hold the write lock");
        QVERIFY(s.host->clear_marker("marker-1", operator_decision) == ChainRefusal::unavailable);
        require(lock.exec("ROLLBACK"), "Release the write lock");
    }
    QSqlDatabase::removeDatabase("rules007_busy");
    QVERIFY(s.step().outcome == TurnOutcome::idle);
    CHAIN_OK(s.host->clear_marker("marker-1", operator_decision));
    QCOMPARE(s.scalar("SELECT count(*) FROM subathon_rule_chain_clearances"), qint64(1));
}
// [82] (writer-transactions-v1: an item queued behind fail-closed work -> not_started,
// writer_unavailable, Terminal). A guard row, green before the fix (T1026b2-F2): after an unknown
// outcome closes the writer, a clearance never starts and answers unavailable, not conflict.
// Turns stop because the writer is terminal (step()'s own read fails), so the row does not
// observe the host's latch; after a restart the clearance commits once.
void ChainCases::c1026zkClosedWriterDecisionStops() {
    Scenario s;
    CHAIN_OK(s.vn());
    CHAIN_OK(FakeRestoreOwner::write_marker(*s.host, "marker-1"));
    QVERIFY(faults::SqliteWriterWorkAccess::inject_next_control_ack_loss(
                *s.writer, faults::WorkControlFault::lose_next_commit_ack) == StorageError::none);
    const auto unknown = qt_test_support::run_work(
        *s.writer,
        [](SqliteWorkContext ctx) {
            const auto session = ctx.begin();
            (void)session.execute({"SELECT 1", {}});
            session.commit();
            return QVariant(1);
        },
        10000);
    QVERIFY(unknown.transaction == TransactionOutcome::outcome_unknown);
    QVERIFY(s.host->clear_marker("marker-1", operator_decision) == ChainRefusal::unavailable);
    QVERIFY(s.step().outcome == TurnOutcome::stopped);
    CHAIN_OK(s.crash_restart());
    CHAIN_OK(s.host->clear_marker("marker-1", operator_decision));
    QCOMPARE(s.scalar("SELECT count(*) FROM subathon_rule_chain_clearances"), qint64(1));
}
} // namespace

#ifdef RULES_007_CHAIN_RECOVERY
QTEST_GUILESS_MAIN(RulesChainRecovery)
#else
QTEST_GUILESS_MAIN(RulesChainState)
#endif
#include "chain_tests.moc"
