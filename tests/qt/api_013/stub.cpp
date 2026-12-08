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
    AuthInspection out{s.requests,        s.stage_records,    s.jobs,  s.permit_acquisitions,
                       s.permit_releases, s.stage_copy_bytes, s.permit};
    // 600.53 Q1: the per-worker floors are each admitted request's ElapsedControl::workers.
    // Lock order host mutex (held above) -> floor mutex; the product takes the floor mutex only
    // after leaving the host mutex (api_host_auth.cpp read(), worker_floor(), retire_floors() and
    // ~ThreadFloors), never the reverse.
    for (const auto &q : s.live)
        if (q->elapsed) {
            std::lock_guard floors(q->elapsed->mutex);
            out.worker_floors += q->elapsed->workers.size();
        }
    return out;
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
// #1225: Request::elapsed is fixed before Q is admitted; read under the host lock as above.
std::weak_ptr<const void> testing::AuthAccess::elapsed_control(const AuthRequestHandle &q) {
    const auto s = q.impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    std::unique_lock<std::mutex> lock;
    if (e)
        lock = std::unique_lock(e->host_mutex());
    return q.impl_->request->elapsed;
}
} // namespace subathon::server::api_host::auth
