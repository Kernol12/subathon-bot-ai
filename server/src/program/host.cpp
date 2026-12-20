// SPDX-License-Identifier: GPL-3.0-or-later
// #1467: the stock composition around the program's writer (host.hpp).
#include "host.hpp"

#include "auth_login_parts.hpp"
#include "auth_routes.hpp"
#include "identity_console.hpp"
#include "identity_enrollment.hpp"
#include "identity_store.hpp"
#include "session_host.hpp"

#include <QDir>
#include <QFile>
#include <QTimer>
#include <mutex>
#include <sodium.h>
#include <subathon/server/api_host_signal.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/api_public_routes.hpp>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/overlay_assets.hpp>
#include <subathon/server/session_clock.hpp>
#include <sys/stat.h>
#include <unistd.h>

namespace subathon::server::program {
namespace {
namespace ah = api_host;
namespace auth = api_host::auth;
namespace ar = auth_routes;
namespace sp = session_policy;
namespace sh = session_host;

// combined_permissions.hpp: provisioning requires the pristine reference permission head 1.
constexpr std::uint64_t pristine_reference_head = 1;
// The lifetime policy revision of a normal session (session_lifecycle.hpp defaults).
constexpr auto lifetime_policy_ref = "session-lifetime-default-v1";
constexpr std::string_view owner_setup_capability = "api.owner-setup.v1";
constexpr std::string_view login_capability = "api.login.v1";

std::string fresh_ref() {
    std::string ref(32, '\0');
    randombytes_buf(ref.data(), ref.size());
    return ref;
}

// Q5 (1467.3): no protected command route is composed, so the internal paths have no state
// effect and no reply payload; every command ends without a reply.
struct InertDispatcher final : ah::CommandDispatcher {
    ah::OwnedReply diagnostic(ah::CommandView) override { return {}; }
    void execute(ah::CommandHandle, ah::CommandView) override {}
};

// The S2 readiness producer of this owner: live for the published readiness only.
class Readiness final : public sp::ReadinessProducer {
  public:
    void acknowledge(const sp::Readiness &ready) { pending_ = ready; }
    void settle(bool published) {
        if (published)
            active_ = std::move(pending_);
        pending_.reset();
    }
    sp::ReadinessState query(const sp::Readiness &request) noexcept override {
        return request == active_ || request == pending_ ? sp::ReadinessState::live
                                                         : sp::ReadinessState::unavailable;
    }

  private:
    std::optional<sp::Readiness> active_, pending_;
};

// Q3 (1467.3): wraps the login emitter. A published token is borrowed only for its digest, which
// enqueues the grant work on the writer before the reply is handed on; it is never kept.
class GrantingEmitter final : public SessionCredentialEmitter {
  public:
    using Grant = std::function<void(std::string_view token_hex)>;
    GrantingEmitter(std::shared_ptr<SessionCredentialEmitter> inner, Grant grant)
        : inner_(std::move(inner)), grant_(std::move(grant)) {}
    CredentialPublication publish(std::span<const char, 64> token_hex,
                                  const SessionCredentialMetadata &metadata,
                                  SessionClockSample publication_time) override {
        if (!inner_)
            return CredentialPublication::delivery_unknown;
        grant_({token_hex.data(), token_hex.size()});
        return inner_->publish(token_hex, metadata, publication_time);
    }

  private:
    std::shared_ptr<SessionCredentialEmitter> inner_;
    Grant grant_;
};

const char *refusal_name(OwnerSetup r) {
    switch (r) {
    case OwnerSetup::unauthenticated:
        return "unauthenticated";
    case OwnerSetup::catalog_unavailable:
        return "catalog_unavailable";
    case OwnerSetup::stale:
        return "stale";
    default:
        return "unavailable";
    }
}
} // namespace

struct Serving::Impl {
    Deployment deployment;
    std::string installation;
    QString runtime;
    const ServerFileConfiguration *configuration = nullptr;
    SqliteWriter *writer = nullptr;
    std::function<void(std::function<void()>)> drain;
    bool drained = false; // the program's drain ran (by the Host's barrier or by stop())

    QObject lifetime;
    std::shared_ptr<Readiness> readiness = std::make_shared<Readiness>();
    std::unique_ptr<sp::Policy> policy;
    sp::Identity acknowledgment = 0;
    std::shared_ptr<ar::AuthBridge> bridge;
    std::shared_ptr<CurrentSessionClock> grant_clock;

    mutable std::mutex endpoints_mutex;
    std::optional<ah::ListenerEndpoints> endpoints;
    std::vector<std::string> advertised;

    // Destroyed in reverse: console, signals, AuthHost and its parts, then the Host.
    std::unique_ptr<ah::Host> host;
    std::unique_ptr<session_clock::HostClock> clock; // SESSION-009: the stages' current UTC
    std::shared_ptr<identity::SqlIdentityProducers> producers;
    std::shared_ptr<identity::SetupIssuer> issuer;
    std::shared_ptr<identity::InitialOwner> owner_setup;
    std::shared_ptr<local_login::LocalLoginOwner> login;
    std::shared_ptr<auth_login::LoginIssue> issue;
    std::unique_ptr<auth::AuthHost> auth;
    std::unique_ptr<ah::StopSignalBridge> signals;
    std::unique_ptr<identity::ConsoleAdapter> console;

    std::optional<ah::ListenerEndpoints> listening() const {
        std::lock_guard lock(endpoints_mutex);
        return endpoints;
    }
    void drain_once(std::function<void()> done) {
        if (drained)
            return done();
        drained = true;
        drain(std::move(done));
    }
    // Q3: one grant work on the writer for a published owner-login token.
    void grant(std::string_view token_hex);
    // Tears down the composition after a refusal: no listener, no console.
    void discard() {
        console.reset();
        signals.reset();
        auth.reset();
        issue.reset();
        login.reset();
        owner_setup.reset();
        issuer.reset();
        producers.reset();
        clock.reset();
        host.reset();
    }
    // Owner loop, like Program::await_entry: storage activation or the started Host's refusal.
    void await(std::function<void(Serve, std::string)> done);
    void await_stop(std::function<void()> done);
};

void Serving::Impl::grant(std::string_view token_hex) {
    const auto prepared = prepare_account_session(token_hex);
    const auto *digest = std::get_if<AccountSessionDigest>(&prepared);
    if (!digest) {
        qWarning("permissions.provision_refused unauthenticated");
        return;
    }
    AccountSessionReadScope scope;
    randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
    // The writer returns a value only after a commit; a refusal rolls back, so the body's
    // result reaches the completion through `outcome`.
    auto outcome = std::make_shared<std::optional<OwnerSetup>>();
    const auto admitted = writer->enqueue_work(
        [request = SessionLookupRequest{installation, *digest}, scope, operation = fresh_ref(),
         clock = grant_clock, file = configuration,
         outcome](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            const auto result = provision_owner_permissions(session, request, scope, *clock, *file,
                                                            operation, pristine_reference_head);
            if (result == OwnerSetup::staged)
                session.commit();
            else
                session.rollback();
            *outcome = result;
            return int(result);
        },
        [outcome](SqliteWorkResult r) {
            const bool ran =
                *outcome && (**outcome == OwnerSetup::staged
                                 ? r.error == WorkError::none
                                 : r.error == WorkError::not_committed &&
                                       r.transaction == TransactionOutcome::rolled_back);
            const auto result = ran ? **outcome : OwnerSetup::unavailable;
            if (ran && result == OwnerSetup::staged &&
                r.transaction == TransactionOutcome::committed)
                return;
            // already_provisioned is silent; not_owner is no owner login, so no trigger.
            if (ran &&
                (result == OwnerSetup::already_provisioned || result == OwnerSetup::not_owner))
                return;
            qWarning("permissions.provision_refused %s",
                     refusal_name(result == OwnerSetup::staged ? OwnerSetup::unavailable : result));
        });
    if (admitted != StorageError::none)
        qWarning("permissions.provision_refused unavailable");
}

void Serving::Impl::await(std::function<void(Serve, std::string)> done) {
    const auto s = host->inspect();
    if (s.state == ah::State::serving && s.storage_active) {
        const auto e = listening();
        // Q6 = B (1467.3): the fixed loopback address and the ephemeral port, logged.
        qInfo("listening %s:%u", e ? e->address.data() : "", e ? unsigned(e->http_port) : 0U);
        if (!deployment.edge)
            qInfo("auth.unavailable: no edge facts; network sign-in and owner setup are off");
        return done(Serve::serving, deployment.edge ? "" : "auth.unavailable");
    }
    if (s.state == ah::State::stopped || s.state == ah::State::failed) {
        discard();
        return done(Serve::refused, "host.refused");
    }
    QTimer::singleShot(1, &lifetime,
                       [this, done = std::move(done)]() mutable { await(std::move(done)); });
}

void Serving::Impl::await_stop(std::function<void()> done) {
    const auto state = host->inspect().state;
    if (state == ah::State::stopped || state == ah::State::failed)
        return drain_once(std::move(done));
    QTimer::singleShot(1, &lifetime,
                       [this, done = std::move(done)]() mutable { await_stop(std::move(done)); });
}

Serving::Serving(Deployment d) : impl_(std::make_unique<Impl>()) {
    impl_->deployment = std::move(d);
}
Serving::~Serving() = default;

void Serving::start(const Program::Bound &bound, std::function<void(Serve, std::string)> done) {
    auto &i = *impl_;
    const auto &d = i.deployment;
    i.installation = bound.installation;
    i.runtime = bound.runtime_directory;
    i.configuration = &bound.configuration;
    i.writer = &bound.writer;
    i.drain = bound.drain;
    const auto refuse = [&i, &done](Serve s, const char *reason) {
        i.discard();
        done(s, reason);
    };
    // Q2 (1467.3): network AUTH needs the edge facts; the listener stays loopback.
    if (d.network_auth && !d.edge)
        return refuse(Serve::refused, "auth.unavailable");
    // IE C1 and the listener scratch parent: both need a folder that is the server user's only.
    // The runtime directory is tightened to owner-only when that user owns it; otherwise the
    // transport or listen() refuses.
    if (struct stat st{}; ::stat(QFile::encodeName(i.runtime).constData(), &st) == 0 &&
                          S_ISDIR(st.st_mode) && st.st_uid == geteuid() && (st.st_mode & 077))
        (void)::chmod(QFile::encodeName(i.runtime).constData(), st.st_mode & 0700);

    std::vector<std::string_view> enabled;
    if (d.edge)
        enabled = {owner_setup_capability, login_capability};
    auto profile = api_negotiation::make_profile(true, enabled, d.origin);
    if (!std::holds_alternative<api_negotiation::Profile>(profile))
        return refuse(Serve::refused, "host.refused");
    i.advertised = std::get<api_negotiation::Profile>(profile).advertised();
    auto options = d.host;
    options.store_path.clear();
    options.installation = bound.installation;
    options.public_routes = ah::compose_public_routes(
        std::get<api_negotiation::Profile>(std::move(profile)), overlay_assets::built());
    if (d.edge) // answered 503 by the AUTH transport (http-api-login-v1 l.29-31)
        options.public_routes.push_back({"POST", std::string(ar::reauthenticate_target)});

    i.policy = sh::compose_policy(i.lifetime, {1, d.edge ? d.edge->facts.installation : 1},
                                  i.readiness, i.readiness);
    if (!i.policy)
        return refuse(Serve::refused, "host.refused");
    auto observe = [&i](const ah::ListenerEndpoints &e) {
        std::lock_guard lock(i.endpoints_mutex);
        i.endpoints = e;
    };
    ah::Result<std::unique_ptr<ah::Transport>> transport = ah::Failure::unavailable;
    if (d.edge) {
        session_access::Composition access;
        access.registry = d.edge->registry;
        access.facts = d.edge->facts;
        access.publish = [&i](session_ingress::Binding &b, const sp::Facts &f) {
            const sh::BindingIdentities ids{f.foundation, f.native_abi, f.forwarding_grammar};
            const auto pin =
                sh::publish(*i.policy, &b, f, ids, {{ids.foundation}, {ids.abi}, {ids.grammar}},
                            ++i.acknowledgment, false,
                            [&i](const sp::Readiness &r) { i.readiness->acknowledge(r); });
            i.readiness->settle(pin != nullptr);
            return pin;
        };
        access.policy = i.policy.get();
        access.installation_ref = bound.installation;
        access.resolve = [](const SessionLookupRequest &, bool) -> AccountSessionResolution {
            return SessionFailure::unavailable; // no protected route is composed (Q5)
        };
        i.bridge = std::make_shared<ar::AuthBridge>();
        ar::Composition composition;
        composition.base.access = std::move(access);
        composition.auth = i.bridge;
        transport = ar::make_drogon_transport(d.listeners, observe, std::move(composition));
    } else {
        transport = ah::make_drogon_transport(d.listeners, observe);
    }
    if (!std::holds_alternative<std::unique_ptr<ah::Transport>>(transport))
        return refuse(Serve::refused, "host.refused");
    i.host = std::make_unique<ah::Host>(
        std::move(options), std::move(std::get<std::unique_ptr<ah::Transport>>(transport)),
        std::make_unique<InertDispatcher>(),
        ah::ProductionStore{bound.writer,
                            [&i](std::function<void()> drained) { i.drain_once(drained); }});

    i.clock = std::make_unique<session_clock::HostClock>(*i.host);
    // AUTH (#1280) and M4 (IE): one AuthHost on the Host; its elapsed source is the Host's.
    i.producers = std::make_shared<identity::SqlIdentityProducers>();
    i.issuer = std::make_shared<identity::SetupIssuer>();
    identity::InitialOwner::Seams seams;
    if (i.bridge)
        seams.output = i.bridge->secret_output();
    i.owner_setup = std::make_shared<identity::InitialOwner>(std::move(seams));
    auth::AuthPorts ports{{}, i.producers};
    auth::GuardedPorts guarded;
    guarded.dispatchers[auth::GuardedPurpose::initial_owner] = i.owner_setup;
    guarded.dispatchers[auth::GuardedPurpose::issue_setup] = i.issuer;
    guarded.producers[auth::GuardedPurpose::initial_owner] = i.producers;
    guarded.producers[auth::GuardedPurpose::issue_setup] = i.producers;
    guarded.candidate_keys = identity::random_candidate_keys();
    if (d.edge) {
        i.grant_clock =
            std::make_shared<session_clock::Monitor>(session_clock::linux_observations());
        i.login = std::make_shared<local_login::LocalLoginOwner>();
        auth_login::IssuePorts issue_ports;
        issue_ports.installation_ref = bound.installation;
        issue_ports.lifetime_policy_ref = lifetime_policy_ref;
        issue_ports.store = [](const SqliteWorkSession &s, AccountSessionReadScope scope) {
            return std::make_unique<SqliteAccountSessionUnit>(s, scope);
        };
        issue_ports.record_identity = [](const auth::LifecycleWorkIdentity &) {
            return std::optional<LifecycleRecordIdentity>({fresh_ref(), fresh_ref()});
        };
        i.issue = std::make_shared<auth_login::LoginIssue>(
            i.login,
            [&i] {
                return std::make_shared<GrantingEmitter>(
                    i.bridge->claim_login_emitter(),
                    [&i](std::string_view token_hex) { i.grant(token_hex); });
            },
            std::move(issue_ports));
        i.login->set_handoff(i.issue);
        ports.dispatchers[auth::AuthPurpose::sign_in] = i.login;
        ports.lifecycle = i.issue;
    }
    i.auth =
        std::make_unique<auth::AuthHost>(*i.host, *i.policy, std::move(ports), std::move(guarded));
    if (d.edge) {
        if (!std::holds_alternative<auth::BudgetRegistered>(i.auth->register_budget(d.edge->edge)))
            return refuse(Serve::refused, "auth.budget_unavailable");
        i.bridge->bind(
            *i.auth, [&i](auth::AuthRequestHandle q) { i.issue->start_original(std::move(q)); },
            [&i](auth::AuthRequestHandle q) { (void)i.owner_setup->start(std::move(q)); });
    }
    i.console = std::make_unique<identity::ConsoleAdapter>(
        *i.auth, *i.issuer,
        identity::ConsoleOptions{QDir(i.runtime).filePath(console_socket_name), geteuid()});
    if (!i.console->listen())
        return refuse(Serve::console_unavailable, "console.unavailable");
    if (d.stop_on_signal) { // 1464.4: on the Qt main thread before any framework thread
        i.signals = std::make_unique<ah::StopSignalBridge>(*i.host);
        if (!std::holds_alternative<ah::StartAccepted>(i.signals->install()))
            return refuse(Serve::refused, "host.refused");
    }
    const auto started = i.host->start({});
    if (const auto *failure = std::get_if<ah::Failure>(&started)) {
        if (*failure == ah::Failure::invalid_options)
            return refuse(Serve::invalid_options, "host.invalid_options");
        return refuse(Serve::refused, "host.refused");
    }
    i.await(std::move(done));
}

void Serving::stop(std::function<void()> drained) {
    auto &i = *impl_;
    i.console.reset();
    if (!i.host) {
        if (i.drain)
            return i.drain_once(std::move(drained));
        return drained();
    }
    i.host->request_stop();
    i.await_stop(std::move(drained));
}

const api_host::Host *Serving::host() const { return impl_->host.get(); }

std::optional<api_host::ListenerEndpoints> Serving::endpoints() const { return impl_->listening(); }

std::vector<std::string> Serving::advertised() const { return impl_->advertised; }

} // namespace subathon::server::program
