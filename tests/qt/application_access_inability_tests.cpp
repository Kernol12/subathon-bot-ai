// SPDX-License-Identifier: GPL-3.0-or-later
// #996 tests stage. The reference access check and the original application
// service keep permission inability (input_limit, result_limit,
// allocation_failure) apart from denial and from facts_unavailable, so that the
// HTTP mapping can answer 503/unavailable versus 403/not_authorized.
// Oracles: http-api-v1 §4.1 rows l.136 and l.138 (decision 158.7) and
// reference-http-v1 phase 6 l.284-289; never the current implementation.
#include "support/reference_rule_fixture.hpp"
#include "support/sqlite_test_support.hpp"
using namespace reference_rule_fixture;
namespace {
using Error = EffectivePermissionError;
constexpr int plain_denial = -1;
// The contract disposition a row must reach. Literal per row in _data().
enum class Expected { unavailable_503, forbidden_403 };

// Makes the consumer's own permission evaluation end with `code`, or deny.
// Real kernel where the consumer can reach it: result_limit through the
// consumer's result bound (the source keeps default limits and succeeds),
// facts_unavailable through an unknown subject policy, and denial through a
// narrowed subject quantity. The consumer's whole-input preflight shadows every
// kernel input bound and no allocator hook exists in this process, so
// input_limit and allocation_failure are raised from the authority source port.
void provoke(Ports &p, int code) {
    if (code == plain_denial) {
        p.source.corrupt_facts = [](auto &f) {
            f.permission_input.policy.entries[0].quantities[0].upper =
                PermissionRational{"120000", "1"};
        };
    } else if (Error(code) == Error::result_limit) {
        p.authority_limits.permissions.result_items = 1;
    } else if (Error(code) == Error::facts_unavailable) {
        p.source.corrupt_facts = [](auto &f) { f.permission_input.policy = {}; };
    } else {
        p.source.corrupt_facts = [code](auto &) { throw EffectivePermissionFailure(Error(code)); };
    }
}
// The permission failure that left the access check, if any.
std::optional<Error> escaped(const Ports &p) {
    if (!p.witness)
        return std::nullopt;
    try {
        std::rethrow_exception(p.witness);
    } catch (const EffectivePermissionFailure &e) {
        return e.code();
    } catch (...) {
    }
    return std::nullopt;
}
void no_protected_continuation(const Ports &p, Store &d) {
    Observer o(d.path);
    require(p.policies == 0 && p.clocks == 0 && p.disclosures == 0 && p.actions == 0 &&
                p.references == 0,
            "No policy, clock, disclosure, action or reference after a nonallowed check");
    require(o.rows("SELECT * FROM subathon_app_operations").isEmpty() &&
                o.rows("SELECT * FROM subathon_app_effects").isEmpty(),
            "No operation claim or effect");
}
} // namespace
Q_DECLARE_METATYPE(Expected)

class ApplicationAccessInabilityTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qt_test_support::fail_on_sql_warnings(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // Examples rows E1-E5.
    void permissionResultReachesItsContractDisposition_data() {
        QTest::addColumn<int>("code");
        QTest::addColumn<Expected>("expected");
        QTest::newRow("E1 input_limit") << int(Error::input_limit) << Expected::unavailable_503;
        QTest::newRow("E2 result_limit") << int(Error::result_limit) << Expected::unavailable_503;
        QTest::newRow("E3 allocation_failure")
            << int(Error::allocation_failure) << Expected::unavailable_503;
        QTest::newRow("E4 facts_unavailable")
            << int(Error::facts_unavailable) << Expected::forbidden_403;
        QTest::newRow("E5 plain denial") << plain_denial << Expected::forbidden_403;
    }
    void permissionResultReachesItsContractDisposition() {
        QFETCH(int, code);
        QFETCH(Expected, expected);
        scenario([&] {
            Store d;
            Ports p;
            p.full_accounting = true; // the service receives the actual decision
            provoke(p, code);
            const auto completion = p.attempt(d, command(), false);
            require(p.source.calls == 1, "The check consulted current authority once");
            if (expected == Expected::unavailable_503) {
                // Reference seam: inability is neither Allowed, Denied nor Unknown
                // but leaves the check as its own permission failure.
                const bool check_seam = !p.decision && escaped(p) == std::optional{Error(code)};
                // Service seam: no normal response, known whole rollback (503).
                const bool service_seam =
                    completion.transaction == TransactionOutcome::rolled_back &&
                    completion.work_error == WorkError::work_exception && !completion.response;
                require(check_seam && service_seam,
                        std::string(check_seam ? ""
                                               : "Check seam: inability became an access "
                                                 "decision. ") +
                            (service_seam ? ""
                                          : "Service seam: inability was answered instead "
                                            "of rolled back."));
            } else {
                // Reference seam: denial is Denied; facts_unavailable stays Unknown.
                require(p.decision && !p.witness &&
                            (code == plain_denial
                                 ? std::holds_alternative<ApplicationAccessDenied>(*p.decision)
                                 : std::holds_alternative<ApplicationAccessUnknown>(*p.decision)),
                        "Denial and unknown permission remain access decisions");
                // Service seam: committed denied response (403).
                require(completion.transaction == TransactionOutcome::committed &&
                            completion.work_error == WorkError::none && completion.response &&
                            completion.response->disposition ==
                                ApplicationServiceDisposition::denied,
                        "Denial and unknown permission answer denied");
            }
            no_protected_continuation(p, d);
        });
    }

    // Examples row E6: out-of-scope guard. Whatever shape inability takes, it
    // never permits (http-api-v1 §4.1 "An unknown permission fact never permits").
    void inabilityNeverPermits() {
        scenario([] {
            for (const auto code :
                 {Error::input_limit, Error::result_limit, Error::allocation_failure}) {
                Store d;
                Ports p;
                p.full_accounting = true;
                provoke(p, int(code));
                const auto completion = p.attempt(d, command(), false);
                require(
                    !(p.decision && std::holds_alternative<ApplicationAccessAllowed>(*p.decision)),
                    "Inability is never an allowed decision");
                require(!(completion.response && completion.response->disposition ==
                                                     ApplicationServiceDisposition::applied),
                        "Inability never applies");
                no_protected_continuation(p, d);
            }
        });
    }
};
QTEST_GUILESS_MAIN(ApplicationAccessInabilityTests)
#include "application_access_inability_tests.moc"
