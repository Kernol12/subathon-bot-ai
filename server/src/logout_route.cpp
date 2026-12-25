// SPDX-License-Identifier: GPL-3.0-or-later
// #1463: the logout route (logout_route.hpp). One command becomes one LogoutAccountSession work
// (session-lifecycle-v1) forwarded through the command's own handle: its ports bind a unit over
// the account-session store and the Host's execution clock inside the body, and its completion
// finishes the command with the reply (http-api-login-v1 l.117-122, l.145-149).
#include "logout_route.hpp"

#include "login_body_decoder.hpp"
#include "public_reply.hpp"
#include "session_lifecycle_p.hpp"

#include <atomic>
#include <sodium.h>
#include <subathon/server/session_clock.hpp>

namespace subathon::server::logout_route {
namespace {
namespace pr = public_reply;
using Source = LifecycleSourceFailure;

template <class T> LifecycleRead<T> project(AccountSessionRead<T> read) {
    if (auto *value = std::get_if<T>(&read))
        return std::move(*value);
    switch (std::get<AccountSessionReadFailure>(read)) {
    case AccountSessionReadFailure::missing:
        return Source::missing;
    case AccountSessionReadFailure::invalid_data:
        return Source::invalid_data;
    case AccountSessionReadFailure::resource_limit:
        return Source::resource_limit;
    default:
        return Source::unavailable;
    }
}

// Writer thread: the logout unit over the work's own session. It loads the actor by the
// request's original digest and revokes exactly that session; every other unit step refuses.
class Unit final : public SessionLifecycleUnit {
  public:
    Unit(const Ports &ports, std::unique_ptr<SqliteAccountSessionUnit> store)
        : ports_(ports), store_(std::move(store)) {}

    LifecycleRead<std::monostate> check_ingress(const LifecycleIngressBinding &b) override {
        if (b.installation_ref != ports_.installation_ref ||
            b.policy_revision_ref != ports_.policy_revision_ref)
            return Source::stale;
        return std::monostate{};
    }
    LifecycleRead<LifecycleCurrentSession> load_actor(const SessionLookupRequest &q) override {
        return project(store_->read_lifecycle_actor(q, ports_.limits.resolution));
    }
    LifecycleRead<CurrentAcceptanceFacts> load_accepted(std::string_view) override {
        return Source::unavailable;
    }
    LifecycleRead<SessionLifetimePolicy> load_lifetime_policy() override {
        return Source::unavailable;
    }
    // The revoked row keeps its session reference and gets a fresh record revision.
    LifecycleRead<LifecycleRecordIdentity>
    new_record_identity(std::optional<std::string_view> session) override {
        if (!session)
            return Source::unavailable;
        std::string revision(32, '\0');
        randombytes_buf(revision.data(), revision.size());
        return LifecycleRecordIdentity{std::string(*session), std::move(revision)};
    }
    LifecycleRead<std::monostate> check_access(const LifecycleAccessRequest &) override {
        return Source::unavailable;
    }
    LifecycleRead<CompleteSessionFacts> load_selected(std::string_view, std::string_view,
                                                      std::string_view) override {
        return Source::unavailable;
    }
    LifecycleRead<LifecyclePageFacts> load_page(std::string_view, std::string_view,
                                                const std::optional<std::string> &,
                                                std::uint64_t) override {
        return Source::unavailable;
    }
    LifecycleWriteResult insert_session(const SessionRecordFacts &, SessionRetention,
                                        const AcceptedSessionAuthentication &) override {
        return LifecycleWriteResult::stale;
    }
    LifecycleWriteResult replace_session(const SessionRecordFacts &, const SessionRecordFacts &,
                                         SessionRetention,
                                         const AcceptedSessionAuthentication *) override {
        return LifecycleWriteResult::stale;
    }
    LifecycleWriteResult revoke_session(const SessionRecordFacts &expected,
                                        std::string_view revision) override {
        return store_->revoke_session(expected, revision);
    }

  private:
    const Ports &ports_;
    std::unique_ptr<SqliteAccountSessionUnit> store_;
};

// The reply for one completion (LG l.117-122, l.145-149). nullopt: no reply, because the Host
// withholds it after an unknown commit outcome (api_host.hpp CommandHandle::finish).
std::optional<api_negotiation::Reply> reply(const SessionLifecycleCompletion &c) {
    if (c.transaction == TransactionOutcome::outcome_unknown)
        return std::nullopt;
    if (c.transaction == TransactionOutcome::committed && c.work_error == WorkError::none &&
        !c.failure && c.reply && std::holds_alternative<SessionRevocationMetadata>(*c.reply))
        return api_negotiation::Reply{200, {pr::no_store, pr::json, pr::nosniff}, "{}"};
    if (c.failure == LifecycleFailure::authentication_required) {
        // LG l.147: the session is no longer current (BF correction 23: the challenge).
        auto out = pr::failure(401, "not_authorized");
        out.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
        return out;
    }
    return pr::failure(503, "unavailable");
}

// Finishes with `reply`, or without a reply for none.
void finish(api_host::CommandHandle &handle, const std::optional<api_negotiation::Reply> &reply) {
    if (reply)
        (void)handle.finish(api_host::OwnedReply{protected_route::encode_reply(*reply)});
    else
        (void)handle.finish();
}

} // namespace

protected_post::PostRoute route() {
    return {std::string(target), false, &auth_body::check_logout_body};
}

namespace {
// The dispatcher's state, shared with its operations.
struct Shared {
    std::uint32_t route = 0;
    Ports ports;
    std::atomic<std::uint64_t> scopes{0}; // writer thread: the read scope ordinal per unit
};
// One logout command: its handle, its service and the ports the service binds through. The
// work's completion keeps it alive until the command finishes.
class Operation final : public SessionLifecyclePorts {
  public:
    Operation(std::shared_ptr<Shared> impl, api_host::CommandHandle handle)
        : impl_(std::move(impl)), handle_(std::move(handle)), service_(*this, impl_->ports.limits) {
    }
    api_host::CommandHandle &handle() { return handle_; }
    const SessionLifecycleService &service() const { return service_; }
    std::pair<SqliteWriter::Work, SqliteWriter::WorkCompletion>
    take(SessionLifecyclePreparedWork prepared) {
        return take_work(std::move(prepared));
    }

  private:
    // Writer thread, inside the body after begin: the unit on the work's own session with a
    // fresh read scope, and the Host's execution clock for this body.
    std::pair<std::unique_ptr<SessionLifecycleUnit>, std::shared_ptr<CurrentSessionClock>>
    bind_execution(const SqliteWorkContext &context, const SqliteWorkSession &session,
                   const SessionLifecycleLimits &) override {
        const auto &ports = impl_->ports;
        if (!ports.clock || !ports.store)
            return {};
        AccountSessionReadScope scope{};
        auto ordinal = ++impl_->scopes;
        for (std::size_t i = 0; i < 8; ++i, ordinal >>= 8)
            scope.read_scope_ref[i] = std::uint8_t(ordinal & 0xff);
        auto store = ports.store(session, scope);
        if (!store)
            return {};
        return {std::make_unique<Unit>(ports, std::move(store)), ports.clock->bind(context)};
    }
    // Logout publishes no credential.
    std::shared_ptr<CurrentSessionClock> bind_publication() override { return nullptr; }

    std::shared_ptr<Shared> impl_;
    api_host::CommandHandle handle_;
    SessionLifecycleService service_; // after impl_: it binds through this object's ports
};
} // namespace

struct Dispatcher::Impl final : Shared {};

Dispatcher::Dispatcher(std::uint32_t route, Ports ports) : impl_(std::make_shared<Impl>()) {
    impl_->route = route;
    impl_->ports = std::move(ports);
}

Dispatcher::~Dispatcher() = default;

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    const auto input = protected_post::decode_input(view.bytes);
    return input && input->command.route == impl_->route;
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    const auto unavailable = pr::failure(503, "unavailable");
    std::shared_ptr<Operation> operation;
    try {
        const auto input = view.route == api_host::RouteId::protected_route
                               ? protected_post::decode_input(view.bytes)
                               : std::nullopt;
        if (!input || input->command.route != impl_->route)
            return (void)handle.finish(); // not this route's command: no reply
        operation = std::make_shared<Operation>(impl_, std::move(handle));
        const auto &lookup = input->command.lookup;
        const LogoutAccountSession command{
            {{lookup.installation_ref, impl_->ports.policy_revision_ref}, lookup.digest}};
        auto [work, completion] = operation->take(operation->service().make_work(
            command, nullptr,
            [operation](SessionLifecycleCompletion c) { finish(operation->handle(), reply(c)); }));
        // A refused forward ends the command; the Host then replies or closes (api_host.hpp).
        (void)operation->handle().forward(std::move(work), std::move(completion));
    } catch (...) {
        // The work could not be prepared (limits, thread or allocation): 503.
        finish(operation ? operation->handle() : handle, unavailable);
    }
}

} // namespace subathon::server::logout_route
