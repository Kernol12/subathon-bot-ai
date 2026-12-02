// SPDX-License-Identifier: GPL-3.0-or-later
// API-038 (#1029). Disclosure reads map a THROWN unknown-permission failure to
// unknown permission, as the execution check does, while inability still rolls
// back. Oracles: reference-authority-v1-corrections.md Correction 2 (158.7,
// 996.6, 996.7, 996.10), reference-authority-v1 l.137-138 (every hold member is
// read; any refusal discloses none) and application-service-api-v1 l.229, l.314,
// l.640 (disclose_denied without record; active_hold without details).
// Rows X1-X6, R1-R2, I1-I3, H1, H2 and E1 of the PR #1033 examples table.
// Never the current implementation.
#include "support/reference_application_adapter_fixture.hpp"
using namespace reference_adapter_fixture;
namespace {
enum class Read { application, holds };
struct Scripted;
using Step = std::function<ReferenceAuthorityResolution(
    Scripted &, const ApplicationReferenceReadView &, const ReferenceAuthorityRequest &)>;

// The authority source port. Call n runs steps[n]; a missing or empty step
// delegates to the actual source over the same read view. `holds` records each
// request's historical hold reference, in call order.
struct Scripted final : ReferenceAuthoritySource {
    SqliteReferenceAuthoritySource actual;
    std::vector<Step> steps;
    std::vector<std::optional<std::string>> holds;
    unsigned calls = 0;
    ReferenceAuthorityResolution resolve(const ApplicationReferenceReadView &v,
                                         const ReferenceAuthorityRequest &r) override {
        holds.push_back(r.historical_hold);
        const auto n = calls++;
        if (n < steps.size() && steps[n])
            return steps[n](*this, v, r);
        return actual.resolve(v, r);
    }
};
// Resolve origin: the source itself throws.
template <class E> Step throws(E failure) {
    return [failure](auto &, const auto &, const auto &) -> ReferenceAuthorityResolution {
        throw failure;
    };
}
// A returned source refusal (Correction 1 rows).
Step returns(ReferenceAuthorityFailure f) {
    return [f](auto &, const auto &, const auto &) { return ReferenceAuthorityResolution{f}; };
}
// Consume origin: the actual source succeeds, and the consumer's own subject
// kernel then meets an unknown policy, which raises facts_unavailable inside
// consume (as row E4 of API-037 uses it for execution).
Step consume_unknown() {
    return [](Scripted &s, const auto &v, const auto &r) {
        auto result = s.actual.resolve(v, r);
        auto *f = std::get_if<ReferenceAuthorityFacts>(&result.value);
        require(f != nullptr, "SETUP: the actual source resolves current facts");
        f->permission_input.policy = {};
        return result;
    };
}

// The service's access port: the real execution check over its own source, and
// the real disclosure adapters over the scripted source. `decision` keeps the
// execution adapter's decision; the witness keeps the exception that left the
// disclosure adapter.
struct Access final : ExecutionAccess {
    ReferenceApplicationAdapters &checker;
    ReferenceApplicationAdapters &reader;
    Witness witness;
    std::optional<AccessDecision> decision;
    unsigned disclosures = 0;
    Access(ReferenceApplicationAdapters &c, ReferenceApplicationAdapters &r)
        : checker(c), reader(r) {}
    AccessDecision check(const ApplicationReferenceReadView &v,
                         const OriginalApplicationCommand &c) override {
        decision = checker.check(v, c);
        return *decision;
    }
    bool disclose_application(const ApplicationReferenceReadView &v,
                              const OriginalApplicationCommand &c,
                              const RecordedApplicationBundle &r) override {
        ++disclosures;
        return witness.call([&] { return reader.disclose_application(v, c, r); });
    }
    bool disclose_holds(const ApplicationReferenceReadView &v, const OriginalApplicationCommand &c,
                        const ApplicationHoldActiveSet &h) override {
        ++disclosures;
        return witness.call([&] { return reader.disclose_holds(v, c, h); });
    }
};
struct Attempt {
    ApplicationServiceCompletion completion;
    unsigned disclosures = 0;
    unsigned reader_calls = 0;
    std::exception_ptr escaped;
    qsizetype operations = 0;
    std::vector<std::optional<std::string>> reader_holds;
    std::optional<AccessDecision> decision;
};
// A second current hold of the same subject and historical command, independent
// of the fixture's "hold" (its own hold, mutation and version refs).
void seed_second_hold(Database &db) {
    db.work([&](const auto &s) {
        ApplicationHoldDetection h;
        h.cause.hold_ref = "hold2";
        h.cause.source = {{ContributionId{0}}, {7}, "V", std::nullopt, "V", "C", "X"};
        h.cause.command = {{"history", "app"}, historical_command()};
        h.cause.first_observation.persisted_state_token = "S0";
        h.cause.first_observation.annotation = {"opaque.annotation", QByteArray("", 0)};
        h.cause.plan_evidence.plan = ApplicationPlanKey{"P", 1};
        h.cause.plan_evidence.occurrences = {{1, "a", "b", "R", "T", RequestedUnit::milliseconds,
                                              Exact{600000}, 600000, "reference.integer-ms.v1"}};
        h.cause.kind = ApplicationHoldCauseKind::unresolved_policy;
        h.cause.missing_policy_reason = "independent.fixture.hold";
        h.request = {"detection2",
                     std::nullopt,
                     "version2",
                     h.cause.first_observation,
                     {"opaque.audit", QByteArray("", 0)}};
        require(SqliteApplicationHoldStore(s).record_detection(h).disposition ==
                    SqliteHoldMutationDisposition::recorded,
                "SETUP: a second independent current hold");
    });
}
// One real service attempt over the seeded historical record (application) or
// current holds (holds: one hold, or two with second_hold). `reader` scripts the
// disclosure source; `checker` scripts the execution-check source (E1 only).
Attempt attempt(Read read, std::vector<Step> reader, bool second_hold = false,
                std::vector<Step> checker = {}) {
    Database db;
    seed_history(db, read == Read::holds);
    if (second_hold)
        seed_second_hold(db);
    ReferenceConfigurationArchive config(versions());
    Scripted check_source;
    check_source.steps = std::move(checker);
    Scripted read_source;
    read_source.steps = std::move(reader);
    Sampler sampler;
    Entropy entropy;
    ReferenceApplicationAdapters check_adapters(config, check_source, sampler, entropy, {});
    ReferenceApplicationAdapters read_adapters(config, read_source, sampler, entropy, {});
    Access access(check_adapters, read_adapters);
    Ports ports(check_adapters);
    ApplicationServicePorts p{access, ports, ports, ports, ports};
    OriginalApplicationService service(db.writer, p);
    std::optional<ApplicationServiceCompletion> result;
    require(service.enqueue(command(), [&](auto v) { result = std::move(v); }).error ==
                StorageError::none,
            "Service admits the command");
    require(QTest::qWaitFor([&] { return result.has_value(); }, 10000), "Service completes");
    Attempt out{*result, access.disclosures, read_source.calls, access.witness.error,
                0,       read_source.holds,  access.decision};
    db.work([&](const auto &s) {
        out.operations =
            s.execute({"SELECT count(*) FROM subathon_app_operations", {}})[0][0].toLongLong();
    });
    return out;
}
qsizetype seeded(Read read) { return read == Read::application ? 1 : 0; }
// Unknown permission (and returned refusals): a committed normal response that
// discloses nothing, with no exception leaving the disclosure adapter.
void requireUndisclosed(const Attempt &a, Read read) {
    require(a.disclosures == 1, "The service reached the disclosure read");
    require(!a.escaped, "Unknown permission is a disclosure answer, not an escaping failure");
    const auto &c = a.completion;
    require(c.transaction == TransactionOutcome::committed && c.work_error == WorkError::none &&
                c.response,
            "Unknown permission commits a normal response, never a rollback (503)");
    if (read == Read::application)
        require(c.response->disposition == ApplicationServiceDisposition::disclose_denied,
                "Application read answers disclose_denied");
    else
        require(c.response->disposition == ApplicationServiceDisposition::active_hold &&
                    !std::get<ApplicationActiveHoldPayload>(c.response->payload).holds,
                "Hold read answers active_hold without details");
    require(a.operations == seeded(read), "No operation record from the attempt");
}
// The exact failure that left the disclosure adapter, as "kind:code".
QString escaped(const Attempt &a) {
    if (!a.escaped)
        return {};
    try {
        std::rethrow_exception(a.escaped);
    } catch (const ReferenceAuthorityInputFailure &e) {
        switch (e.code()) {
        case ReferenceAuthorityFailure::resource_limit:
            return "authority-input:resource_limit";
        case ReferenceAuthorityFailure::denied:
            return "authority-input:denied";
        default:
            return "authority-input:other";
        }
    } catch (const ReferenceExecutionFailure &e) {
        return e.code() == ReferenceAuthorityFailure::resource_limit ? "execution:resource_limit"
                                                                     : "execution:other";
    } catch (const EffectivePermissionFailure &e) {
        switch (e.code()) {
        case EffectivePermissionError::input_limit:
            return "permission:input_limit";
        case EffectivePermissionError::result_limit:
            return "permission:result_limit";
        case EffectivePermissionError::allocation_failure:
            return "permission:allocation_failure";
        case EffectivePermissionError::facts_unavailable:
            return "permission:facts_unavailable";
        default:
            return "permission:other";
        }
    } catch (...) {
    }
    return "other";
}
// Inability: the original failure leaves the adapter unchanged, and the service
// rolls back with no response (503), so nothing is disclosed or recorded.
void requireRolledBack(const Attempt &a, Read read, const QString &failure) {
    require(a.disclosures == 1, "The service reached the disclosure read");
    require(escaped(a) == failure, "The original inability escapes unchanged");
    require(a.completion.transaction == TransactionOutcome::rolled_back &&
                a.completion.work_error == WorkError::work_exception && !a.completion.response,
            "Inability rolls back with no response, never a disclosure answer");
    require(a.operations == seeded(read), "No operation record from the attempt");
}
using P = EffectivePermissionError;
using F = ReferenceAuthorityFailure;
} // namespace
Q_DECLARE_METATYPE(Read)

class ApplicationAccessDisclosureUnknownTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qt_test_support::fail_on_sql_warnings(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // X1-X6 (Correction 2). X1/X2 once per facts_unavailable origin.
    void thrownUnknownPermissionDisclosesNothing_data() {
        QTest::addColumn<Read>("read");
        QTest::addColumn<int>("form");
        for (const auto read : {Read::application, Read::holds}) {
            const char *path = read == Read::application ? "application" : "holds";
            const char *x[] = {read == Read::application ? "X1" : "X2",
                               read == Read::application ? "X3" : "X4",
                               read == Read::application ? "X5" : "X6"};
            QTest::newRow(
                qPrintable(QString("%1 %2 facts_unavailable from resolve").arg(x[0], path)))
                << read << 0;
            QTest::newRow(
                qPrintable(QString("%1 %2 facts_unavailable from consume").arg(x[0], path)))
                << read << 1;
            QTest::newRow(qPrintable(QString("%1 %2 thrown missing").arg(x[1], path))) << read << 2;
            QTest::newRow(qPrintable(QString("%1 %2 thrown unavailable").arg(x[2], path)))
                << read << 3;
        }
    }
    void thrownUnknownPermissionDisclosesNothing() {
        QFETCH(Read, read);
        QFETCH(int, form);
        scenario([&] {
            const Step steps[] = {throws(EffectivePermissionFailure(P::facts_unavailable)),
                                  consume_unknown(),
                                  throws(ReferenceAuthorityInputFailure(F::missing)),
                                  throws(ReferenceAuthorityInputFailure(F::unavailable))};
            const auto a = attempt(read, {steps[form]});
            require(a.reader_calls == 1, "The disclosure read consulted current authority once");
            requireUndisclosed(a, read);
        });
    }

    // R1-R2: returned refusals stay unchanged (controls).
    void returnedRefusalDisclosesNothing_data() {
        QTest::addColumn<Read>("read");
        QTest::addColumn<int>("failure");
        QTest::newRow("R1 application returned missing") << Read::application << int(F::missing);
        QTest::newRow("R1 holds returned unavailable") << Read::holds << int(F::unavailable);
        QTest::newRow("R2 application returned denied") << Read::application << int(F::denied);
        QTest::newRow("R2 holds returned denied") << Read::holds << int(F::denied);
    }
    void returnedRefusalDisclosesNothing() {
        QFETCH(Read, read);
        QFETCH(int, failure);
        scenario([&] {
            const auto a = attempt(read, {returns(static_cast<F>(failure))});
            requireUndisclosed(a, read);
        });
    }

    // I1-I3: inability escapes unchanged and rolls back (controls, 996.6).
    void disclosureInabilityRollsBack_data() {
        QTest::addColumn<Read>("read");
        QTest::addColumn<int>("form");
        QTest::addColumn<QString>("failure");
        for (const auto read : {Read::application, Read::holds}) {
            const char *path = read == Read::application ? "application" : "holds";
            QTest::newRow(qPrintable(QString("I1 %1 thrown resource_limit").arg(path)))
                << read << 0 << QString("authority-input:resource_limit");
            QTest::newRow(qPrintable(QString("I2 %1 permission input_limit").arg(path)))
                << read << 1 << QString("permission:input_limit");
            QTest::newRow(qPrintable(QString("I2 %1 permission result_limit").arg(path)))
                << read << 2 << QString("permission:result_limit");
            QTest::newRow(qPrintable(QString("I2 %1 permission allocation_failure").arg(path)))
                << read << 3 << QString("permission:allocation_failure");
            QTest::newRow(qPrintable(QString("I3 %1 returned resource_limit").arg(path)))
                << read << 4 << QString("execution:resource_limit");
        }
    }
    void disclosureInabilityRollsBack() {
        QFETCH(Read, read);
        QFETCH(int, form);
        QFETCH(QString, failure);
        scenario([&] {
            const Step steps[] = {throws(ReferenceAuthorityInputFailure(F::resource_limit)),
                                  throws(EffectivePermissionFailure(P::input_limit)),
                                  throws(EffectivePermissionFailure(P::result_limit)),
                                  throws(EffectivePermissionFailure(P::allocation_failure)),
                                  returns(F::resource_limit)};
            requireRolledBack(attempt(read, {steps[form]}), read, failure);
        });
    }

#ifdef SUBATHON_API_039_PARITY
    // T1/T2 (API-039, #1034; revised baseline under 1034.1.1). reference-authority-v1
    // Correction 3 replaces Correction 2's "Other thrown codes are unchanged": a
    // thrown denied maps as execution does, to Denied, so the read answers false and
    // the unit commits. The authority source was consulted once.
    void thrownDeniedMapsAsExecution_data() {
        QTest::addColumn<Read>("read");
        QTest::newRow("T1 application thrown denied") << Read::application;
        QTest::newRow("T2 holds thrown denied") << Read::holds;
    }
    void thrownDeniedMapsAsExecution() {
        QFETCH(Read, read);
        scenario([&] {
            const auto a = attempt(read, {throws(ReferenceAuthorityInputFailure(F::denied))});
            require(a.reader_calls == 1, "The disclosure read consulted current authority once");
            requireUndisclosed(a, read);
        });
    }
#else
    // T038I-1 controls. Correction 2 maps only missing/unavailable/facts_unavailable;
    // "Other thrown codes are unchanged", so a thrown denied still escapes as
    // itself and rolls back. #1034 (API-039, O3) may revise this later.
    void otherThrownCodeStaysUnchanged_data() {
        QTest::addColumn<Read>("read");
        QTest::newRow("Other application thrown denied") << Read::application;
        QTest::newRow("Other holds thrown denied") << Read::holds;
    }
    void otherThrownCodeStaysUnchanged() {
        QFETCH(Read, read);
        scenario([&] {
            requireRolledBack(attempt(read, {throws(ReferenceAuthorityInputFailure(F::denied))}),
                              read, "authority-input:denied");
        });
    }
#endif

    // H1: the first member is unknown (thrown facts_unavailable), the second is
    // allowed. Every member is still read and no member's details are disclosed.
    void unknownMemberWithholdsWholeHoldSet() {
        scenario([] {
            const auto a = attempt(
                Read::holds, {throws(EffectivePermissionFailure(P::facts_unavailable)), {}}, true);
            // Active holds are read in hold_ref order; each member exactly once.
            const std::vector<std::optional<std::string>> members{"hold", "hold2"};
            require(a.reader_calls == 2 && a.reader_holds == members,
                    "Every current hold member is read: hold, then hold2");
            requireUndisclosed(a, Read::holds);
        });
    }

    // H2 (V038C-1): the first member is unknown, the second member's source throws
    // resource_limit. Asserted at the adapter: (a) the second member was read,
    // (b) the escaping failure is the SECOND member's resource_limit, and (c) the
    // service rolls back with no response.
    void laterMemberInabilityStillRollsBack() {
        scenario([] {
            const auto a = attempt(Read::holds,
                                   {throws(EffectivePermissionFailure(P::facts_unavailable)),
                                    throws(ReferenceAuthorityInputFailure(F::resource_limit))},
                                   true);
            const std::vector<std::optional<std::string>> members{"hold", "hold2"};
            require(a.reader_calls == 2 && a.reader_holds == members,
                    "(a) The second hold member (hold2) was read, after hold");
            require(escaped(a) == "authority-input:resource_limit",
                    "(b) The escaping failure is the second member's resource_limit");
            require(a.completion.transaction == TransactionOutcome::rolled_back &&
                        a.completion.work_error == WorkError::work_exception &&
                        !a.completion.response,
                    "(c) The service rolls back with no response");
            require(a.operations == 0, "No operation record from the attempt");
        });
    }

    // E1 (parity control): the execution check maps the same thrown form to
    // Unknown, which the service answers as denied without any disclosure read.
    void executionThrownUnknownIsDenied() {
        scenario([] {
            const auto a = attempt(Read::application, {}, false,
                                   {throws(EffectivePermissionFailure(P::facts_unavailable))});
            require(a.decision && std::holds_alternative<ApplicationAccessUnknown>(*a.decision),
                    "The execution adapter decides Unknown, not Denied");
            require(a.disclosures == 0 && a.reader_calls == 0, "No disclosure after the check");
            const auto &c = a.completion;
            require(c.transaction == TransactionOutcome::committed &&
                        c.work_error == WorkError::none && c.response &&
                        c.response->disposition == ApplicationServiceDisposition::denied,
                    "Unknown execution permission answers denied");
            require(a.operations == 1, "Only the seeded record exists");
        });
    }
};
QTEST_GUILESS_MAIN(ApplicationAccessDisclosureUnknownTests)
#include "application_access_disclosure_unknown_tests.moc"
