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
// #1129 H3 (additive): the walk of State::live that inspect makes, reading each request's
// record and elapsed-control leaves; lock order host mutex -> floor mutex, as above.
std::vector<testing::RequestLeaves> testing::AuthAccess::requests(const AuthHost &h) {
    const auto &s = *h.impl_->state;
    const auto e = s.engine.lock();
    std::unique_lock<std::mutex> lock;
    if (e)
        lock = std::unique_lock(e->host_mutex());
    std::vector<RequestLeaves> out;
    for (const auto &q : s.live) {
        RequestLeaves l;
        l.id = q->id;
        l.purpose = q->purpose;
        l.peer_live = e && e->peer_live(q->peer);
        l.peer_io = e ? e->peer_owner_serial(q->peer) : 0;
        l.pin = q->pin;
        l.selection = q->selection;
        l.state = q->state;
        l.cause = q->cause;
        l.lease_deadline = q->lease_deadline;
        l.pipeline_deadline = q->pipeline_deadline;
        l.pipeline_live = q->pipeline_live;
        l.first_record = q->first_record;
        l.stage_open = q->stage_open;
        l.attempts = q->attempts;
        l.live_stages = q->live_stages;
        l.facts = q->facts;
        l.entry = q->entry;
        l.success_barred = q->success_barred;
        l.failed = q->failed;
        l.job_allocated = q->job != nullptr;
        if (q->job)
            l.job.assign(reinterpret_cast<const std::byte *>(q->job),
                         reinterpret_cast<const std::byte *>(q->job) + q->job_length);
        l.borrows = q->borrows;
        l.work_ended = q->work_ended;
        l.permit = q->permit;
        l.released = q->released;
        l.revoke = q->revoke;
        if (const auto &c = q->elapsed) {
            l.control = true;
            l.qt = c->qt;
            l.io = c->io;
            std::lock_guard floors(c->mutex);
            l.last_qt = c->last[0];
            l.last_io = c->last[1];
            for (auto *f = c->workers.front(); f; f = f->next)
                l.workers.push_back(f->last);
            l.retired = c->retired;
        }
        out.push_back(std::move(l));
    }
    return out;
}
std::optional<std::uint64_t> testing::AuthAccess::qt_last(const AuthHost &h) {
    return h.impl_->state->qt_last;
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
