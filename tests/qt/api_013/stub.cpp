// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 tests only: the testing::AuthAccess seam definitions (rebase R4, R600C-3; G4;
// advisor 600.13 Q1/Q4, 600.16 Q600-I1). They fill the auth host's empty production slots
// through the server-private state header; nothing here is compiled into a production
// library, so the built libraries carry no seam symbol. The auth surface itself is the
// production subathon_api_host_auth.
#include "api_host_auth_state.hpp"
#include "auth_access.hpp"

namespace subathon::server::api_host::auth {
void testing::AuthAccess::register_simulated_producer(AuthHost &h, SimulatedProducer p) {
    h.impl_->state->producer =
        [p = std::move(p)](const si::Handoff &x) -> std::optional<detail::ProducedInput> {
        auto in = p(x);
        if (!in)
            return std::nullopt;
        return detail::ProducedInput{std::move(in->selection), std::move(in->password)};
    };
}
void testing::AuthAccess::register_simulated_budget(AuthHost &h, SimulatedBudget b) {
    h.impl_->state->budget = std::move(b);
}
void testing::AuthAccess::refuse_next_writer_admission(AuthHost &h, StorageError e) {
    h.impl_->state->admission_fault = e;
}
void testing::AuthAccess::observe_job_release(AuthHost &h,
                                              std::function<void(std::span<const std::byte>)> f) {
    h.impl_->state->release_observer = std::move(f);
}
testing::AuthInspection testing::AuthAccess::inspect(const AuthHost &h) {
    const auto &s = *h.impl_->state;
    const auto e = s.engine.lock();
    std::unique_lock<std::mutex> lock;
    if (e)
        lock = std::unique_lock(e->host_mutex());
    return {s.requests,        s.stage_records,    s.jobs,  s.permit_acquisitions,
            s.permit_releases, s.stage_copy_bytes, s.permit};
}
std::optional<StoredInstallationFacts>
testing::AuthAccess::original_facts(const AuthRequestHandle &q) {
    const auto s = q.impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    std::unique_lock<std::mutex> lock;
    if (e)
        lock = std::unique_lock(e->host_mutex());
    return q.impl_->request->facts;
}
} // namespace subathon::server::api_host::auth
