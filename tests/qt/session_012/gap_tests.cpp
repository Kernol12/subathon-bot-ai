// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) T2 host rows for two T1 gaps (advisor 606.12 Q8), on T1's fake IO owner
// and budget fixture: HQ1, TB17 l.273 "D does not extend the 5000 ms stop drain"; HQ3, TB10
// l.266 "producer not read" for an ordinary route. Expected values come from TB §8 and the
// host lifecycle contract (drain 5000 ms, HL l.153), never from the host.
#include "budget_fixture.hpp"
using namespace s012;

class Session012GapTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // HQ1 (expected pass; mutant drain_extended_by_D): Q's admission at 1500 (D 16000) is
    // its control, HQ1c. A stop consumed at 6000 hands the transport 6000 + 5000 = 11000.
    void HQ1_drain_not_extended() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            const auto q = r.begin(r.peer(), 1500); // kept live; HQ1c asserts the admission
            (void)q;
            r.at(6000);
            r.instance->request_stop();
            r.wait([&] { return r.transport->first_deadline.has_value(); }, "Stop consumed");
            require(r.transport->first_deadline->nanoseconds == 11000 * ms,
                    "HQ1_drain_not_extended");
        });
    }
    void HQ1c_admitted_before_stop() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            (void)r.admit(1500);
        });
    }
    // HQ3 (expected pass; mutant ordinary_reads_budget): with the budget registered, an
    // ordinary submission from a peer that never had a first-read observation is admitted.
    void HQ3_ordinary_route() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            (void)success(r.submit(r.peer()), "HQ3_ordinary_route");
        });
    }
};
QTEST_GUILESS_MAIN(Session012GapTests)
#include "gap_tests.moc"
