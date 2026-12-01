// SPDX-License-Identifier: GPL-3.0-or-later
// API-037 (#996). The reference access check and the original application
// service keep inability apart from denial and from unknown permission, so that
// the HTTP mapping can answer 503/unavailable versus 403/not_authorized.
// Oracles: http-api-v1 §4.1 l.136 and l.138 (decision 158.7), reference-http-v1
// phase 6 l.284-289 and reference-authority-v1 Correction 1 (996.2, 996.3);
// never the current implementation.
#include "support/reference_rule_fixture.hpp"
#include "support/sqlite_test_support.hpp"
using namespace reference_rule_fixture;
namespace {
using Error = EffectivePermissionError;
// One examples-table row each. The literal expectation sits in _data().
enum class Row {
    permission_input_limit,
    permission_result_limit,
    permission_allocation_failure,
    facts_unavailable,
    plain_denial,
    source_resource_limit,
    reference_result_limit,
    reference_input_limit,
    service_collection_limit,
    service_owned_byte_limit,
    service_result_limit,
    source_input_resource_limit
};
constexpr Row inability_rows[] = {
    Row::permission_input_limit,        Row::permission_result_limit,
    Row::permission_allocation_failure, Row::source_resource_limit,
    Row::reference_result_limit,        Row::reference_input_limit,
    Row::service_collection_limit,      Row::service_owned_byte_limit,
    Row::service_result_limit,          Row::source_input_resource_limit};

// Makes one attempt end the way the row names.
// Real code paths where this composition reaches them:
// - permission result_limit: the consumer's kernel result bound (the source keeps
//   default limits and succeeds);
// - facts_unavailable and denial: the consumer's kernel on an unknown or narrowed
//   subject policy;
// - source resource_limit: the actual source's own kernel result bound, which the
//   source reports as a resource refusal;
// - reference result_limit: the consumer's whole-input preflight, which shadows
//   every kernel input bound;
// - source input resource_limit: the actual source's own request preflight, which
//   throws ReferenceAuthorityInputFailure(resource_limit) for its tighter input bound.
// The rest are raised from the authority source port: no allocator hook exists
// in this process, and the service encodes the command with the same limits
// before the check, so these failures cannot otherwise reach the check.
void provoke(Ports &p, Row row) {
    const auto inject = [&](auto failure) {
        p.source.corrupt_facts = [failure](auto &) { throw failure; };
    };
    switch (row) {
    case Row::permission_input_limit:
        return inject(EffectivePermissionFailure(Error::input_limit));
    case Row::permission_result_limit:
        p.authority_limits.permissions.result_items = 1;
        return;
    case Row::permission_allocation_failure:
        return inject(EffectivePermissionFailure(Error::allocation_failure));
    case Row::facts_unavailable:
        p.source.corrupt_facts = [](auto &f) { f.permission_input.policy = {}; };
        return;
    case Row::plain_denial:
        p.source.corrupt_facts = [](auto &f) {
            f.permission_input.policy.entries[0].quantities[0].upper =
                PermissionRational{"120000", "1"};
        };
        return;
    case Row::source_resource_limit: {
        ReferenceAuthorityLimits limits;
        limits.permissions.result_items = 1;
        p.source.actual = SqliteReferenceAuthoritySource(limits);
        return;
    }
    case Row::reference_result_limit:
        p.authority_limits.permissions.input_items = 40;
        return;
    case Row::reference_input_limit:
        return inject(ReferenceInputFailure(ReferenceInputError::input_limit));
    case Row::service_collection_limit:
        return inject(
            ApplicationServiceInputFailure(ApplicationServiceInputError::collection_limit));
    case Row::service_owned_byte_limit:
        return inject(
            ApplicationServiceInputFailure(ApplicationServiceInputError::owned_byte_limit));
    case Row::service_result_limit:
        return inject(ApplicationServiceInputFailure(ApplicationServiceInputError::result_limit));
    case Row::source_input_resource_limit: {
        ReferenceAuthorityLimits limits;
        limits.input_bytes = 64;
        p.source.actual = SqliteReferenceAuthoritySource(limits);
        return;
    }
    }
}
// The typed failure that left the access check, as "kind:code"; empty if none.
QString escaped(const Ports &p) {
    if (!p.witness)
        return {};
    try {
        std::rethrow_exception(p.witness);
    } catch (const EffectivePermissionFailure &e) {
        switch (e.code()) {
        case Error::input_limit:
            return "permission:input_limit";
        case Error::result_limit:
            return "permission:result_limit";
        case Error::allocation_failure:
            return "permission:allocation_failure";
        default:
            return "permission:other";
        }
    } catch (const ReferenceExecutionFailure &e) {
        return e.code() == ReferenceAuthorityFailure::resource_limit ? "execution:resource_limit"
                                                                     : "execution:other";
    } catch (const ReferenceAuthorityInputFailure &e) {
        return e.code() == ReferenceAuthorityFailure::resource_limit
                   ? "authority-input:resource_limit"
                   : "authority-input:other";
    } catch (const ReferenceInputFailure &e) {
        switch (e.code()) {
        case ReferenceInputError::input_limit:
            return "reference-input:input_limit";
        case ReferenceInputError::result_limit:
            return "reference-input:result_limit";
        default:
            return "reference-input:other";
        }
    } catch (const ApplicationServiceInputFailure &e) {
        switch (e.error()) {
        case ApplicationServiceInputError::collection_limit:
            return "service-input:collection_limit";
        case ApplicationServiceInputError::owned_byte_limit:
            return "service-input:owned_byte_limit";
        case ApplicationServiceInputError::result_limit:
            return "service-input:result_limit";
        default:
            return "service-input:other";
        }
    } catch (...) {
    }
    return "other";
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
Q_DECLARE_METATYPE(Row)

class ApplicationAccessInabilityTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qt_test_support::fail_on_sql_warnings(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // Examples rows E1-E5, E7-E12 and E15. `escape` names the inability failure for a
    // 503 row; an empty `escape` marks a 403 row.
    void permissionResultReachesItsContractDisposition_data() {
        QTest::addColumn<Row>("row");
        QTest::addColumn<QString>("escape");
        QTest::newRow("E1 input_limit")
            << Row::permission_input_limit << QString("permission:input_limit");
        QTest::newRow("E2 result_limit")
            << Row::permission_result_limit << QString("permission:result_limit");
        QTest::newRow("E3 allocation_failure")
            << Row::permission_allocation_failure << QString("permission:allocation_failure");
        QTest::newRow("E4 facts_unavailable") << Row::facts_unavailable << QString();
        QTest::newRow("E5 plain denial") << Row::plain_denial << QString();
        QTest::newRow("E7 source resource_limit")
            << Row::source_resource_limit << QString("execution:resource_limit");
        QTest::newRow("E8 reference result_limit")
            << Row::reference_result_limit << QString("reference-input:limit");
        QTest::newRow("E9 reference input_limit")
            << Row::reference_input_limit << QString("reference-input:input_limit");
        QTest::newRow("E10 service collection_limit")
            << Row::service_collection_limit << QString("service-input:collection_limit");
        QTest::newRow("E11 service owned_byte_limit")
            << Row::service_owned_byte_limit << QString("service-input:owned_byte_limit");
        QTest::newRow("E12 service result_limit")
            << Row::service_result_limit << QString("service-input:result_limit");
        QTest::newRow("E15 source input resource_limit")
            << Row::source_input_resource_limit << QString("authority-input:resource_limit");
    }
    void permissionResultReachesItsContractDisposition() {
        QFETCH(Row, row);
        QFETCH(QString, escape);
        scenario([&] {
            Store d;
            Ports p;
            p.full_accounting = true; // the service receives the actual decision
            provoke(p, row);
            const auto completion = p.attempt(d, command(), false);
            require(p.source.calls == 1, "The check consulted current authority once");
            if (!escape.isEmpty()) {
                // Reference seam: inability is neither Allowed, Denied nor Unknown
                // but leaves the check as its own typed failure.
                // E8 checks a class: Correction 1 pins no code per consumer bound.
                const auto actual = escaped(p);
                const bool code = escape == "reference-input:limit"
                                      ? actual == "reference-input:input_limit" ||
                                            actual == "reference-input:result_limit"
                                      : actual == escape;
                const bool check_seam = !p.decision && code;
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
                            (row == Row::plain_denial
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
            for (const auto row : inability_rows) {
                Store d;
                Ports p;
                p.full_accounting = true;
                provoke(p, row);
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
