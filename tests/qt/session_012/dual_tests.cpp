// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) T1 row I11d (advisor 606.2 item 3): API-013's test-only simulated budget
// and #606's real producer on one host. The simulated budget comes first, so the real
// registration is the second one and refuses unavailable and changes nothing (606.1 Q5): a
// token with no observation is still admitted on the simulated 16000. This target alone also
// compiles the unchanged API-013 seam (tests/qt/api_013/stub.cpp) to reach it.
#include "auth_access.hpp"
#include "budget_fixture.hpp"
using namespace s012;

class Session012DualTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void I11d_simulated_then_real() {
        scenario([] {
            BudgetRig r;
            r.at(500);
            auth::testing::AuthAccess::register_simulated_budget(
                *r.auth_host, [] { return std::optional<std::uint64_t>(16000 * ms); });
            refused(r.auth_host->register_budget(pair), AuthFailure::unavailable,
                    "Real registration after the simulated budget refuses");
            r.start();
            (void)r.admit(1500, {.attach = Attach::none}); // the simulated budget stays
        });
    }
};
QTEST_GUILESS_MAIN(Session012DualTests)
#include "dual_tests.moc"
