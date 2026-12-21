// SPDX-License-Identifier: GPL-3.0-or-later
#include "../api_014/guarded_access.hpp"
#include "assembly_fixture.hpp"
#include "identity_store.hpp"
#include <subathon/server/session_clock.hpp>

using namespace assembly;
namespace {
namespace id = subathon::server::identity;
namespace ga = subathon::server::api_host::auth;
using ga::testing::GuardedAccess;
using Stage = ga::GuardedStage;
using Tx = TransactionOutcome;

// Delegate every stage, settlement and completion. The only simulated fact is
// the one F5 answer armed after selection commits and before the final body.
struct Issuance final : ga::GuardedStageDispatcher {
    id::SetupIssuer issuer;
    std::shared_ptr<id::SqlIdentityProducers> producers =
        std::make_shared<id::SqlIdentityProducers>();
    ga::AuthHost *auth = nullptr;
    std::optional<StoredInstallationFacts> fault;
    QStringList trace;
    bool bound = true, revoked = true, normal = true, wiped = true;
    std::optional<host::OwnedReply> execute(ga::EnrollmentExecution &e,
                                            ga::GuardedStageView view) override {
        bound &= producers->bound();
        auto result = issuer.execute(e, view);
        if (view.stage == Stage::select_issue)
            trace << "selection";
        else {
            // The real issuer returns this envelope only after P9 and P14 both staged.
            const auto bytes = std::as_bytes(std::span("code", 4));
            normal &= view.stage == Stage::commit_issue && issuer.holds_code() && result &&
                      std::ranges::equal(result->bytes, bytes);
            trace << "staged";
        }
        return result;
    }
    void settle(const ga::GuardedSettlementView &v) override {
        issuer.settle(v);
        normal &= v.envelope == ga::Envelope::normal;
        if (v.transaction == Tx::committed && v.error == WorkError::none)
            trace << "commit";
        else if (v.stage == Stage::commit_issue && v.transaction == Tx::rolled_back &&
                 v.error == WorkError::not_committed) {
            trace << "rollback";
            wiped &= !issuer.holds_code();
        } else
            normal = false;
    }
    void complete(ga::GuardedCompletion &c, const ga::GuardedResultView &v) override {
        if (v.stage == Stage::select_issue) {
            trace << "selected";
            if (fault) {
                GuardedAccess::inject_installation_read(*auth, *fault);
                fault.reset();
                trace << "armed";
            }
        } else
            trace << "publish";
        issuer.complete(c, v);
    }
};

struct ConsoleHost : AssemblyRig {
    PolicyOwner policy;
    std::unique_ptr<host::Host> service;
    std::unique_ptr<subathon::server::session_clock::HostClock> clock;
    std::shared_ptr<Issuance> stages = std::make_shared<Issuance>();
    std::unique_ptr<ga::AuthHost> authHost;
    std::unique_ptr<id::ConsoleAdapter> adapter;

    bool open() {
        program = std::make_unique<pg::Program>(sampler, entropy, scheduler);
        auto limits = host::Options{}.writer_limits;
        limits.pending_batches += 8;
        program->start(
            arguments(), limits,
            [this](const pg::Program::Bound &b, auto proceed) {
                auto d = deployment(false);
                d.host.installation = b.installation;
                auto transport = host::make_drogon_transport(d.listeners);
                auto owner = std::get_if<std::unique_ptr<host::Transport>>(&transport);
                if (!owner)
                    return proceed(false);
                service = std::make_unique<host::Host>(
                    std::move(d.host), std::move(*owner),
                    std::make_unique<DispatcherOwner>(std::make_shared<Dispatcher>()),
                    host::ProductionStore{b.writer, b.drain});
                clock = std::make_unique<subathon::server::session_clock::HostClock>(*service);
                ga::GuardedPorts guarded;
                guarded.dispatchers[ga::GuardedPurpose::issue_setup] = stages;
                guarded.producers[ga::GuardedPurpose::issue_setup] = stages->producers;
                authHost = std::make_unique<ga::AuthHost>(*service, *policy.policy,
                                                          ga::AuthPorts{{}, stages->producers},
                                                          std::move(guarded));
                stages->auth = authHost.get();
                GuardedAccess::observe_storage(*authHost, [this](const auto &call) {
                    if (call.operation == "read_installation") {
                        stages->revoked &=
                            !stages->producers->bound() && call.installation_ref == "I";
                        stages->trace << "F5";
                    }
                });
                adapter = std::make_unique<id::ConsoleAdapter>(
                    *authHost, stages->issuer,
                    id::ConsoleOptions{QDir(run).filePath(pg::console_socket_name), geteuid()});
                if (!adapter->listen() ||
                    !std::holds_alternative<host::StartAccepted>(service->start({})))
                    return proceed(false);
                // Defer clock entry until the production Host has checked the lent writer.
                auto *poll = new QTimer(adapter.get());
                QObject::connect(poll, &QTimer::timeout, adapter.get(), [this, proceed, poll] {
                    auto s = service->inspect();
                    if (!(s.state == host::State::serving && s.storage_active) &&
                        s.state != host::State::stopped && s.state != host::State::failed)
                        return;
                    poll->stop();
                    proceed(s.storage_active && s.state == host::State::serving);
                });
                poll->start(1);
            },
            [this](auto s) { startup = std::move(s); });
        return QTest::qWaitFor([&] { return startup.has_value(); }, 60000) && ready();
    }
    ~ConsoleHost() {
        if (!service || service->inspect().state == host::State::cold)
            return;
        adapter.reset();
        service->request_stop();
        if (!QTest::qWaitFor([&] { return service->inspect().state == host::State::stopped; },
                             30000))
            std::_Exit(90);
        stopped = true;
    }
};
} // namespace

class RollbackTests final : public QObject {
    Q_OBJECT
  private slots:
    void F07_simulated_fault_real_host_and_transaction() {
        ConsoleHost r;
        QVERIFY2(r.open(), "fault injection simulated, Host and transaction real");
        auto &s = *r.stages;
        const auto [rc, reply] = r.console();
        QVERIFY(rc == 0 && !r.code_of(reply).empty() && std::ranges::count(reply, '\n') == 2);
        QVERIFY(QTest::qWaitFor([&] { return !r.adapter->invocation_live(); }, 5000));
        QVERIFY(s.bound && s.revoked && s.normal && !s.issuer.holds_code());
        QCOMPARE(s.trace, (QStringList{"selection", "F5", "commit", "selected", "staged", "F5",
                                       "commit", "publish"}));
        const auto control = r.control(), audit = r.history();
        QVERIFY(control.size() == 1 && audit.size() == 1 && r.audit("setup_code_issued") == 1 &&
                r.count("subathon_identity_enrollment_control WHERE length(code_digest)=32") == 1);
        auto epoch =
            r.value("SELECT session_epoch_ref FROM subathon_account_installation").toByteArray();
        auto revision =
            r.value("SELECT revision_ref FROM subathon_account_installation").toByteArray();
        QVERIFY(!epoch.isEmpty() && !revision.isEmpty());
        revision[0] ^= 1;
        s.fault = StoredInstallationFacts{{"I", epoch.toStdString()}, revision.toStdString()};
        s.trace.clear();
        const auto [failure, output] = r.console();
        // ER39 ends the original unavailable. C09 closes its lease without even a refusal line.
        QVERIFY(failure != 0 && output.empty() && !r.adapter->invocation_live());
        QCOMPARE(s.trace, (QStringList{"selection", "F5", "commit", "selected", "armed", "staged",
                                       "F5", "rollback"}));
        QVERIFY(!s.fault && s.bound && s.normal && s.revoked && s.wiped && !s.issuer.holds_code());
        QVERIFY(r.control() == control && r.history() == audit);
    }
};
QTEST_GUILESS_MAIN(RollbackTests)
#include "assembly_rollback_tests.moc"
