// SPDX-License-Identifier: GPL-3.0-or-later
#include "credit_fixture.hpp"

using namespace api009a4;
class RefundTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void C16_quarter_refund_replay() {
        row([] {
            Credit c(fileFor(3600000));
            c.enter();
            Payment payment(c, false);
            require(c.follows(3600000) && c.file.milestones.targets.empty(),
                    "one zero score, no targets");
            QVERIFY(payment.original());
            QVERIFY(c.follows(3900000, 40000000));
            const auto before = c.head();
            const auto cmd = payment.command();
            // 5.00 / 20.0000 = 1/4. Both fractions are exact whole units.
            const auto proposal =
                fin::quote(0, 50, 200, false, fin::time(0, {}, {75000, 0}, 75000, -75000, 0),
                           {fin::link(fin::CK::score, 2, 2, 0, 0, 10000000, fin::fraction(1, 4),
                                      10000000, false)});
            auto record = fin::accepted(payment.refund(cmd, proposal));
            auto exact = [&](const FinancialRefundRecord &r) {
                const auto &e = r.entitlement;
                const auto &a = r.application;
                auto m = sd::clock_head::decode_sas1(a.after.envelope.document);
                return r.payment_position == 1 && e.fraction == fin::fraction(1, 4) &&
                       e.accepted_money == 5 && e.time && e.time->main_request == -75000 &&
                       e.time->residual == 0 && r.timer &&
                       r.timer->actual == RefundTimerActual{75000, 0, 0, 0, 0} && !r.hold &&
                       e.components.size() == 1 &&
                       e.components.front().requested_increment == -10000000 &&
                       e.components.front().rounding_residual == 0 && a.effects.size() == 2 &&
                       a.effects[0].requested_units == -75000 &&
                       a.effects[1].requested_units == -10000000 &&
                       a.after.token == c.head().token && m && m->basis == before.token &&
                       c.follows(3825000, 30000000);
            };
            QVERIFY(exact(record));
            auto saved = c.r.image();
            auto replay =
                fin::accepted(payment.refund(cmd, proposal), FinancialDisposition::existing);
            QVERIFY(exact(replay) &&
                    replay.application.after.token == record.application.after.token);
            QVERIFY(saved == c.r.image() && payment.observations == 1 &&
                    !c.r.count("subathon_app_jobs"));
        });
    }
    // #1771, specification v0.45 section 8: a refund keeps what was reached.
    void MR04_refund_keeps_milestone() {
        row([] {
            auto file = fileFor(3600000, false, "10000000", true);
            file = edit(edit(file, "\"1000\"", "\"45\""), "\"2000\"", "\"60\"");
            const Targets targets{45 * point, 60 * point};
            Credit c(file);
            c.enter();
            Payment payment(c, false); // Receipt 1. The refund is receipt 3.
            QVERIFY(payment.original() && c.follows(3900000, 40 * point));
            Cheer lane(c, true);
            lane.ready();
            QVERIFY(c.turn(Outcome::committed) && c.follows(3900000, 50 * point));
            const std::vector<Reached> first{{2, 50 * point, 1}};
            reached(c, targets, first);
            QCOMPARE(figures(c), (std::vector<qint64>{1, 0, 10 * point, 5 * point, 15 * point}));

            const auto cmd = payment.command();
            const auto proposal =
                fin::quote(0, 50, 200, false, fin::time(0, {}, {75000, 0}, 75000, -75000, 0),
                           {fin::link(fin::CK::score, 2, 2, 0, 0, 10000000, fin::fraction(1, 4),
                                      10000000, false)});
            const auto record = fin::accepted(payment.refund(cmd, proposal));
            QVERIFY(!record.hold && c.follows(3825000, 40 * point));
            const std::vector<qint64> deficit{1, 5 * point, 20 * point, 0, 15 * point};
            reached(c, targets, first);
            QCOMPARE(figures(c), deficit);
            c.work([](auto &s) {
                require(SqliteMilestoneGroupStore(s).pending().empty(), "no pending action");
            });
            QVERIFY(!c.r.count("subathon_milestone_refund_decisions"));

            const auto image = c.r.image();
            (void)fin::accepted(payment.refund(cmd, proposal), FinancialDisposition::existing);
            QVERIFY(c.r.image() == image);
            QCOMPARE(figures(c), deficit);

            lane.ready(2);
            QVERIFY(c.turn(Outcome::committed) && c.follows(3825000, 50 * point));
            reached(c, targets, first);
            QCOMPARE(figures(c), (std::vector<qint64>{1, 0, 10 * point, 5 * point, 15 * point}));
        });
    }
    // #1793: a refund keeps the time as well.
    void J6_refund_keeps_time() {
        row([] {
            auto file = fileFor(3600000, false, "10000000", true);
            Credit c(edit(edit(file, "\"1000\"", "\"45\""), "\"2000\"", "\"60\""));
            c.enter();
            Payment payment(c, false);
            QVERIFY(payment.original());
            Cheer lane(c, true);
            lane.ready();
            c.r.now = {0, 1000};
            QVERIFY(c.turn(Outcome::committed) && c.follows(3900000, 50 * point));
            const auto proposal =
                fin::quote(0, 50, 200, false, fin::time(0, {}, {75000, 0}, 75000, -75000, 0),
                           {fin::link(fin::CK::score, 2, 2, 0, 0, 10000000, fin::fraction(1, 4),
                                      10000000, false)});
            c.r.now = {0, 1500};
            (void)fin::accepted(payment.refund(payment.command(), proposal));
            QVERIFY(c.follows(3825000, 40 * point));
            shows(c, {{45 * point, 60 * point},
                      40 * point,
                      {1, 5 * point, 20 * point, 0, 15 * point},
                      {1000}});
        });
    }
};
QTEST_GUILESS_MAIN(RefundTests)
#include "refund_tests.moc"
