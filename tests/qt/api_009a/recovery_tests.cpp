// SPDX-License-Identifier: GPL-3.0-or-later
// #1622: a restart, live crediting and recovery with more completed events than one unit of
// database work could read chain by chain.
#include "recovery_fixture.hpp"

namespace {
// [76] and [81]: the unreadable chain is its own item. It offers only End, never Resume.
bool damaged(const IntakeResult &r, const rs::chain::ChainKey &chain = unfinishedKey) {
    if (!r.review || !r.review->held || r.review->held->size() != 1)
        return false;
    const auto &item = r.review->held->front();
    return item.chain == chain && item.reason == rs::HoldReason::history_unavailable &&
           item.load == rs::ChainRefusal::history_unavailable &&
           item.offers == std::vector{rs::Offer::end_chain};
}
// The open first attempts of these receipts, each offered once for Resume.
bool interrupted(const IntakeResult &r, std::uint64_t first, std::uint64_t last) {
    if (!r.review || !r.review->held || r.review->held->size() != last - first + 1)
        return false;
    std::set<std::uint64_t> receipts;
    for (const auto &item : *r.review->held)
        if (!item.chain && item.receipt && item.reason == rs::HoldReason::first_unit &&
            item.attempt_unit == "U1" && item.offers == std::vector{rs::Offer::resume})
            receipts.insert(item.receipt->value);
    return receipts.size() == last - first + 1 && *receipts.begin() == first &&
           *receipts.rbegin() == last;
}
bool settled(const IntakeResult &r) {
    return r.state == IntakeState::committed && r.reason == IntakeReason::none && r.review &&
           r.review->held && r.review->held->empty();
}
const QString attemptRows =
    "SELECT a.receipt_id,a.unit_ref,ifnull(c.kind,-1),ifnull(c.decision_ref,X''),"
    "u.unit_ref IS NOT NULL FROM subathon_rule_chain_attempts a "
    "LEFT JOIN subathon_rule_chain_closures c USING(installation_ref,root_ref,unit_ref) "
    "LEFT JOIN subathon_rule_chain_units u USING(installation_ref,root_ref,unit_ref) "
    "WHERE c.kind IS NOT NULL OR u.unit_ref IS NULL OR a.unit_ref<>X'5531' ORDER BY 1,2";
QByteArray receiptId(int id) {
    return QByteArray::fromHex(QByteArray::number(id, 16).rightJustified(16, '0'));
}
} // namespace

class RecoveryTests final : public QObject {
    Q_OBJECT
    std::unique_ptr<History> history;
  private slots:
    void initTestCase() {
        const auto &w = production_profile.writer;
        QVERIFY(w.pending_batches == 136 && w.statements_per_batch == 4096 &&
                w.statement_utf8_bytes == 65536 && w.bound_value_bytes == 33554432 &&
                w.result_rows == 8192 && w.result_value_bytes == 33554432);
        QCOMPARE(rs::ChainStoreLimits{}.profile.active_roots, 64u);
        row([&] {
            QElapsedTimer clock;
            clock.start();
            history = std::make_unique<History>();
            qInfo("%d credits and three copies in %lld ms", many, clock.elapsed());
        });
    }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void A_restart_after_many() {
        row([&] {
            Server s(history->at(many));
            const auto token = s.c.head().token;
            QElapsedTimer clock;
            clock.start();
            const auto first = s.enter();
            const auto start = clock.restart();
            QVERIFY2(settled(first), told(first, s));
            const auto again = s.p.drive();
            qInfo("start %lld ms, one idle turn %lld ms", start, clock.elapsed());
            QVERIFY2(settled(again), told(again, s));
            QVERIFY(s.connectedOnce() && s.c.head().token == token);
            credits(s.c, many);
        });
    }
    void B_restart_with_open_attempts() {
        row([&] {
            Server s(history->at(some));
            (void)s.enter();
            (void)s.deliver(some + 1, some + 25, Server::Then::interrupt);
            const auto attempts = s.c.r.inspect(attemptRows);
            require(attempts.size() == 25 &&
                        s.c.r.count("subathon_rule_intake WHERE phase=2") == 25,
                    "25 captured cheers with an open first attempt");
            const auto r = s.restart();
            QVERIFY2(r.state == IntakeState::held && interrupted(r, some + 1, some + 25),
                     told(r, s));
            QVERIFY(s.connectedOnce() && s.c.r.inspect(attemptRows) == attempts);
            credits(s.c, some);
        });
    }
    void C_resume_one_interrupted_cheer() {
        row([&] {
            Server s(history->at(fits));
            (void)s.enter();
            (void)s.deliver(many, many, Server::Then::interrupt);
            (void)s.deliver(many + 1, many + 1);
            (void)s.deliver(many + 2, many + 2, Server::Then::stop);
            credits(s.c, many);
            const auto interruptedId = receiptId(many);
            const SqlRows open{{interruptedId, QByteArray("U1"), -1, QByteArray(""), 0}};
            require(s.c.r.inspect(attemptRows) == open &&
                        s.c.r.inspect("SELECT receipt_id,phase FROM subathon_rule_intake WHERE "
                                      "phase<>4 ORDER BY 1") ==
                            SqlRows{{interruptedId, 2}, {receiptId(many + 2), 0}},
                    "one interrupted attempt and one pending arrival");

            const auto r = s.restart();
            QVERIFY2(r.state == IntakeState::held && interrupted(r, many, many), told(r, s));
            QVERIFY(s.connectedOnce() && s.c.r.inspect(attemptRows) == open);
            credits(s.c, many + 1);

            s.p.detach();
            {
                Operator host(s.c);
                const core::ReceiptId waiting{many};
                QCOMPARE(host.resume({}, waiting, "U2"), rs::ChainRefusal::not_offered);
                QCOMPARE(host.resume({}, core::ReceiptId{many + 1}, "U1"),
                         rs::ChainRefusal::not_offered);
                QCOMPARE(host.resume({}, waiting, "U1"), rs::ChainRefusal::none);
                QCOMPARE(host.resume({}, waiting, "U1"), rs::ChainRefusal::not_offered);
            }
            QCOMPARE(s.c.r.inspect(attemptRows),
                     (SqlRows{{interruptedId, QByteArray("U1"), 1, QByteArray("g1"), 0}}));
            credits(s.c, many + 1);

            const SqlRows fresh{{interruptedId, QByteArray("U1"), 1, QByteArray("g1"), 0},
                                {interruptedId, QByteArray("U2"), -1, QByteArray(""), 1}};
            for (int pass = 0; pass < 2; ++pass) {
                const auto after = s.restart();
                QVERIFY2(settled(after), told(after, s));
                QCOMPARE(s.c.r.inspect(attemptRows), fresh);
                credits(s.c, many + 2);
            }
        });
    }
    void D_damaged_open_chain() {
        row([&] {
            Server s(history->at(fits));
            (void)s.enter();
            unfinished(s.c);
            (void)s.deliver(many, many);
            (void)s.deliver(many + 1, many + 1, Server::Then::stop);
            credits(s.c, many, 1);
            s.stop();
            seed::commit(s.c.r.db, [](auto &db) {
                (void)db.execute({"UPDATE subathon_rule_chain_captures SET document=X'00' WHERE "
                                  "root_ref=X'52' AND capture_ref=(SELECT capture_ref FROM "
                                  "subathon_rule_chain_events WHERE root_ref=X'52' AND ordinal=1)",
                                  {}});
                require(db.execute({"SELECT changes()", {}}).front().front().toInt() == 1,
                        "one damaged capture");
            });
            const auto stored = unfinishedRows(s.c);
            s.launch();
            const auto r = s.enter();
            QVERIFY2(r.state == IntakeState::held && damaged(r), told(r, s));
            QVERIFY(s.connectedOnce());
            credits(s.c, many + 1, 1);
            s.p.detach();
            Operator host(s.c);
            QCOMPARE(host.resume(unfinishedKey, {}, "U1"), rs::ChainRefusal::not_offered);
            QVERIFY(unfinishedRows(s.c) == stored);
        });
    }
    void E_unit_beside_closure() {
        row([&] {
            Server s(history->at(some));
            unfinished(s.c);
            s.stop();
            seed::commit(s.c.r.db, [](auto &db) {
                (void)db.execute({"INSERT INTO subathon_rule_chain_closures SELECT "
                                  "installation_ref,root_ref,unit_ref,0,NULL FROM "
                                  "subathon_rule_chain_units WHERE root_ref=X'52'",
                                  {}});
            });
            const auto stored = unfinishedRows(s.c);
            require(stored[1].size() == 1 && stored[2].size() == 1 && stored[3].size() == 1,
                    "one attempt with a unit and a closure");
            s.launch();
            const auto r = s.enter();
            QVERIFY2(unfinishedRows(s.c) == stored, "the contradictory chain ran");
            QVERIFY2(r.state == IntakeState::held && damaged(r), told(r, s));
            QVERIFY(s.connectedOnce());
            s.p.detach();
            Operator host(s.c);
            QCOMPARE(host.resume(unfinishedKey, {}, "U1"), rs::ChainRefusal::not_offered);
            const auto rows = host.host.rows(unfinishedKey);
            QVERIFY(rows && !rows->terminal && unfinishedRows(s.c) == stored);
            credits(s.c, some, 1);
        });
    }
    void FH_live_crossing() {
        row([&] {
            Server s(history->at(fits));
            const auto r = s.enter();
            QVERIFY2(settled(r), told(r, s));
            QVERIFY(s.connectedOnce());
            credits(s.c, fits);
            for (const int cheers : {many, many + 1}) {
                const auto token = s.c.head().token;
                QCOMPARE(s.deliver(cheers, cheers), std::vector{ci::IntakeStatus::committed});
                const auto after = s.p.drive();
                QVERIFY2(settled(after), told(after, s));
                QVERIFY2(!after.review->audits && !after.review->notices && !after.review->rows,
                         "only held work is requested");
                QVERIFY(s.c.head().token != token && s.p.opens == 1);
                credits(s.c, cheers);
            }
        });
    }
    void G_old_cheer_after_restart() {
        row([&] {
            Server s(history->at(many));
            const auto r = s.enter();
            QVERIFY2(settled(r), told(r, s));
            const auto token = s.c.head().token;
            const auto effects = s.c.r.inspect("SELECT * FROM subathon_app_effects");
            for (const int old : {1, many})
                QCOMPARE(s.deliver(old, old), std::vector{ci::IntakeStatus::exact_replay});
            const auto after = s.p.drive();
            QVERIFY2(settled(after), told(after, s));
            QCOMPARE(s.c.head().token, token);
            QVERIFY(s.c.r.inspect("SELECT * FROM subathon_app_effects") == effects);
            credits(s.c, many);
        });
    }
    void I_open_chain_without_receipt() {
        row([&] {
            Server s(history->at(some));
            (void)s.enter();
            unfinished(s.c);
            (void)s.deliver(some + 1, some + 1, Server::Then::stop);
            s.stop();
            loseReceipt(s, "R");
            const auto stored = unfinishedRows(s.c);
            s.launch();
            const auto r = s.enter();
            QVERIFY2(unfinishedRows(s.c) == stored, "the chain with a missing receipt ran");
            QVERIFY2(r.state == IntakeState::held && damaged(r), told(r, s));
            QVERIFY(s.connectedOnce());
            credits(s.c, some + 1, 1);
            s.p.detach();
            Operator host(s.c);
            QCOMPARE(host.resume(unfinishedKey, {}, "U1"), rs::ChainRefusal::not_offered);
            QVERIFY(unfinishedRows(s.c) == stored);
        });
    }
    void J_completed_chain_without_receipt() {
        row([&] {
            Server s(history->at(some));
            const auto effects = s.c.r.inspect("SELECT * FROM subathon_app_effects");
            const auto units = s.c.r.count("subathon_rule_chain_units");
            s.stop();
            loseReceipt(s, "rule-intake:1");
            s.launch();
            const auto token = s.c.head().token;
            const auto r = s.enter();
            const rs::chain::ChainKey chain{"I", "rule-intake:1"};
            QVERIFY2(r.state == IntakeState::held && damaged(r, chain), told(r, s));
            QVERIFY(s.connectedOnce());
            QVERIFY(s.c.head().token == token);
            QVERIFY(s.c.r.inspect("SELECT * FROM subathon_app_effects") == effects);
            QCOMPARE(s.c.r.count("subathon_rule_chain_units"), units);
            s.p.detach();
            Operator host(s.c);
            QCOMPARE(host.host.load(chain), rs::ChainRefusal::history_unavailable);
            QCOMPARE(host.resume(chain, {}, "U1"), rs::ChainRefusal::not_offered);
        });
    }
    void K_ended_chain_with_unrecorded_group() {
        row([] {
            Server s;
            (void)s.enter();
            (void)s.deliver(1, 2);
            s.p.detach();
            credits(s.c, 2);
            s.c.work([](auto &db) {
                for (const auto &unit : db.execute({"SELECT root_ref,operation_scope,operation_ref "
                                                    "FROM subathon_rule_chain_units",
                                                    {}}))
                    rules_007::seed::group(
                        db, {"group of " + unit[0].toByteArray().toStdString(), "target", 0},
                        unit[1].toByteArray(), unit[2].toByteArray());
            });
            const std::vector<std::string> both{"rule-intake:1", "rule-intake:2"};
            QCOMPARE(uncertified(s.c), both);
            Operator host(s.c);
            const rs::chain::ChainKey ended{"I", both[0]};
            QCOMPARE(host.host.end_chains({&ended, 1}, {"g1", "A"}), rs::ChainRefusal::none);
            QCOMPARE(uncertified(s.c), std::vector{both[1]});
        });
    }
};
QTEST_GUILESS_MAIN(RecoveryTests)
#include "recovery_tests.moc"
