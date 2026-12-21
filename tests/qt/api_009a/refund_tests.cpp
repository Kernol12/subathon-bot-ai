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
};
QTEST_GUILESS_MAIN(RefundTests)
#include "refund_tests.moc"
