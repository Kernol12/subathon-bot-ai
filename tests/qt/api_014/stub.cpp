// SPDX-License-Identifier: GPL-3.0-or-later
// API-014 tests only: the testing::GuardedAccess seam definitions (GE G2, G3, P15, ER39; the
// symbol and link check of the test review). They fill the auth host's empty production slots
// through the server-private state header; nothing here is compiled into a production
// library, so the built libraries carry no seam symbol (API-013 stub precedent). Rows that use
// them have evidence level "simulated" (GE Z2).
#include "api_host_auth_state.hpp"
#include "guarded_access.hpp"

namespace subathon::server::api_host::auth {
void testing::GuardedAccess::register_simulated_input(AuthHost &h, SimulatedGuardedProducer p) {
    h.impl_->state->guarded_input =
        [p = std::move(p)](const si::Handoff &x) -> std::optional<detail::ProducedInput> {
        auto in = p(x);
        if (!in)
            return std::nullopt;
        detail::ProducedInput out{std::move(in->selection), std::move(in->password)};
        out.username = std::move(in->username);
        out.token = std::move(in->token);
        out.actor = std::move(in->actor);
        out.target = std::move(in->target);
        return out;
    };
}
// The simulated console adapter (G3): one scope over a live console invocation of this host.
ConsoleIssuerScope testing::GuardedAccess::console_scope(AuthHost &h) {
    auto impl = std::make_unique<ConsoleIssuerScope::Impl>();
    impl->state = h.impl_->state;
    impl->invocation = std::make_shared<detail::ConsoleInvocation>();
    return ConsoleIssuerScope(std::move(impl));
}
void testing::GuardedAccess::observe_storage(AuthHost &h,
                                             std::function<void(const StorageCall &)> f) {
    h.impl_->state->storage_observer = [f = std::move(f)](std::string_view operation,
                                                          std::string_view installation,
                                                          std::string_view account) {
        f(StorageCall{std::string(operation), std::string(installation), std::string(account)});
    };
}
void testing::GuardedAccess::inject_installation_read(AuthHost &h, InstallationRead r) {
    h.impl_->state->installation_fault = std::move(r);
}
std::optional<std::string> testing::GuardedAccess::bound_candidate(const AuthRequestHandle &q) {
    const auto s = q.impl_ ? q.impl_->state.lock() : nullptr;
    const auto e = s ? s->engine.lock() : nullptr;
    if (!e)
        return std::nullopt;
    std::lock_guard lock(e->host_mutex());
    return q.impl_->request->candidate;
}
std::vector<testing::GuardedLeaves> testing::GuardedAccess::leaves(const AuthHost &h) {
    const auto &s = h.impl_->state;
    const auto e = s->engine.lock();
    std::vector<GuardedLeaves> out;
    if (!e)
        return out;
    std::lock_guard lock(e->host_mutex());
    for (const auto &q : s->live)
        out.push_back({q->guarded, q->console, q->username, q->actor, q->target, q->candidate,
                       q->recovery_target, q->guarded_stages, q->closing});
    return out;
}
} // namespace subathon::server::api_host::auth
