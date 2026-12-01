// SPDX-License-Identifier: GPL-3.0-or-later
// API-037 (#996), advisor 996.6. Disclosure reads follow reference-authority-v1
// Correction 1: inability during a disclosure read rolls the attempt back with
// no disclosure and no record (503), while a real read denial still answers
// disclose_denied, or active_hold without details for holds
// (application-service-api-v1 l.229, l.314, l.640). Never the current code.
#include "support/reference_application_adapter_fixture.hpp"
using namespace reference_adapter_fixture;
namespace {
enum class Read { application, holds };
enum class Reader { resource_limit, revoked };

// The real adapters perform the execution check over the actual source. A second
// real adapter set, over its own actual source, performs the disclosure read.
struct Access final : ExecutionAccess {
    ReferenceApplicationAdapters &checker;
    ReferenceApplicationAdapters &reader;
    Witness witness;
    unsigned disclosures = 0;
    Access(ReferenceApplicationAdapters &c, ReferenceApplicationAdapters &r)
        : checker(c), reader(r) {}
    AccessDecision check(const ApplicationReferenceReadView &v,
                         const OriginalApplicationCommand &c) override {
        return checker.check(v, c);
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
    std::exception_ptr escaped;
    qsizetype operations = 0;
};
// One real service attempt for the seeded historical record or hold.
// resource_limit: the reader's actual source reaches its own permission result
// bound and reports a resource refusal. revoked: the execution account loses the
// read operation in the current graph (an actual denial).
Attempt attempt(Read read, Reader reader_state) {
    Database db;
    seed_history(db, read == Read::holds);
    if (reader_state == Reader::revoked) {
        const auto *operation =
            read == Read::holds ? "reference.hold-read.v1" : "reference.application-read.v1";
        auto g = graph(false);
        for (auto &a : g.accounts)
            if (a.account == "E")
                std::erase_if(a.individual_entries,
                              [&](const auto &e) { return e.operation == operation; });
        db.replace_graph(0, g);
    }
    ReferenceConfigurationArchive config(versions());
    SqliteReferenceAuthoritySource authority;
    ReferenceAuthorityLimits tight;
    tight.permissions.result_items = 1;
    SqliteReferenceAuthoritySource reader_source(
        reader_state == Reader::resource_limit ? tight : ReferenceAuthorityLimits{});
    Sampler sampler;
    Entropy entropy;
    ReferenceApplicationAdapters checker(config, authority, sampler, entropy, {});
    ReferenceApplicationAdapters reader(config, reader_source, sampler, entropy, {});
    Access access(checker, reader);
    Ports ports(checker);
    ApplicationServicePorts p{access, ports, ports, ports, ports};
    OriginalApplicationService service(db.writer, p);
    std::optional<ApplicationServiceCompletion> result;
    require(service.enqueue(command(), [&](auto v) { result = std::move(v); }).error ==
                StorageError::none,
            "Service admits the command");
    require(QTest::qWaitFor([&] { return result.has_value(); }, 10000), "Service completes");
    Attempt out{*result, access.disclosures, access.witness.error, 0};
    db.work([&](const auto &s) {
        out.operations =
            s.execute({"SELECT count(*) FROM subathon_app_operations", {}})[0][0].toLongLong();
    });
    return out;
}
} // namespace
Q_DECLARE_METATYPE(Read)

class ApplicationAccessDisclosureTests final : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { qt_test_support::fail_on_sql_warnings(); }
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // Examples rows E13 (disclose_application) and E14 (disclose_holds).
    void disclosureInabilityRollsBackAndDenialStaysDenied_data() {
        QTest::addColumn<Read>("read");
        QTest::newRow("E13 disclose_application") << Read::application;
        QTest::newRow("E14 disclose_holds") << Read::holds;
    }
    void disclosureInabilityRollsBackAndDenialStaysDenied() {
        QFETCH(Read, read);
        scenario([&] {
            const qsizetype seeded = read == Read::application ? 1 : 0;
            // Real denial: still the contract's denial disposition.
            const auto denied = attempt(read, Reader::revoked);
            require(denied.disclosures == 1 && !denied.escaped, "Denial is a disclosure answer");
            const auto &c = denied.completion;
            require(c.transaction == TransactionOutcome::committed &&
                        c.work_error == WorkError::none && c.response,
                    "Denial commits a normal response");
            if (read == Read::application)
                require(c.response->disposition == ApplicationServiceDisposition::disclose_denied,
                        "Application read denial answers disclose_denied");
            else
                require(c.response->disposition == ApplicationServiceDisposition::active_hold &&
                            !std::get<ApplicationActiveHoldPayload>(c.response->payload).holds,
                        "Hold read denial answers active_hold without details");
            require(denied.operations == seeded, "No operation record from the denial");
            // Inability: rolled back, no response, so nothing is disclosed.
            const auto unable = attempt(read, Reader::resource_limit);
            bool resource = false;
            try {
                if (unable.escaped)
                    std::rethrow_exception(unable.escaped);
            } catch (const ReferenceExecutionFailure &e) {
                resource = e.code() == ReferenceAuthorityFailure::resource_limit;
            } catch (...) {
            }
            require(unable.disclosures == 1, "The service reached the disclosure read");
            require(resource && unable.completion.transaction == TransactionOutcome::rolled_back &&
                        unable.completion.work_error == WorkError::work_exception &&
                        !unable.completion.response,
                    "Disclosure inability rolls back with no disclosure, never a denial");
            require(unable.operations == seeded, "No operation record from the attempt");
        });
    }
};
QTEST_GUILESS_MAIN(ApplicationAccessDisclosureTests)
#include "application_access_disclosure_tests.moc"
