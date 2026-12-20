// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600): bounded host authentication continuation. Contract: v1 (C:), its rebase
// (R:), corrections RC1-RC16, part 2 RC17-RC19 and part 3 RC20.
//
// Shape (rebase R1): an original request Q holds one host association, the one password
// permit and its guarded job from admission until it is terminal and drained. Each stage
// is a host-internal Engine record that enters in the host's one-at-a-time order and
// forwards exactly one unit through the shipped forward wrapper; its supplied completion
// settles, completes and may finish Q. All auth state is guarded by the host lock
// (Engine::mutex), the same lock as the RC15 admission latch.
#include "api_host_auth_state.hpp"
#include "session_clock_host_internal.hpp"
#include "session_lifecycle_p.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <list>
#include <sodium.h>
#include <subathon/server/session_lifecycle.hpp>

namespace subathon::server::api_host::auth {
namespace detail {
// SESSION-002 Z1 (R:241-270): Q's private lifecycle ports, bound to this Q only. Only the
// body of Q's active lifecycle work binds execution; only that work's completion, with fresh
// gates, binds the publication clock. Fields are [host lock] unless marked.
struct LifecycleHost final : SessionLifecyclePorts {
    std::weak_ptr<State> s;
    std::weak_ptr<Request> q;
    U64 body = 0;                                        // the work whose body runs now
    const api_host::CommandHandle *completing = nullptr; // [Qt] its completion's private handle
    // The host is the only caller of take_work (LC:136-137); a pair made on another binding
    // comes back empty.
    std::pair<SqliteWriter::Work, SqliteWriter::WorkCompletion>
    take(SessionLifecyclePreparedWork prepared) {
        return take_work(std::move(prepared));
    }

  private:
    std::pair<std::unique_ptr<SessionLifecycleUnit>, std::shared_ptr<CurrentSessionClock>>
    bind_execution(const SqliteWorkContext &, const SqliteWorkSession &,
                   const SessionLifecycleLimits &) override;
    std::shared_ptr<CurrentSessionClock> bind_publication() override;
};
} // namespace detail
namespace {
using namespace detail;
constexpr U64 never = std::numeric_limits<U64>::max();
// Checked ms addition to an elapsed nanosecond instant (C:433-434): no wrap, no saturation.
std::optional<U64> after(U64 now, U64 ms) {
    if (ms > never / 1000000 || now > never - ms * 1000000)
        return std::nullopt;
    return now + ms * 1000000;
}
AuthFailure from_host(Failure f) {
    switch (f) {
    case Failure::wrong_thread:
        return AuthFailure::wrong_thread;
    case Failure::stopping:
        return AuthFailure::stopping;
    case Failure::resource_limit:
        return AuthFailure::resource_limit;
    case Failure::expired:
        return AuthFailure::expired;
    case Failure::disconnected:
        return AuthFailure::disconnected;
    case Failure::elapsed_unavailable:
        return AuthFailure::elapsed_unavailable;
    case Failure::invalid_completion:
        return AuthFailure::invalid_completion;
    default:
        return AuthFailure::unavailable;
    }
}
bool same(const StoredInstallationFacts &a, const StoredInstallationFacts &b) {
    return a.current.installation_ref == b.current.installation_ref &&
           a.current.session_epoch_ref == b.current.session_epoch_ref &&
           a.revision_ref == b.revision_ref;
}
bool same(const DirectoryEntry &a, const DirectoryEntry &b) {
    return a.account_ref == b.account_ref && a.binding_ref == b.binding_ref &&
           a.revision_ref == b.revision_ref;
}
bool on(std::thread::id t) { return std::this_thread::get_id() == t; }
// The elapsed readers' identity (T600I-39, V600P-1): see api_host_internal.hpp.
using api_host::detail::thread_serial;
// Set when this thread's floor storage (ThreadFloors below) is destroyed at the thread's exit
// (T600A-1). Constant-initialized and trivially destructible, so it has no destructor and stays
// readable from every thread-storage destructor that runs later on this thread
// ([basic.start.term]). Only its own thread touches it.
constinit thread_local bool floors_gone = false;
// The calling worker thread's floors, one per job it has read (600.27 F7), kept in its own
// thread storage (V600P-2). At the thread's exit each floor still linked leaves its job, and
// from then on the thread has no worker floor (floors_gone).
struct ThreadFloors {
    std::list<WorkerFloor> floors;
    ThreadFloors() = default;
    ThreadFloors(const ThreadFloors &) = delete;
    ThreadFloors &operator=(const ThreadFloors &) = delete;
    ~ThreadFloors() {
        floors_gone = true;
        for (auto &f : floors) {
            std::lock_guard lock(f.control->mutex);
            if (f.linked)
                f.control->workers.unlink(f);
        }
        // The list itself goes after every lock is released: a floor may hold the last
        // reference to its control.
    }
};
// This thread's floor list, made on first use; nullptr once it was destroyed at the thread's
// exit. The check comes first: the destroyed `mine` would otherwise be handed out again.
std::list<WorkerFloor> *thread_floors() {
    if (floors_gone)
        return nullptr;
    thread_local ThreadFloors mine;
    return &mine.floors;
}
// The calling worker's floor for the job of `c`, linked into c on the worker's first read of
// that job and kept across all its facades and borrows of it (F7). Before a new floor is
// made, this thread's floors of retired jobs are dropped, so a thread keeps only its floors of
// live jobs plus those retired since its last new floor. Takes c's floor lock (and, when
// pruning, each of this thread's other floor locks, one at a time); the caller holds no lock.
// nullptr: the job was retired (no worker floor links again), no memory, or this thread's
// floor storage is already destroyed (a read from a later thread-exit destructor, T600A-1).
WorkerFloor *worker_floor(const std::shared_ptr<ElapsedControl> &c) noexcept {
    auto *const floors = thread_floors();
    if (!floors)
        return nullptr;
    auto &mine = *floors;
    auto it = std::find_if(mine.begin(), mine.end(),
                           [&](const WorkerFloor &f) { return f.control == c; });
    if (it == mine.end()) {
        for (auto f = mine.begin(); f != mine.end();) {
            bool gone;
            {
                std::lock_guard lock(f->control->mutex);
                gone = !f->linked;
            }
            f = gone ? mine.erase(f) : std::next(f);
        }
        try {
            it = mine.emplace(mine.end());
        } catch (...) {
            return nullptr;
        }
        it->control = c;
    }
    std::lock_guard lock(c->mutex);
    if (!it->linked) {
        if (c->retired)
            return nullptr;
        c->workers.link(*it);
    }
    return &*it;
}
// The job of `c` was freed (C:329-332): every worker floor of it is cleared and leaves it, and
// none links again (V600P-2). Each floor's own memory stays with its worker until that worker
// next makes a floor or exits. Takes c's floor lock; never called with it held.
void retire_floors(ElapsedControl &c) noexcept {
    std::lock_guard lock(c.mutex);
    c.retired = true;
    while (auto *f = c.workers.front()) {
        f->last.reset();
        c.workers.unlink(*f);
    }
}
// [host lock] Q's terminal transition, once: revokes its facades and its pipeline, ends its
// password work and releases its Pin (R600C-8). Charged resources drain in State::turn.
void end_locked(Request &q, std::optional<AuthFailure> cause,
                RequestState to = RequestState::ended) {
    if (q.state != RequestState::live)
        return;
    q.state = to;
    q.cause = cause;
    q.pipeline_live = false;
    q.work_ended = true;
    session_policy::release(q.pin);
}
// [Qt] Whether Q's Pin is still the current snapshot (R4: every later use, is_current). A
// console original has no pin: its membership is its live console invocation (GE G4, G9).
bool current(const State &s, const Request &q) {
    if (q.console)
        return s.policy && q.invocation && q.invocation->live.load();
    return s.policy && q.pin && s.policy->is_current(q.pin);
}
// [host lock] Whether Q's registration generation was revoked (C:183-191; GE G1 per purpose).
bool revoked(const State &s, const Request &q) {
    if (!q.guarded)
        return s.purposes.at(q.purpose).revoked;
    const auto r = s.guarded.find(*q.guarded);
    return r == s.guarded.end() || r->second.revoked;
}
// [Qt] One read of the host's one elapsed source for the auth host's Qt reads, with the Qt
// reader's own nonregression (C:427-428). nullopt: unavailable or regressing.
std::optional<U64> sample_qt(State &s, Engine &e) {
    const auto source = e.elapsed_locked(); // the Qt owner alone replaces it
    if (!source)
        return std::nullopt;
    const auto value = source->sample();
    const auto *n = std::get_if<native_ws::ElapsedInstant>(&value);
    if (!n || (s.qt_last && n->nanoseconds < *s.qt_last))
        return std::nullopt;
    s.qt_last = n->nanoseconds;
    return n->nanoseconds;
}
// TB §4: Q's transport deadline T = min(D, R, H), fixed once at admission. Unknown (nullopt)
// without an observation, with an unknown D or without the foundation's R.
std::optional<U64> transport_deadline(const EdgeIdentity &edge, const si::Handoff &handoff,
                                      const std::optional<FirstRead> &read) {
    const auto d = read ? edge_deadline(edge, handoff, *read) : std::nullopt;
    if (!d || !read->request_deadline)
        return std::nullopt;
    return std::min({*d, *read->request_deadline, read->exposed_deadline.value_or(never)});
}
// [host lock] The current gates of C:223-225 and C:226-229 for Q: request state, stop,
// peer, registration, policy, readiness, then elapsed and the original lease and live
// pipeline (equality expires). A failure ends Q with that cause; an ended Q keeps its own.
std::optional<AuthFailure> gates_locked(State &s, Engine &e, Request &q, bool current,
                                        std::optional<U64> now) {
    if (q.state == RequestState::finished)
        return AuthFailure::invalid_completion;
    if (q.state != RequestState::live)
        return q.cause.value_or(AuthFailure::unavailable);
    std::optional<AuthFailure> f;
    if (q.revoke)
        f = *q.revoke;
    else if (e.host_stopping())
        f = AuthFailure::stopping;
    else if (!e.peer_live(q.peer))
        f = AuthFailure::disconnected;
    else if (revoked(s, q) || !current || !e.storage_active_locked())
        f = AuthFailure::unavailable;
    else if (!now)
        f = AuthFailure::elapsed_unavailable;
    else if (*now >= q.lease_deadline || (q.pipeline_live && *now >= q.pipeline_deadline))
        f = AuthFailure::expired;
    if (f)
        end_locked(q, f);
    return f;
}
// A job allocation leaving its request: wiped whole, observed (test-only), then freed; then
// the job's worker floors are retired (V600P-2).
struct Freed {
    unsigned char *bytes;
    std::size_t capacity;
    std::shared_ptr<ElapsedControl> control;
};
// [host lock] C:329-332: the permit and the job stay until the password work ended (or Q
// ended) AND the last borrow returned; then the permit is released exactly once.
void release_work_locked(State &s, Request &q, std::vector<Freed> &freed) {
    if (!(q.work_ended || q.state != RequestState::live) || q.borrows || !q.permit)
        return;
    q.permit = false;
    s.permit = false;
    ++s.permit_releases;
    if (q.job) {
        freed.push_back({q.job, std::max<std::size_t>(q.job_length, 1), q.elapsed});
        q.job = nullptr;
        --s.jobs;
    }
    // #1266: the code/token leaves with its job; the job's entry already retires the floors.
    if (q.token)
        freed.push_back(
            {std::exchange(q.token, nullptr), std::max<std::size_t>(q.token_length, 1), nullptr});
}
// [host lock] A terminal, drained Q gives back its association, its unused first-stage
// record and its request slot (C:66-67 "terminal records stay charged until no message/
// reservation/native borrow can address them").
bool release_request_locked(State &s, Engine &e, Request &q) {
    if (q.state == RequestState::live || q.released || q.live_stages || q.borrows || q.permit ||
        q.job)
        return false;
    if (std::exchange(q.first_record, false)) {
        --s.stage_records;
        e.release_control_locked(s.limits.control_bytes); // R2: the unused first-stage record
    }
    if (!q.console) // a console original took no association (GE ER34)
        e.release_association_locked(q.peer);
    --s.requests;
    e.release_control_locked(s.limits.control_bytes); // R3: the request record
    q.released = true;
    return true;
}
// E28 (C:486, C:519-521): the whole allocation is zero before it is freed; the observer
// (advisor 600.13 Q4, test-only, empty in production) only reads it. Outside the host lock.
void free_jobs(State &s, const std::vector<Freed> &freed) {
    for (const auto &f : freed) {
        sodium_memzero(f.bytes, f.capacity);
        if (s.release_observer)
            try {
                s.release_observer({reinterpret_cast<const std::byte *>(f.bytes), f.capacity});
            } catch (...) {
            }
        sodium_free(f.bytes);
        if (f.control)
            retire_floors(*f.control);
    }
}
// [Qt] Consumer cancellation or handle drop: Q ends with no cause; work and permit drain.
void cancel_request(const std::shared_ptr<State> &s, Request &q) {
    const auto e = s->engine.lock();
    if (!e)
        return;
    std::vector<Freed> freed;
    {
        std::lock_guard lock(e->host_mutex());
        end_locked(q, std::nullopt);
        release_work_locked(*s, q, freed);
    }
    free_jobs(*s, freed);
    e->host_wake(); // the sweep releases the association once everything drained
}
// [host lock] C:183-191: an exception from settle or complete revokes the consumer's whole
// registration generation and every outstanding request of it.
void revoke_registration_locked(State &s, AuthPurpose purpose) {
    s.purposes.at(purpose).revoked = true;
    for (const auto &q : s.live)
        if (!q->guarded && q->purpose == purpose)
            end_locked(*q, AuthFailure::unavailable);
}
// [host lock] The same for one guarded purpose (GE G1).
void revoke_guarded_locked(State &s, GuardedPurpose purpose) {
    s.guarded.at(purpose).revoked = true;
    for (const auto &q : s.live)
        if (q->guarded == purpose)
            end_locked(*q, AuthFailure::unavailable);
}

struct Stage;
// R1 body scope: the named facades of one stage execution, valid on the writer's (Qt) owner
// in that execution only, nonreentrant (C:234-241, C:351-354; HC17).
struct Execution final : AuthExecution, AuthDirectory, AuthCredentials {
    Stage &st;
    Engine &e;
    SqliteAccountSessionUnit &unit;
    const SqliteWorkContext &context;
    const std::thread::id thread = std::this_thread::get_id();
    bool live = true, busy = false;
    std::optional<std::string> account; // resolved by this stage's lookup
    std::shared_ptr<CurrentSessionClock> stage_clock; // 1467.9: this body's stage UTC
    Execution(Stage &s, Engine &engine, SqliteAccountSessionUnit &u, const SqliteWorkContext &c)
        : st(s), e(engine), unit(u), context(c) {}
    AuthDirectory &directory() override { return *this; }
    AuthCredentials &credentials() override { return *this; }
    std::shared_ptr<CurrentSessionClock> clock() override;
    AuthResult<DirectoryAnswer> resolve_original_username() override;
    AuthResult<BoundRead> read_bound_local_credential() override;
    AuthResult<LifecycleWriteResult>
    replace_bound_password_upgrade(const PasswordReplacement &, std::string_view,
                                   const CompleteLocalCredentialFacts &) override;
    std::optional<AuthFailure> guard();
    bool compare(const StoredInstallationFacts &);
    bool compare_installation();
    AuthFailure fail();
};
// The supplied completion's publication scope: valid only inside complete (RC4).
struct Completion final : AuthCompletion {
    Stage &st;
    const std::thread::id thread = std::this_thread::get_id();
    bool live = true;
    explicit Completion(Stage &s) : st(s) {}
    AuthResult<Admitted> finish_auth(ReplyKind, OwnedReply) override;
    AuthResult<std::uint64_t> try_stage(StageKind, std::span<const std::byte>) override;
};
// One stage record (R1): an Engine record entering in the host's one-at-a-time order. The
// API-013 Stage and the API-014 guarded stage (GE G9) share its entry and accounting.
struct StageCore : api_host::detail::AuthStage, std::enable_shared_from_this<StageCore> {
    std::shared_ptr<State> s;
    std::shared_ptr<Request> q;
    U64 id = 0, copies = 0;
    std::optional<CommandHandle> handle;
    bool resolved = false; // [host lock] left the stage-record and copy counters
    bool settled = false;  // C:182: the once-only settlement latch, claimed before the call
    // [host lock] C:74 counts a stage record while queued, active and completing; its control
    // bytes (C:78) leave with it (R1).
    void resolve_locked(Engine &e) {
        if (std::exchange(resolved, true))
            return;
        --s->stage_records;
        e.release_control_locked(s->limits.control_bytes);
        s->stage_copy_bytes -= copies;
        q->stage_open = false;
        if (q->closing) // GE G7: a refused guarded original ends once this stage drained
            end_locked(*q, *q->closing);
    }
    void enter(CommandHandle) override;
    void denied(Failure) noexcept override;
    void released_locked() noexcept override {
        if (q->live_stages)
            --q->live_stages;
    }
    virtual QVariant body(SqliteWorkContext) = 0;
    virtual void complete(SqliteWorkResult) = 0;
};
// One API-013 auth stage.
struct Stage final : StageCore {
    std::shared_ptr<AuthStageDispatcher> d;
    StageKind kind{};
    // Facts of the body, recorded on the writer's (Qt) owner.
    bool compared = false, comparing = false, installation_comparing = false;
    bool failed = false, stale = false;
    Envelope envelope = Envelope::absent;
    std::optional<OwnedReply> reply;
    QVariant body(SqliteWorkContext) override;
    void complete(SqliteWorkResult) override;
};

AuthResult<std::uint64_t> post_record(const std::shared_ptr<State> &s,
                                      const std::shared_ptr<Request> &q,
                                      const std::shared_ptr<StageCore> &stage,
                                      std::span<const std::byte> payload);
// try_stage on the handle or in a completion (C:212, C:226; RC20 first).
AuthResult<std::uint64_t> post_stage(const std::shared_ptr<State> &s,
                                     const std::shared_ptr<Request> &q, StageKind k,
                                     std::span<const std::byte> payload) {
    if (!on(s->owner))
        return AuthFailure::wrong_thread;
    if (q->guarded) // a guarded original posts only its GE G6 stages (try_guarded_stage)
        return AuthFailure::unavailable;
    // RC20: a kind outside the list read at binding refuses before every other check, with
    // no reservation, copy, post, time, SQL or directory access.
    const auto kind = static_cast<std::size_t>(k);
    if (kind >= 6 || !s->purposes.at(q->purpose).kinds[kind])
        return AuthFailure::unavailable;
    auto stage = std::make_shared<Stage>();
    stage->d = s->purposes.at(q->purpose).dispatcher; // bound once at construction
    stage->kind = k;
    return post_record(s, q, stage, payload);
}
// The stage record's reservation and post, shared by both stage kinds (C:212, C:226).
AuthResult<std::uint64_t> post_record(const std::shared_ptr<State> &s,
                                      const std::shared_ptr<Request> &q,
                                      const std::shared_ptr<StageCore> &stage,
                                      std::span<const std::byte> payload) {
    const auto e = s->engine.lock();
    if (!e)
        return AuthFailure::unavailable;
    e->consume_host_stop();
    const bool is_current = current(*s, *q);
    const auto now = sample_qt(*s, *e);
    {
        std::lock_guard lock(e->host_mutex());
        if (auto f = gates_locked(*s, *e, *q, is_current, now))
            return *f;
        if (q->attempts >= s->limits.stage_attempts) // C:75: refusals count too
            return AuthFailure::resource_limit;
        ++q->attempts;
        if (payload.size() > s->limits.stage_bytes || q->stage_open)
            return AuthFailure::resource_limit;
        const bool record = !q->first_record; // admission reserved the first (R:242, 600.12)
        if (record && s->stage_records >= s->limits.stage_records)
            return AuthFailure::resource_limit;
        // C:77, C:212: the whole command and its possible reply, before any copy.
        const U64 copies = payload.size() + s->limits.stage_bytes;
        if (copies > s->limits.stage_copy_bytes - s->stage_copy_bytes || s->next_stage == never)
            return AuthFailure::resource_limit;
        const auto entry = after(*now, s->limits.entry_ms);
        if (!entry) {
            end_locked(*q, AuthFailure::elapsed_unavailable);
            return AuthFailure::elapsed_unavailable;
        }
        // C:82: entry by admission + 5000 ms, clipped to the lease and the live pipeline.
        auto deadline = std::min(*entry, q->lease_deadline);
        if (q->pipeline_live)
            deadline = std::min(deadline, q->pipeline_deadline);
        stage->s = s;
        stage->q = q;
        stage->copies = copies;
        stage->id = s->next_stage + 1;
        if (!e->post_stage_locked(q->peer, stage, deadline, q->lease_deadline, payload,
                                  s->limits.stage_bytes, &s->admission_fault))
            return AuthFailure::resource_limit;
        ++s->next_stage;
        if (record) {
            ++s->stage_records;
            e->charge_control_locked(s->limits.control_bytes); // E2: a later stage record
        } else
            q->first_record = false; // uses admission's first-stage record and its charge
        s->stage_copy_bytes += copies;
        q->stage_open = true;
        ++q->live_stages;
    }
    e->host_wake();
    return stage->id;
}

void StageCore::enter(CommandHandle h) {
    handle.emplace(std::move(h));
    const auto e = s->engine.lock();
    if (!e)
        return;
    const bool is_current = current(*s, *q);
    {
        std::lock_guard lock(e->host_mutex());
        const bool go =
            q->state == RequestState::live && !q->revoke && is_current && !revoked(*s, *q);
        if (!go) {
            // C:223-225 at actual entry: no lookup, body or unit; the record ends unfinished.
            end_locked(*q, AuthFailure::unavailable);
            resolve_locked(*e);
            return;
        }
    }
    const auto self = shared_from_this();
    const auto admitted = handle->forward([self](SqliteWorkContext c) { return self->body(c); },
                                          [self](SqliteWorkResult w) { self->complete(w); });
    const auto *error = std::get_if<StorageError>(&admitted);
    if (!error || *error != StorageError::none) {
        // C:243-248: refused writer admission has no body, completion or result; only this
        // unaccepted stage unwinds and Q stays as it was. No hidden retry. A guarded original
        // ends (GE G7, ER20).
        std::lock_guard lock(e->host_mutex());
        resolve_locked(*e);
        if (q->guarded)
            end_locked(*q, AuthFailure::unavailable);
    }
}
void StageCore::denied(Failure f) noexcept {
    const auto e = s->engine.lock();
    if (!e)
        return;
    std::lock_guard lock(e->host_mutex());
    resolve_locked(*e);
    // A missed entry cutoff cancels only this stage (C:226, C:592); stop, disconnect,
    // elapsed failure and readiness end Q too. Any refusal ends a guarded original (GE G7).
    if (f != Failure::expired || q->guarded)
        end_locked(*q, from_host(f));
}
// 1467.9 (IE I3, identity-storage-v1 D10): one stage UTC per stage body. Every reader of the
// body (the seam-bound ports and the execution's clock()) sees the body's first sample of the
// SESSION-009 binding. Each call still goes through the binding once, so its refusals (scope,
// thread, reentrancy, stop) apply unchanged; only a successful result is replaced by the first
// one. Revoked at body exit, so each later stage takes its own sample (GE F3).
class StageClock final : public CurrentSessionClock {
  public:
    explicit StageClock(std::shared_ptr<CurrentSessionClock> inner) : inner_(std::move(inner)) {}
    SessionClockResolution sample_current() override {
        if (!inner_)
            return SessionSourceUnavailable{};
        auto r = inner_->sample_current();
        if (const auto *s = std::get_if<SessionClockSample>(&r)) {
            if (!sample_)
                sample_ = *s;
            return *sample_;
        }
        return r;
    }
    void revoke() noexcept {
        inner_.reset();
        sample_.reset();
    }

  private:
    std::shared_ptr<CurrentSessionClock> inner_;
    std::optional<SessionClockSample> sample_;
};
// Revokes the body's StageClock on scope exit, also on a throw.
struct StageClockScope {
    std::shared_ptr<StageClock> clock;
    ~StageClockScope() { clock->revoke(); }
};
// ACCESS-001b (1387.1 S1 = A, 1401.3 Q2, 1401.5): binds each distinct port object that
// implements WriterSessionSeam to this body's writer session and stage clock, after the unit
// is built; revokes on scope exit, so before F5 and COMMIT, also on a throw. Other ports and
// bodies without such a port are unchanged (no clock is bound for them).
class SeamBinding {
  public:
    template <class Clock, class... P>
    SeamBinding(const SqliteWorkSession &s, Clock clock, const std::shared_ptr<P> &...ports) {
        (add(dynamic_cast<WriterSessionSeam *>(ports.get())), ...);
        if (seams_.empty())
            return;
        const std::shared_ptr<CurrentSessionClock> c = clock();
        for (auto *p : seams_)
            p->bind(s, c);
    }
    ~SeamBinding() {
        for (auto *p : seams_)
            p->revoke();
    }
    SeamBinding(const SeamBinding &) = delete;
    SeamBinding &operator=(const SeamBinding &) = delete;

  private:
    void add(WriterSessionSeam *p) {
        if (p && std::find(seams_.begin(), seams_.end(), p) == seams_.end())
            seams_.push_back(p);
    }
    std::vector<WriterSessionSeam *> seams_;
};

QVariant Stage::body(SqliteWorkContext c) {
    const auto e = s->engine.lock();
    if (!e)
        return {};
    {
        // C:248-251: a writer-accepted wrapper whose Q was cancelled, stopped or lost its
        // peer returns before binding, domain or BEGIN: missing_transaction.
        std::lock_guard lock(e->host_mutex());
        if (q->state != RequestState::live || q->revoke || e->host_stopping() ||
            !e->peer_live(q->peer))
            return {};
    }
    const auto input = handle->input();
    const auto *view = std::get_if<CommandView>(&input);
    if (!view)
        return {};
    auto session = c.begin();
    try {
        SqliteAccountSessionUnit unit(session, {}, s->store_limits);
        std::optional<OwnedReply> out;
        {
            const StageClockScope stage_utc{std::make_shared<StageClock>(
                session_clock::detail::bind_body(e->clock_binding(), c))};
            const SeamBinding seams(
                session, [&] { return std::shared_ptr<CurrentSessionClock>(stage_utc.clock); },
                s->directory);
            Execution x(*this, *e, unit, c);
            x.stage_clock = stage_utc.clock;
            envelope = Envelope::abnormal; // until execute returns normally
            out = d->execute(x, StageView{kind, id, view->bytes});
            x.live = false; // facades revoke before COMMIT (R1 Body)
        }
        if (!out)
            envelope = Envelope::absent;
        else if (out->bytes.size() > s->limits.stage_bytes) // R7: within the reply limit
            envelope = Envelope::abnormal;
        else {
            envelope = Envelope::normal;
            reply = std::move(out);
        }
        session.commit();
        return true;
    } catch (...) {
        (void)session.cleanup();
        throw;
    }
}
void Stage::complete(SqliteWorkResult w) {
    const auto e = s->engine.lock();
    // HC23, HC45: a duplicate or late result can never settle or complete this record again.
    if (!e || std::exchange(settled, true))
        return;
    const bool committed = w.transaction == TransactionOutcome::committed &&
                           w.error == WorkError::none && w.value.has_value();
    {
        std::lock_guard lock(e->host_mutex());
        q->stage_open = false; // completing: Q may post its next stage from complete (B18)
        // RC1: a comparison call in a stage that did not commit is a failed comparison;
        // an unknown outcome also revokes current source use (C:395, R:139-140).
        if ((compared && w.transaction != TransactionOutcome::committed) ||
            w.transaction == TransactionOutcome::outcome_unknown) {
            failed = true;
            q->failed = true;
            end_locked(*q, AuthFailure::unavailable);
        }
    }
    // C:147-149: settle once with the actual outcome, regardless of cancellation.
    bool threw = false;
    try {
        d->settle(AuthSettlementView{kind, id, w.transaction, w.error, envelope});
    } catch (...) {
        threw = true;
        std::lock_guard lock(e->host_mutex());
        revoke_registration_locked(*s, q->purpose);
    }
    bool run = committed && envelope == Envelope::normal && !threw && !failed;
    bool barred = false;
    if (run) {
        // R:79-80 fresh completion checks (C:376-378: a revocation during the read wins).
        e->consume_host_stop();
        const bool is_current = current(*s, *q);
        const auto now = sample_qt(*s, *e);
        std::lock_guard lock(e->host_mutex());
        run = !gates_locked(*s, *e, *q, is_current, now) && !q->failed;
        barred = q->success_barred;
    }
    if (run) {
        Completion c(*this);
        const std::span<const std::byte> bytes =
            reply ? std::span<const std::byte>(reply->bytes) : std::span<const std::byte>{};
        try {
            d->complete(c, StageResultView{kind, id, stale, barred, bytes});
        } catch (...) {
            // C:173-176: a throwing complete loses its publication; the wrapper's exception
            // path ends the record without its reply.
            c.live = false;
            std::lock_guard lock(e->host_mutex());
            revoke_registration_locked(*s, q->purpose);
            resolve_locked(*e);
            throw;
        }
        c.live = false;
    }
    std::lock_guard lock(e->host_mutex());
    resolve_locked(*e);
}

// SESSION-002 (R:241-270): one lifecycle work on Q, entering like a stage record (StageCore:
// same entry gates, writer admission and accounting) and forwarding the prepared pair once.
struct LifecycleRecord final : StageCore {
    std::shared_ptr<LifecycleHost> host;
    SqliteWriter::Work work;
    SqliteWriter::WorkCompletion done;
    QVariant body(SqliteWorkContext) override;
    void complete(SqliteWorkResult) override;
};
QVariant LifecycleRecord::body(SqliteWorkContext c) {
    const auto e = s->engine.lock();
    if (!e)
        return {};
    {
        // C:248-251 as for stages: a cancelled, stopped or disconnected Q returns before
        // binding or BEGIN (missing_transaction).
        std::lock_guard lock(e->host_mutex());
        if (q->state != RequestState::live || q->revoke || e->host_stopping() ||
            !e->peer_live(q->peer))
            return {};
        host->body = id; // bind_execution and lifecycle_elapsed accept this work only
    }
    struct Leave {
        Engine &e;
        LifecycleHost &h;
        ~Leave() {
            std::lock_guard lock(e.host_mutex());
            h.body = 0;
        }
    } leave{*e, *host};
    return work(std::move(c));
}
void LifecycleRecord::complete(SqliteWorkResult w) {
    const auto e = s->engine.lock();
    if (!e || std::exchange(settled, true))
        return;
    const bool committed = w.transaction == TransactionOutcome::committed &&
                           w.error == WorkError::none && w.value.has_value();
    {
        std::lock_guard lock(e->host_mutex());
        q->stage_open = false;
        // An unknown outcome ends Q (C:395); the attempt is never replayed (LC §7).
        if (w.transaction == TransactionOutcome::outcome_unknown) {
            q->failed = true;
            end_locked(*q, AuthFailure::unavailable);
        }
    }
    // R:262-263: settle once from the actual matching result, even when completion is
    // withheld, before any eligible emission.
    if (s->lifecycle)
        s->lifecycle->settle({q->id, id}, w);
    host->completing = &*handle; // bind_publication only inside this completion (R2 l.18)
    try {
        done(std::move(w));
    } catch (...) {
        host->completing = nullptr;
        std::lock_guard lock(e->host_mutex());
        end_locked(*q, AuthFailure::unavailable);
        resolve_locked(*e);
        throw;
    }
    host->completing = nullptr;
    std::lock_guard lock(e->host_mutex());
    // A committed work is Q's final decision: Q ends and drains (R:268-269). A known
    // rollback keeps Q live for an explicit new work (R:259, LA l.453-460).
    if (committed)
        end_locked(*q, std::nullopt, RequestState::finished);
    resolve_locked(*e);
}

std::optional<AuthFailure> Execution::guard() {
    // HC17: foreign thread, re-entry or use after the stage refuse before any time, SQL or
    // port access.
    if (!on(thread) || !live || busy)
        return AuthFailure::unavailable;
    const bool is_current = current(*st.s, *st.q);
    const auto now = sample_qt(*st.s, e);
    std::lock_guard lock(e.host_mutex());
    return gates_locked(*st.s, e, *st.q, is_current, now);
}
// [writer owner] RC17: the first establishing read stores Q's facts; later ones compare.
bool Execution::compare(const StoredInstallationFacts &f) {
    std::lock_guard lock(e.host_mutex());
    if (!st.q->facts) {
        st.q->facts = f;
        return true;
    }
    return same(*st.q->facts, f);
}
// RC1, RC7, RC12, RC16: a failed comparison is recorded before anything propagates; Q ends
// unavailable and no finish of either kind is accepted for the rest of Q.
AuthFailure Execution::fail() {
    std::lock_guard lock(e.host_mutex());
    st.failed = true;
    st.q->failed = true;
    end_locked(*st.q, AuthFailure::unavailable);
    return AuthFailure::unavailable;
}
std::shared_ptr<CurrentSessionClock> Execution::clock() {
    // R2: the SAME SESSION-009 binding ordinary units get; inert outside this execution.
    // 1467.9: through the body's one stage UTC.
    if (!on(thread) || !live || busy)
        return session_clock::detail::bind_body(nullptr, context);
    if (stage_clock)
        return stage_clock;
    return session_clock::detail::bind_body(e.clock_binding(), context);
}
AuthResult<DirectoryAnswer> Execution::resolve_original_username() {
    if (auto f = guard())
        return *f;
    const auto port = st.s->directory;
    if (!port) // C:358: a missing producer is unavailable before any lookup
        return AuthFailure::unavailable;
    busy = true;
    struct Idle {
        bool &busy;
        ~Idle() { busy = false; }
    } idle{busy};
    auto answer = port->resolve(st.s->installation, st.q->selection);
    if (const auto *entry = std::get_if<DirectoryEntry>(&answer)) {
        {
            std::lock_guard lock(e.host_mutex());
            if (!st.q->entry)
                st.q->entry = *entry;
        }
        // C:362-363: a later resolution must equal the original binding exactly.
        if (!same(*st.q->entry, *entry))
            return fail();
        account = entry->account_ref;
    } else if (std::get<AccountSessionReadFailure>(answer) == AccountSessionReadFailure::missing) {
        // RC7 item 6 (G1): a directory `missing` compares the installation as item 4 does.
        st.compared = true;
        if (!compare_installation())
            return AuthFailure::unavailable;
        st.installation_comparing = true;
    }
    return answer;
}
AuthResult<BoundRead> Execution::read_bound_local_credential() {
    if (auto f = guard())
        return *f;
    if (!account) // only the account this stage resolved from the original selection
        return AuthFailure::unavailable;
    st.compared = true;
    // RC18: the storage call unchanged; a throw propagates and establishes nothing.
    auto read = unit.read_local_credential(st.s->installation, *account);
    if (auto *facts = std::get_if<CompleteLocalCredentialFacts>(&read)) {
        if (!compare(facts->installation))
            return fail();
        st.comparing = true; // RC1 items 1 and 2
        return BoundRead{std::move(*facts)};
    }
    if (std::get<AccountSessionReadFailure>(read) != AccountSessionReadFailure::missing)
        return fail(); // RC7, RC18: invalid_data/unavailable/resource_limit expose nothing
    if (!compare_installation()) // RC7 item 4
        return AuthFailure::unavailable;
    st.installation_comparing = true;
    return BoundRead{AccountSessionReadFailure::missing};
}
// RC7 items 4 and 6: the facade's own installation read in the same transaction (RC16),
// never exposed to the consumer. A non-value read or different facts fail Q (false); a throw
// fails Q and propagates.
bool Execution::compare_installation() {
    AccountSessionRead<StoredInstallationFacts> installation = AccountSessionReadFailure::missing;
    try {
        installation = unit.read_installation(st.s->installation);
    } catch (...) {
        (void)fail();
        throw;
    }
    const auto *facts = std::get_if<StoredInstallationFacts>(&installation);
    if (!facts || !compare(*facts)) {
        (void)fail();
        return false;
    }
    return true;
}
AuthResult<LifecycleWriteResult>
Execution::replace_bound_password_upgrade(const PasswordReplacement &proposal,
                                          std::string_view revision,
                                          const CompleteLocalCredentialFacts &expected) {
    if (auto f = guard())
        return *f;
    st.compared = true;
    {
        std::lock_guard lock(e.host_mutex());
        // R:136-137: expected must carry the stored facts, else no storage call (HC15 (c)).
        if (!st.q->facts || !same(*st.q->facts, expected.installation)) {
            st.failed = true;
            st.q->failed = true;
            end_locked(*st.q, AuthFailure::unavailable);
            return AuthFailure::unavailable;
        }
    }
    const auto result = unit.replace_password_upgrade(proposal, revision, expected);
    if (result == LifecycleWriteResult::staged) {
        st.comparing = true; // RC1 item 3
        return result;
    }
    if (result != LifecycleWriteResult::stale)
        return result; // no comparison credited
    {
        std::lock_guard lock(e.host_mutex()); // RC12: every stale bars success first
        st.q->success_barred = true;
    }
    st.stale = true;
    // RC8: classify by the installation facts read in this transaction (RC16 on a throw).
    AccountSessionRead<StoredInstallationFacts> installation = AccountSessionReadFailure::missing;
    try {
        installation = unit.read_installation(st.s->installation);
    } catch (...) {
        (void)fail();
        throw;
    }
    const auto *facts = std::get_if<StoredInstallationFacts>(&installation);
    if (facts && compare(*facts))
        st.installation_comparing = true; // RC7 item 5: a nonsecret refusal only
    else
        (void)fail(); // HC15 (a)
    return result;
}

AuthResult<Admitted> Completion::finish_auth(ReplyKind kind, OwnedReply reply) {
    if (!on(thread))
        return AuthFailure::wrong_thread;
    if (!live)
        return AuthFailure::invalid_completion;
    const auto e = st.s->engine.lock();
    if (!e)
        return AuthFailure::unavailable;
    {
        std::lock_guard lock(e->host_mutex());
        auto &q = *st.q;
        if (q.state != RequestState::live)
            return AuthFailure::invalid_completion; // once-only (C:214, C:454)
        // RC7 gate: success from a comparing stage (RC1 items 1-3) without a bar; a
        // nonsecret refusal from any installation-comparing stage (items 1-5).
        const bool ok = !st.failed && !q.failed &&
                        (kind == ReplyKind::success ? st.comparing && !q.success_barred
                                                    : st.comparing || st.installation_comparing);
        if (!ok) {
            end_locked(q, AuthFailure::invalid_completion);
            return AuthFailure::invalid_completion;
        }
        if (e->host_stopping()) { // C:444: consume a pending stop first
            end_locked(q, AuthFailure::stopping);
            return AuthFailure::stopping;
        }
        // The once-only claim, kept even if the handoff fails (C:454-455).
        end_locked(q, std::nullopt, RequestState::finished);
    }
    // RC4: the reply is reserved here and handed off after complete and this completion
    // return, through the shipped ResponseLease path, capped by Q's lease (RC14).
    const auto result = st.handle->finish(std::move(reply));
    if (std::holds_alternative<Admitted>(result))
        return Admitted{};
    if (const auto *f = std::get_if<Failure>(&result))
        return from_host(*f);
    return AuthFailure::unavailable;
}
AuthResult<std::uint64_t> Completion::try_stage(StageKind k, std::span<const std::byte> payload) {
    if (!on(thread))
        return AuthFailure::wrong_thread;
    const auto kind = static_cast<std::size_t>(k);
    if (kind >= 6 || !st.s->purposes.at(st.q->purpose).kinds[kind])
        return AuthFailure::unavailable; // RC20, before every other check
    if (!live)
        return AuthFailure::invalid_completion;
    return post_stage(st.s, st.q, k, payload);
}

// ---- API-014 (#603): guarded enrollment and recovery (GE, guarded-enrollment-recovery-v1
// revision 3). M3 and M7-M9 run through the same shared core here (stage pairs, guards,
// allowlist, key checks, F5); their stage-table work and settlement are #1281's. ----

enum class Route : std::uint8_t { network, console, none };
// GE §2 allowlist (M1-M10) and G6 stage pairs, one row per compiled purpose. `reads` are the
// selection reads (reread at the final stage), `writes` the final-stage mutations, by P-row
// letter; M3 adds d only when the original selection has a username.
struct GuardedRow {
    int m;
    GuardedStage select, final;
    std::string_view reads, writes;
    Route route;
};
const GuardedRow *guarded_row(GuardedPurpose p) {
    using P = GuardedPurpose;
    using S = GuardedStage;
    static constexpr GuardedRow enrollment{
        1, S::select_enrollment, S::commit_enrollment, "acdepr", "ICDEPRL", Route::network};
    static constexpr GuardedRow invitation{
        2, S::select_enrollment, S::commit_enrollment, "acdepr", "ICDEPRL", Route::network};
    static constexpr GuardedRow reset{3,      S::select_recovery, S::commit_reset, "acpr",
                                      "ACRL", Route::network};
    static constexpr GuardedRow setup{4,    S::select_issue, S::commit_issue, "e",
                                      "EL", Route::console};
    static constexpr GuardedRow invite{5,    S::select_issue, S::commit_issue, "ep",
                                       "EL", Route::network};
    static constexpr GuardedRow revoke{6,    S::select_issue, S::commit_issue, "ep",
                                       "EL", Route::network};
    static constexpr GuardedRow offer{7,    S::select_issue, S::commit_issue, "apr",
                                      "RL", Route::network};
    static constexpr GuardedRow console_offer{7,    S::select_issue, S::commit_issue, "apr",
                                              "RL", Route::console};
    static constexpr GuardedRow withdraw{8,    S::select_issue, S::commit_issue, "apr",
                                         "RL", Route::network};
    // BY = A (owner, 603.34 (ii) 6): console-only; the network route answers unavailable. The
    // console path is #1281's (with its A01 row), so here both routes answer unavailable.
    static constexpr GuardedRow console_withdraw{8,    S::select_issue, S::commit_issue, "apr",
                                                 "RL", Route::none};
    static constexpr GuardedRow codes{9,    S::select_recovery_set, S::commit_recovery_set, "apr",
                                      "RL", Route::network};
    switch (p) {
    case P::initial_owner:
        return &enrollment;
    case P::invitation_registration:
        return &invitation;
    case P::recovery_code_reset:
    case P::helper_reset:
    case P::console_owner_reset:
        return &reset;
    case P::issue_setup:
        return &setup;
    case P::issue_invitation:
        return &invite;
    case P::issue_helper_reset:
        return &offer;
    case P::issue_console_reset:
        return &console_offer;
    case P::replace_recovery_codes:
        return &codes;
    case P::revoke_invitation:
        return &revoke;
    case P::revoke_helper_reset:
        return &withdraw;
    case P::revoke_console_reset:
        return &console_withdraw;
    }
    return nullptr; // not a compiled purpose (G1)
}
// GE G1/G2/G3: a compiled, registered, unrevoked purpose admitted on its own route.
// [host lock or before serving] reads the revocation flag.
const GuardedRegistration *registered(const State &s, GuardedPurpose p, Route route) {
    const auto *row = guarded_row(p);
    const auto r = s.guarded.find(p);
    if (!row || row->route != route || r == s.guarded.end() || !r->second.dispatcher ||
        r->second.revoked)
        return nullptr;
    return &r->second;
}
constexpr std::size_t token_bytes = 256; // GE §5 "Job input": one code/token of <=256 bytes

// GE G7: a refusal terminally ends the original. With a stage still queued or executing it
// ends once that stage drained (resolve_locked), and that stage still runs its body (S06;
// advisor 603.34 (ii) 2); otherwise it ends now, and its permit, job, unused first-stage
// record, association and request slot drain before the call returns (S01/S02; 603.34 (ii)
// 1). No IO step is needed for either; a record still leaving the engine drains in the sweep.
void end_guarded(State &s, Engine &e, Request &q, AuthFailure cause) {
    std::vector<Freed> freed;
    {
        std::lock_guard lock(e.host_mutex());
        if (q.state == RequestState::live && q.stage_open) {
            if (!q.closing)
                q.closing = cause;
        } else {
            end_locked(q, cause);
            release_work_locked(s, q, freed);
            (void)release_request_locked(s, e, q);
        }
    }
    free_jobs(s, freed);
    e.host_wake();
}

struct GuardedRecord;
// GE G9: the R1 body scope of one guarded stage. Every port call first checks owner, thread,
// nonreentrancy and the original's current gates, then the allowlist; a refusal ends the
// original (G7) and nothing of the stage commits (F4).
struct GuardedExecution final : EnrollmentExecution {
    GuardedRecord &st;
    Engine &e;
    SqliteAccountSessionUnit &unit;
    const SqliteWorkContext &context;
    const std::thread::id thread = std::this_thread::get_id();
    bool live = true, busy = false;
    std::optional<AccessAbsence> witness; // P10's AccessAbsence in this stage (M1/M2, ER37)
    std::optional<std::string> staged;    // P9's staged invitation in this transaction (M5)
    std::shared_ptr<CurrentSessionClock> stage_clock; // 1467.9: this body's stage UTC
    GuardedExecution(GuardedRecord &s, Engine &engine, SqliteAccountSessionUnit &u,
                     const SqliteWorkContext &c)
        : st(s), e(engine), unit(u), context(c) {}
    AuthResult<PortRead<StoredAccountFacts>> read_bound_account() override;
    AuthResult<BoundRead> read_bound_local_credential() override;
    AuthResult<LifecycleWriteResult> insert_bound_account(const StoredAccountFacts &) override;
    AuthResult<LifecycleWriteResult> replace_bound_account(const StoredAccountFacts &,
                                                           const StoredAccountFacts &) override;
    AuthResult<LifecycleWriteResult>
    replace_bound_local_credential(const std::optional<StoredLocalCredential> &,
                                   const StoredLocalCredential &,
                                   const StoredAccountFacts &) override;
    AuthResult<DirectoryAnswer> read_original_binding() override;
    AuthResult<PortWrite> compare_exchange_original_binding(const std::optional<BindingFacts> &,
                                                            const BindingFacts &) override;
    AuthResult<PortRead<EnrollmentControl>> read_enrollment_control() override;
    AuthResult<PortWrite> compare_exchange_enrollment_control(const EnrollmentControl &,
                                                              const ControlTransition &) override;
    AuthResult<PortRead<AccessFacts>> read_bound_access() override;
    AuthResult<PortWrite> install_enrollment_access(const AccessAbsence &,
                                                    const InitialAccess &) override;
    AuthResult<PortRead<RecoveryControl>> read_recovery_control() override;
    AuthResult<PortWrite> compare_exchange_recovery_control(const RecoveryControl &,
                                                            const RecoveryTransition &) override;
    AuthResult<PortWrite> append_security_audit(const AuditEvent &) override;
    std::shared_ptr<CurrentSessionClock> clock() override;

    std::optional<AuthFailure> guard(char port);
    AuthFailure fail();
    const GuardedRow &row() const;
    int m() const { return row().m; }
    const std::string &installation() const;
    std::optional<std::string> target();
    std::string actor() const;
    bool same_roles(std::string_view installation, std::string_view target, std::string_view actor);
    GuardedProducers *producers() const;
    AuthResult<PortWrite> written(PortRead<PortWrite>);
    void observe(std::string_view operation, std::string_view account) const;
};
// The supplied completion's publication scope of one guarded stage (T3; RC4).
struct GuardedCompletionScope final : GuardedCompletion {
    GuardedRecord &st;
    const std::thread::id thread = std::this_thread::get_id();
    bool live = true;
    explicit GuardedCompletionScope(GuardedRecord &s) : st(s) {}
    AuthResult<Admitted> finish_auth(ReplyKind, OwnedReply) override;
    AuthResult<std::uint64_t> try_stage(GuardedStage, std::span<const std::byte>) override;
    AuthResult<Admitted> finish_console(const ConsoleOutput &) override;
};
// One guarded stage (GE G9): one host-internal Engine record forwarding exactly one unit.
struct GuardedRecord final : StageCore {
    std::shared_ptr<GuardedStageDispatcher> d;
    std::shared_ptr<GuardedProducers> producers; // the original purpose's own binding (M10)
    GuardedStage stage{};
    bool final = false;
    // Facts of the body, recorded on the writer's (Qt) owner.
    bool failed = false, comparing = false; // comparing: F5 matched (T3)
    Envelope envelope = Envelope::absent;
    std::optional<OwnedReply> reply;
    QVariant body(SqliteWorkContext) override;
    void complete(SqliteWorkResult) override;
    bool installation_read(SqliteAccountSessionUnit &);
    AuthFailure fail(Engine &);
};

// try_guarded_stage on the handle or in a completion (GE G6, G7, M10).
AuthResult<std::uint64_t> post_guarded(const std::shared_ptr<State> &s,
                                       const std::shared_ptr<Request> &q, GuardedStage g,
                                       std::span<const std::byte> payload) {
    if (!on(s->owner))
        return AuthFailure::wrong_thread;
    if (!q->guarded) // an API-013 original posts only its StageKind stages
        return AuthFailure::unavailable;
    const auto e = s->engine.lock();
    if (!e)
        return AuthFailure::unavailable;
    const auto &row = *guarded_row(*q->guarded);
    std::shared_ptr<GuardedRecord> stage;
    {
        std::lock_guard lock(e->host_mutex());
        // G6: only the purpose's select/final pair, in order; G7: one outstanding writer stage
        // and at most two accepted stages per original. Unknown values are no member.
        const bool select = g == row.select && q->guarded_stages == 0;
        const bool final = g == row.final && q->guarded_stages == 1 && !q->stage_open;
        if ((select || final) && q->state == RequestState::live && !q->closing) {
            const auto &r = s->guarded.at(*q->guarded);
            stage = std::make_shared<GuardedRecord>();
            stage->d = r.dispatcher;
            stage->producers = r.producers;
            stage->stage = g;
            stage->final = final;
        }
    }
    AuthResult<std::uint64_t> posted = AuthFailure::unavailable;
    if (stage)
        posted = post_record(s, q, stage, payload);
    if (std::holds_alternative<std::uint64_t>(posted)) {
        std::lock_guard lock(e->host_mutex());
        ++q->guarded_stages;
        return posted;
    }
    const auto *f = std::get_if<AuthFailure>(&posted);
    const auto cause = f ? *f : AuthFailure::unavailable;
    end_guarded(*s, *e, *q, cause);
    return cause;
}

QVariant GuardedRecord::body(SqliteWorkContext c) {
    const auto e = s->engine.lock();
    if (!e)
        return {};
    {
        // As the API-013 stage (C:248-251): a cancelled, stopped or disconnected original
        // returns before binding, domain or BEGIN.
        std::lock_guard lock(e->host_mutex());
        if (q->state != RequestState::live || q->revoke || e->host_stopping() ||
            !e->peer_live(q->peer))
            return {};
    }
    const auto input = handle->input();
    const auto *view = std::get_if<CommandView>(&input);
    if (!view)
        return {};
    auto session = c.begin();
    try {
        SqliteAccountSessionUnit unit(session, {}, s->store_limits);
        std::optional<OwnedReply> out;
        {
            const StageClockScope stage_utc{std::make_shared<StageClock>(
                session_clock::detail::bind_body(e->clock_binding(), c))};
            const SeamBinding seams(
                session, [&] { return std::shared_ptr<CurrentSessionClock>(stage_utc.clock); },
                s->directory, producers);
            GuardedExecution x(*this, *e, unit, c);
            x.stage_clock = stage_utc.clock;
            envelope = Envelope::abnormal; // until execute returns normally
            out = d->execute(x, GuardedStageView{*q->guarded, stage, id, view->bytes});
            x.live = false; // the facades revoke before F5 and COMMIT (G9)
        }
        if (!out)
            envelope = Envelope::absent;
        else if (out->bytes.size() > s->limits.stage_bytes)
            envelope = Envelope::abnormal;
        else {
            envelope = Envelope::normal;
            reply = std::move(out);
        }
        bool ended;
        {
            std::lock_guard lock(e->host_mutex());
            ended = q->state != RequestState::live;
        }
        // F4, G7: a refused or failed port call, or an original ended meanwhile, commits
        // nothing; every staged change rolls back. Otherwise F5, then COMMIT.
        if (failed || ended || !installation_read(unit)) {
            session.rollback();
            return {};
        }
        session.commit();
        return true;
    } catch (...) {
        (void)session.cleanup();
        throw;
    }
}
// GE F5: after the consumer body, ONE host-only read_installation in the same transaction. The
// first complete facts the original sees (from P2 or F5) are stored once; every later read
// compares with them. A mismatch or a failed read ends the original unavailable.
bool GuardedRecord::installation_read(SqliteAccountSessionUnit &unit) {
    const auto e = s->engine.lock();
    if (!e)
        return false;
    if (s->storage_observer)
        s->storage_observer("read_installation", s->installation, {});
    AccountSessionRead<StoredInstallationFacts> read = AccountSessionReadFailure::missing;
    if (s->installation_fault) // ER39 fault injection (test-only seam), one-shot
        read = *std::exchange(s->installation_fault, std::nullopt);
    else
        try {
            read = unit.read_installation(s->installation);
        } catch (...) {
            (void)fail(*e);
            throw;
        }
    const auto *facts = std::get_if<StoredInstallationFacts>(&read);
    std::lock_guard lock(e->host_mutex());
    if (facts && !q->facts)
        q->facts = *facts;
    if (!facts || !same(*q->facts, *facts)) {
        failed = true;
        end_locked(*q, AuthFailure::unavailable);
        return false;
    }
    comparing = true;
    return true;
}
AuthFailure GuardedRecord::fail(Engine &e) {
    std::lock_guard lock(e.host_mutex());
    failed = true;
    end_locked(*q, AuthFailure::unavailable);
    return AuthFailure::unavailable;
}
void GuardedRecord::complete(SqliteWorkResult w) {
    const auto e = s->engine.lock();
    // HC23, HC45: a duplicate or late result can never settle or complete this record again.
    if (!e || std::exchange(settled, true))
        return;
    const bool committed = w.transaction == TransactionOutcome::committed &&
                           w.error == WorkError::none && w.value.has_value();
    {
        std::lock_guard lock(e->host_mutex());
        q->stage_open = false; // completing: the next G6 stage may be posted from complete
        if (!committed) {      // G7: any failure, known rollback included, ends the original
            failed = true;
            end_locked(*q, AuthFailure::unavailable);
        }
    }
    // T6: settle once with the actual outcome, regardless of cancellation.
    bool threw = false;
    try {
        d->settle(GuardedSettlementView{stage, id, w.transaction, w.error, envelope});
    } catch (...) {
        threw = true;
        std::lock_guard lock(e->host_mutex());
        revoke_guarded_locked(*s, *q->guarded);
    }
    bool run = committed && envelope == Envelope::normal && !threw && !failed;
    if (run) {
        // Fresh completion checks; a refused original that is only draining runs no complete.
        e->consume_host_stop();
        const bool is_current = current(*s, *q);
        const auto now = sample_qt(*s, *e);
        std::lock_guard lock(e->host_mutex());
        run = !gates_locked(*s, *e, *q, is_current, now) && !q->closing;
    }
    if (run) {
        GuardedCompletionScope c(*this);
        const std::span<const std::byte> bytes =
            reply ? std::span<const std::byte>(reply->bytes) : std::span<const std::byte>{};
        try {
            d->complete(c, GuardedResultView{stage, id, bytes});
        } catch (...) {
            c.live = false; // a throwing complete loses its publication
            std::lock_guard lock(e->host_mutex());
            revoke_guarded_locked(*s, *q->guarded);
            resolve_locked(*e);
            throw;
        }
        c.live = false;
    }
    std::lock_guard lock(e->host_mutex());
    resolve_locked(*e);
}

AuthResult<Admitted> GuardedCompletionScope::finish_auth(ReplyKind, OwnedReply reply) {
    if (!on(thread))
        return AuthFailure::wrong_thread;
    if (!live)
        return AuthFailure::invalid_completion;
    const auto e = st.s->engine.lock();
    if (!e)
        return AuthFailure::unavailable;
    {
        std::lock_guard lock(e->host_mutex());
        auto &q = *st.q;
        if (q.state != RequestState::live)
            return AuthFailure::invalid_completion; // once only
        if (q.console) {
            // G4/T3, identity C6: console output leaves only through finish_console into its
            // own invocation's sink; finish_auth publishes nothing for a console original.
            end_locked(q, AuthFailure::unavailable);
            return AuthFailure::unavailable;
        }
        // T3: only the final comparing stage of the original publishes, once.
        if (!st.final || !st.comparing || st.failed) {
            end_locked(q, AuthFailure::invalid_completion);
            return AuthFailure::invalid_completion;
        }
        if (e->host_stopping()) {
            end_locked(q, AuthFailure::stopping);
            return AuthFailure::stopping;
        }
        end_locked(q, std::nullopt, RequestState::finished);
    }
    const auto result = st.handle->finish(std::move(reply));
    if (std::holds_alternative<Admitted>(result))
        return Admitted{};
    if (const auto *f = std::get_if<Failure>(&result))
        return from_host(*f);
    return AuthFailure::unavailable;
}
AuthResult<std::uint64_t> GuardedCompletionScope::try_stage(GuardedStage g,
                                                            std::span<const std::byte> payload) {
    if (!on(thread))
        return AuthFailure::wrong_thread;
    if (!live)
        return AuthFailure::invalid_completion;
    return post_guarded(st.s, st.q, g, payload);
}

// identity C6 (#245): the console counterpart of finish_auth. It ends a console original
// finished and writes its output once into the invocation's sink, outside the host lock and
// with no transport handoff. A setup code needs the final comparing stage; `owner_exists` any
// comparing stage. A network original, a lost invocation or a missing sink is unavailable.
AuthResult<Admitted> GuardedCompletionScope::finish_console(const ConsoleOutput &out) {
    if (!on(thread))
        return AuthFailure::wrong_thread;
    if (!live)
        return AuthFailure::invalid_completion;
    const auto e = st.s->engine.lock();
    if (!e)
        return AuthFailure::unavailable;
    std::shared_ptr<ConsoleSink> sink;
    {
        std::lock_guard lock(e->host_mutex());
        auto &q = *st.q;
        if (q.state != RequestState::live)
            return AuthFailure::invalid_completion; // once only
        if (!q.console)
            return AuthFailure::unavailable;
        const bool setup = out.kind == ConsoleOutput::Kind::setup_code;
        const bool known = setup || out.kind == ConsoleOutput::Kind::owner_exists;
        if (!known || !st.comparing || st.failed || (setup && !st.final)) {
            end_locked(q, AuthFailure::invalid_completion);
            return AuthFailure::invalid_completion;
        }
        if (e->host_stopping()) {
            end_locked(q, AuthFailure::stopping);
            return AuthFailure::stopping;
        }
        if (!q.invocation || !q.invocation->live.load() || !q.invocation->sink ||
            q.invocation->written.exchange(true)) {
            end_locked(q, AuthFailure::unavailable);
            return AuthFailure::unavailable;
        }
        sink = q.invocation->sink;
        end_locked(q, std::nullopt, RequestState::finished);
    }
    if (!sink->write(out))
        return AuthFailure::unavailable;
    return Admitted{};
}

const GuardedRow &GuardedExecution::row() const { return *guarded_row(*st.q->guarded); }
const std::string &GuardedExecution::installation() const { return st.s->installation; }
// G9: the refusal of a port call ends the original (G7) before anything propagates.
AuthFailure GuardedExecution::fail() { return st.fail(e); }
std::optional<AuthFailure> GuardedExecution::guard(char port) {
    // HC17: foreign thread, re-entry or use after the stage refuse before any access.
    if (!on(thread) || !live || busy)
        return AuthFailure::unavailable;
    const bool is_current = current(*st.s, *st.q);
    const auto now = sample_qt(*st.s, e);
    {
        std::lock_guard lock(e.host_mutex());
        if (auto f = gates_locked(*st.s, e, *st.q, is_current, now))
            return f;
    }
    // M1-M10: selection stages read only their row's reads; final stages also its writes. M3
    // reaches d only with a username in the original selection. Absent: refuse before access.
    const auto &r = row();
    const bool read =
        r.reads.find(port) != std::string_view::npos || (port == 'd' && r.m == 3 && st.q->username);
    if (!(read || (st.final && r.writes.find(port) != std::string_view::npos)))
        return fail();
    return std::nullopt;
}
// G5, P1/P2/P10: the original's bound target; nullopt before it is bound (M3 before r) or
// where the purpose has none.
std::optional<std::string> GuardedExecution::target() {
    const auto &q = *st.q;
    std::optional<std::string> t;
    switch (m()) {
    case 1:
    case 2:
        t = q.candidate; // the newly reserved original identity (P15)
        break;
    case 3: {
        std::lock_guard lock(e.host_mutex());
        t = q.recovery_target; // named by r
        break;
    }
    case 7:
    case 8:
        t = q.target; // the original target
        break;
    case 9:
        t = q.actor; // the current account, which is also the actor
        break;
    default:
        break;
    }
    if (t && t->empty())
        t.reset();
    return t;
}
// G5: the actor account of network M5-M9; none elsewhere.
std::string GuardedExecution::actor() const {
    return m() >= 5 && !st.q->console ? st.q->actor : std::string{};
}
// G9 in M3-M9: the installation, target and actor keys a P9/P13 transition or P14 event carries
// equal the original's installation, bound target (none in M4-M6) and actor (none in M3/M4).
bool GuardedExecution::same_roles(std::string_view i, std::string_view t, std::string_view a) {
    std::string bound;
    if (m() == 3 || m() >= 7) {
        const auto b = target();
        if (!b)
            return false;
        bound = *b;
    }
    return i == installation() && t == bound && a == actor();
}
GuardedProducers *GuardedExecution::producers() const { return st.producers.get(); }
// A producer write: a staged result passes; any other result or a read failure ends the
// original (F4, G7), and a write result is returned unchanged.
AuthResult<PortWrite> GuardedExecution::written(PortRead<PortWrite> w) {
    const auto *x = std::get_if<PortWrite>(&w);
    if (!x)
        return fail();
    if (x->result != LifecycleWriteResult::staged)
        (void)fail();
    return *x;
}
void GuardedExecution::observe(std::string_view operation, std::string_view account) const {
    if (st.s->storage_observer) // test-only seam, reported immediately before the call
        st.s->storage_observer(operation, installation(), account);
}
struct Busy {
    bool &busy;
    explicit Busy(bool &b) : busy(b) { busy = true; }
    ~Busy() { busy = false; }
};

AuthResult<PortRead<StoredAccountFacts>> GuardedExecution::read_bound_account() {
    if (auto f = guard('a'))
        return *f;
    const auto t = target();
    if (!t)
        return fail(); // before its target is bound (G9)
    Busy b(busy);
    observe("read_account", *t);
    return unit.read_account(installation(), *t); // P1: unchanged
}
AuthResult<BoundRead> GuardedExecution::read_bound_local_credential() {
    if (auto f = guard('c'))
        return *f;
    const auto t = target();
    if (!t)
        return fail();
    if (m() == 3 && st.q->username) {
        // P2: with a username in the selection, d must have resolved the same account first.
        std::lock_guard lock(e.host_mutex());
        if (!st.q->entry || st.q->entry->account_ref != *t) {
            st.failed = true;
            end_locked(*st.q, AuthFailure::unavailable);
            return AuthFailure::unavailable;
        }
    }
    Busy b(busy);
    observe("read_local_credential", *t);
    auto read = unit.read_local_credential(installation(), *t);
    if (auto *facts = std::get_if<CompleteLocalCredentialFacts>(&read)) {
        // M1/M2: only `missing` is healthy; a found credential is never adopted (ER37). M3:
        // its installation facts compare with the stored ones (F5's single rule).
        if (m() <= 2)
            return fail();
        {
            std::lock_guard lock(e.host_mutex());
            if (!st.q->facts)
                st.q->facts = facts->installation;
            if (!same(*st.q->facts, facts->installation)) {
                st.failed = true;
                end_locked(*st.q, AuthFailure::unavailable);
                return AuthFailure::unavailable;
            }
        }
        return BoundRead{std::move(*facts)};
    }
    if (std::get<AccountSessionReadFailure>(read) != AccountSessionReadFailure::missing)
        return fail(); // a corrupt or unavailable closure exposes nothing
    return BoundRead{AccountSessionReadFailure::missing}; // no installation read (ER36)
}
AuthResult<LifecycleWriteResult>
GuardedExecution::insert_bound_account(const StoredAccountFacts &new_account) {
    if (auto f = guard('I'))
        return *f;
    // P3, G9: the host adapter fills both keys; a consumer value ends the original.
    if (!new_account.current.installation_ref.empty() || !new_account.current.account_ref.empty())
        return fail();
    auto a = new_account;
    a.current.installation_ref = installation();
    a.current.account_ref = *st.q->candidate;
    Busy b(busy);
    observe("insert_account", a.current.account_ref);
    const auto result = unit.insert_account(a);
    if (result != LifecycleWriteResult::staged)
        (void)fail(); // a collision is never adopted (ER37); nothing commits (F4)
    return result;
}
AuthResult<LifecycleWriteResult>
GuardedExecution::replace_bound_account(const StoredAccountFacts &expected,
                                        const StoredAccountFacts &replacement) {
    if (auto f = guard('A'))
        return *f;
    // G9 M3: the target account key it passes equals the bound target; storage checks the rest.
    const auto t = target();
    if (!t || expected.current.account_ref != *t || replacement.current.account_ref != *t)
        return fail();
    Busy b(busy);
    observe("replace_account", *t);
    const auto result = unit.replace_account(expected, replacement); // P4: unchanged
    if (result != LifecycleWriteResult::staged)
        (void)fail();
    return result;
}
AuthResult<LifecycleWriteResult> GuardedExecution::replace_bound_local_credential(
    const std::optional<StoredLocalCredential> &expected, const StoredLocalCredential &next,
    const StoredAccountFacts &account) {
    if (auto f = guard('C'))
        return *f;
    auto n = next;
    auto a = account;
    if (m() <= 2) {
        // P5 M1/M2: the host adapter fills the keys of `next` and `account` from P3's binding.
        if (!n.installation_ref.empty() || !n.credential.account_ref.empty() ||
            !a.current.installation_ref.empty() || !a.current.account_ref.empty())
            return fail();
        n.installation_ref = a.current.installation_ref = installation();
        n.credential.account_ref = a.current.account_ref = *st.q->candidate;
    } else {
        // G9 M3: every target account key it passes equals the bound target.
        const auto t = target();
        if (!t || n.credential.account_ref != *t || a.current.account_ref != *t ||
            (expected && expected->credential.account_ref != *t))
            return fail();
    }
    // P5's fourth argument: the original's STORED installation facts, never a new read.
    std::optional<StoredInstallationFacts> stored;
    {
        std::lock_guard lock(e.host_mutex());
        stored = st.q->facts;
    }
    if (!stored)
        return fail();
    Busy b(busy);
    observe("replace_local_credential", n.credential.account_ref);
    const auto result = unit.replace_local_credential(expected, n, a, *stored);
    if (result != LifecycleWriteResult::staged)
        (void)fail(); // stale is returned unchanged; nothing commits (F4, ER40)
    return result;
}
AuthResult<DirectoryAnswer> GuardedExecution::read_original_binding() {
    if (auto f = guard('d'))
        return *f;
    const auto port = st.s->directory;
    // P6: the original username is the directory key; a missing producer is unavailable
    // before any lookup (C:358, ER06).
    if (!st.q->username || !port)
        return fail();
    Busy b(busy);
    auto answer = port->resolve(installation(), *st.q->username);
    if (const auto *entry = std::get_if<DirectoryEntry>(&answer)) {
        std::lock_guard lock(e.host_mutex());
        if (!st.q->entry)
            st.q->entry = *entry;
        // P6: a found entry equals the first found entry exactly; M3: d and r name the same
        // account (P2, ER38).
        const auto &named = st.q->recovery_target;
        if (!same(*st.q->entry, *entry) ||
            (m() == 3 && named && !named->empty() && *named != entry->account_ref)) {
            st.failed = true;
            end_locked(*st.q, AuthFailure::unavailable);
            return AuthFailure::unavailable;
        }
    }
    return answer;
}
AuthResult<PortWrite>
GuardedExecution::compare_exchange_original_binding(const std::optional<BindingFacts> &expected,
                                                    const BindingFacts &replacement) {
    if (auto f = guard('D'))
        return *f;
    // P7, G9: the adapter fills the installation, the original directory key (from the private
    // selection) and the reserved account key; a consumer value ends the original.
    auto *p = producers();
    if (!p || !replacement.installation_ref.empty() || !replacement.original_key.empty() ||
        !replacement.account_ref.empty() || !st.q->username)
        return fail();
    auto r = replacement;
    r.installation_ref = installation();
    r.original_key = *st.q->username;
    r.account_ref = *st.q->candidate;
    Busy b(busy);
    return written(p->compare_exchange_binding(expected, r));
}
AuthResult<PortRead<EnrollmentControl>> GuardedExecution::read_enrollment_control() {
    if (auto f = guard('e'))
        return *f;
    auto *p = producers();
    if (!p)
        return fail();
    Busy b(busy);
    return p->read_enrollment_control(installation(), st.q->selection); // P8
}
AuthResult<PortWrite>
GuardedExecution::compare_exchange_enrollment_control(const EnrollmentControl &expected,
                                                      const ControlTransition &transition) {
    if (auto f = guard('E'))
        return *f;
    auto *p = producers();
    if (!p)
        return fail();
    auto t = transition;
    if (m() <= 2) { // G9 M1/M2: host-filled installation and reserved account
        if (!t.installation_ref.empty() || !t.target_account_ref.empty())
            return fail();
        t.installation_ref = installation();
        t.target_account_ref = *st.q->candidate;
    } else if (!same_roles(t.installation_ref, t.target_account_ref, t.actor_account_ref))
        return fail();
    Busy b(busy);
    auto w = p->compare_exchange_enrollment_control(expected, t); // P9
    if (const auto *x = std::get_if<PortWrite>(&w);
        x && x->result == LifecycleWriteResult::staged && m() == 5)
        staged = x->staged_ref; // the invitation staged in this transaction (P14 M5)
    return written(std::move(w));
}
AuthResult<PortRead<AccessFacts>> GuardedExecution::read_bound_access() {
    if (auto f = guard('p'))
        return *f;
    auto *p = producers();
    // P10's bound accounts (G5): M5/M6 the actor is P10's target; otherwise the bound target.
    const auto t = m() == 5 || m() == 6 ? std::optional(actor()) : target();
    if (!p || !t || t->empty())
        return fail();
    Busy b(busy);
    auto answer = p->read_access(installation(), *t, actor());
    if (const auto *facts = std::get_if<AccessFacts>(&answer); facts && m() <= 2)
        witness = facts->absence; // ER37: only a successful answer carries a witness
    return answer;
}
AuthResult<PortWrite> GuardedExecution::install_enrollment_access(const AccessAbsence &expected,
                                                                  const InitialAccess &access) {
    if (auto f = guard('P'))
        return *f;
    auto *p = producers();
    // P11: `expected` is P10's witness from this stage; without one P11 is not called (ER37).
    // G9: the adapter fills the installation and reserved account keys.
    if (!p || !witness || witness->installation_ref != expected.installation_ref ||
        witness->account_ref != expected.account_ref ||
        witness->revision_ref != expected.revision_ref || !access.installation_ref.empty() ||
        !access.account_ref.empty())
        return fail();
    auto a = access;
    a.installation_ref = installation();
    a.account_ref = *st.q->candidate;
    Busy b(busy);
    return written(p->install_access(expected, a));
}
AuthResult<PortRead<RecoveryControl>> GuardedExecution::read_recovery_control() {
    if (auto f = guard('r'))
        return *f;
    auto *p = producers(); // purpose-bound (M10, G11): never another purpose's binding
    if (!p)
        return fail();
    Busy b(busy);
    auto answer = p->read_recovery_control(installation(), st.q->selection); // P12
    if (const auto *c = std::get_if<RecoveryControl>(&answer); c && m() == 3) {
        // G5, M3: r names the target once; a later answer cannot rebind it, and d (if
        // resolved) names the same account (P2, ER38).
        std::lock_guard lock(e.host_mutex());
        auto &bound = st.q->recovery_target;
        if (!bound)
            bound = c->target_account_ref;
        if (*bound != c->target_account_ref ||
            (st.q->entry && st.q->entry->account_ref != *bound)) {
            st.failed = true;
            end_locked(*st.q, AuthFailure::unavailable);
            return AuthFailure::unavailable;
        }
    }
    return answer;
}
AuthResult<PortWrite>
GuardedExecution::compare_exchange_recovery_control(const RecoveryControl &expected,
                                                    const RecoveryTransition &transition) {
    if (auto f = guard('R'))
        return *f;
    auto *p = producers();
    if (!p)
        return fail();
    auto t = transition;
    if (m() <= 2) { // G9 M1/M2: host-filled installation and reserved account
        if (!t.installation_ref.empty() || !t.target_account_ref.empty())
            return fail();
        t.installation_ref = installation();
        t.target_account_ref = *st.q->candidate;
    } else if (!same_roles(t.installation_ref, t.target_account_ref, t.actor_account_ref))
        return fail();
    Busy b(busy);
    return written(p->compare_exchange_recovery_control(expected, t)); // P13
}
AuthResult<PortWrite> GuardedExecution::append_security_audit(const AuditEvent &event) {
    if (auto f = guard('L'))
        return *f;
    auto *p = producers();
    if (!p)
        return fail();
    auto a = event;
    if (m() <= 2) { // G9 M1/M2: host-filled installation and reserved account
        if (!a.installation_ref.empty() || !a.target_account_ref.empty())
            return fail();
        a.installation_ref = installation();
        a.target_account_ref = *st.q->candidate;
    } else if (!same_roles(a.installation_ref, a.target_account_ref, a.actor_account_ref) ||
               // P14 M5: the subject is P9's invitation staged in this transaction.
               (m() == 5 && (!staged || staged->empty() || a.subject_ref != *staged)))
        return fail();
    Busy b(busy);
    return written(p->append_audit(a)); // P14
}
std::shared_ptr<CurrentSessionClock> GuardedExecution::clock() {
    // G8, R2: the SAME SESSION-009 binding; inert outside this execution.
    // 1467.9: through the body's one stage UTC.
    if (!on(thread) || !live || busy)
        return session_clock::detail::bind_body(nullptr, context);
    if (stage_clock)
        return stage_clock;
    return session_clock::detail::bind_body(e.clock_binding(), context);
}

// Route 1-A (#1129; rebase part 2 §R4 step 3): one IO reservation of this host: the permit,
// the request and first-stage records with their control charge, and the guarded job of
// max(length, 1) bytes; a guarded route's reservation (#1266) adds the code/token region of
// max(token_length, 1) bytes. Destroyed unadopted, on any thread, it gives all of them back
// and wipes and frees every region whole (C:482, C:486); admission's adoption takes them.
struct Reservation final : si::AuthReservation {
    std::weak_ptr<State> state;
    unsigned char *job = nullptr; // null once Q adopted it
    std::size_t length = 0;
    unsigned char *code = nullptr; // #1266: the code/token, guarded only; null once adopted
    std::size_t code_length = 0;
    std::span<std::byte> password() noexcept override {
        return {reinterpret_cast<std::byte *>(job), job ? length : 0};
    }
    std::span<std::byte> token() noexcept override {
        return {reinterpret_cast<std::byte *>(code), code ? code_length : 0};
    }
    ~Reservation() override {
        if (!job)
            return;
        const auto s = state.lock();
        const auto e = s ? s->engine.lock() : nullptr;
        if (e) {
            std::lock_guard lock(e->host_mutex());
            --s->requests;
            --s->stage_records;
            e->release_control_locked(2 * s->limits.control_bytes);
            s->permit = false;
            ++s->permit_releases;
            --s->jobs;
        }
        const Freed first{job, std::max<std::size_t>(length, 1), nullptr};
        const auto freed =
            code ? std::vector<Freed>{first, {code, std::max<std::size_t>(code_length, 1), nullptr}}
                 : std::vector<Freed>{first};
        if (s)
            free_jobs(*s, freed);
        else
            for (const auto &f : freed) {
                sodium_memzero(f.bytes, f.capacity);
                sodium_free(f.bytes);
            }
        if (e)
            e->host_wake();
    }
};
// The host's reservation port (§R4 step 3). reserve runs on the peer's IO owner: one step
// under the host lock that checks in the order of the Qt step's list (rebase part 3 §R5
// items 6, 11, 17-20) and refuses with nothing reserved, or reserves everything at once.
struct ReservationPort final : si::AuthReservationPort {
    std::weak_ptr<State> state;
    si::AuthReserved reserve(std::size_t length) noexcept override {
        return reserve_both(length, std::nullopt);
    }
    // #1266: a guarded route's job, with its code/token region in the same locked step;
    // a code over 256 bytes is refused (item 11) before any job exists.
    si::AuthReserved reserve_guarded(std::size_t length, std::size_t token) noexcept override {
        return reserve_both(length, token);
    }
    si::AuthReserved reserve_both(std::size_t length, std::optional<std::size_t> token) noexcept {
        using R = si::AuthReservationRefusal;
        const auto s = state.lock();
        const auto e = s ? s->engine.lock() : nullptr;
        if (!e)
            return R::stopping;
        std::unique_ptr<Reservation> r;
        try {
            r = std::make_unique<Reservation>();
        } catch (...) {
            return R::allocation;
        }
        {
            std::lock_guard lock(e->host_mutex());
            if (s->closed || e->host_stopping())
                return R::stopping;
            if (length > s->limits.password_bytes)
                return R::password_size; // C:486: before any job exists
            if (token && *token > token_bytes)
                return R::token_size; // GE §5, §R5 item 11: before any job exists
            if (s->requests >= s->limits.requests)
                return R::requests; // C:73
            if (s->permit)
                return R::busy; // C:79, C:285: one permit, zero waiting jobs
            if (s->stage_records >= s->limits.stage_records)
                return R::stage_records; // the first-stage record (R:242)
            r->job = static_cast<unsigned char *>(sodium_malloc(std::max<std::size_t>(length, 1)));
            if (!r->job)
                return R::allocation; // C:486: guarded, locked; after the permit
            if (token) {
                r->code =
                    static_cast<unsigned char *>(sodium_malloc(std::max<std::size_t>(*token, 1)));
                if (!r->code) {
                    sodium_free(std::exchange(r->job, nullptr)); // untouched: nothing to wipe
                    return R::allocation;
                }
                r->code_length = *token;
            }
            ++s->requests;
            ++s->stage_records;
            // C:78: the request record and its first-stage record (advisor 1129.5).
            e->charge_control_locked(2 * s->limits.control_bytes);
            s->permit = true;
            ++s->permit_acquisitions;
            ++s->jobs;
        }
        r->state = s;
        r->length = length;
        return std::unique_ptr<si::AuthReservation>(std::move(r));
    }
};
// try_begin_auth's gates inside the latch section (R:237-243, RC15). check() and commit()
// run under the host lock; everything they touch is prepared before the section. With an IO
// reservation (route 1-A) the port already took the requests, records, permit and job, so
// their checks are not repeated; a refusal the port recorded is returned at its check's
// place (rebase part 3 §R5 items 6, 17-20; item 11 is in `pre`). API-014's guarded
// originals use the same step (advisor 603.33); an M1/M2 original adds P15 last.
struct Admission final : api_host::detail::AuthAdmissionStep {
    State &s;
    Engine &e;
    std::shared_ptr<Request> q;
    std::optional<AuthFailure> pre, refusal;
    std::size_t job_bytes = 1;
    unsigned char *job = nullptr;
    Reservation *reserved = nullptr;                    // this host's IO reservation
    std::optional<si::AuthReservationRefusal> recorded; // the port's refusal
    bool p15 = false; // GE P15: an M1/M2 original binds one candidate account key
    Admission(State &state, Engine &engine, std::shared_ptr<Request> request)
        : s(state), e(engine), q(std::move(request)) {}
    bool check(bool stopping, bool storage_active, bool room) noexcept override {
        using R = si::AuthReservationRefusal;
        const bool io = reserved || recorded; // the port's checks replace items 17-20
        if (stopping || recorded == R::stopping)
            refusal = AuthFailure::stopping;
        else if (pre)
            refusal = pre;
        else if (!storage_active)
            refusal = AuthFailure::unavailable;
        else if (!room || s.next_request == never ||
                 (io ? recorded == R::requests : s.requests >= s.limits.requests))
            refusal = AuthFailure::resource_limit; // C:73, HC42 within associations/per_peer
        else if (io ? recorded == R::busy : s.permit)
            refusal = AuthFailure::busy; // C:79: one permit, zero waiting jobs
        else if (io ? recorded == R::stage_records : s.stage_records >= s.limits.stage_records)
            refusal = AuthFailure::resource_limit; // the first-stage record (R:242)
        else if (io ? recorded.has_value()
                    : !(job = static_cast<unsigned char *>(sodium_malloc(job_bytes))))
            refusal = AuthFailure::resource_limit; // C:486: guarded, locked; after the permit
        else if (p15)
            candidate();
        return !refusal;
    }
    // GE P15 (G2, G5; advisor 603.34 (ii) 3): once per M1/M2 original, during this synchronous
    // admission, after every other admission check passed, under the host lock. P15 is a
    // trusted ACCESS-001 producer: it must not call back into the host (this lock is held) and
    // makes no storage, network or worker call (G9). Any answer other than a candidate, an
    // unbound P15 included, refuses unavailable; the job allocated above is freed unused.
    void candidate() noexcept {
        try {
            if (s.candidate_keys) {
                const auto answer = s.candidate_keys->next_candidate_account_key();
                const auto *read = std::get_if<PortRead<CandidateAccountKey>>(&answer);
                if (const auto *key = read ? std::get_if<CandidateAccountKey>(read) : nullptr) {
                    q->candidate = key->account_ref;
                    return;
                }
            }
        } catch (...) {
        }
        refusal = AuthFailure::unavailable;
        if (!reserved)
            sodium_free(std::exchange(job, nullptr));
    }
    void commit() noexcept override {
        if (reserved) {
            // The IO reservation becomes Q's: its permit acquisition and control charge were
            // counted on IO, and adoption counts neither again (advisor 1129.5).
            job = std::exchange(reserved->job, nullptr);
            q->token = std::exchange(reserved->code, nullptr); // #1266: with its job
            q->token_length = reserved->code_length;
        } else {
            ++s.requests;
            ++s.stage_records;
            // E1 (C:78, R:242-243): the request record and its first-stage record, in this one
            // locked commit; a refusal never reaches here (R:243 "Any refusal reserves
            // nothing").
            e.charge_control_locked(2 * s.limits.control_bytes);
            s.permit = true;
            ++s.permit_acquisitions;
            ++s.jobs;
        }
        q->id = ++s.next_request;
        q->permit = true;
        q->job = job;
        s.live.push_back(q); // capacity reserved before the section
    }
};
// try_begin_auth's one synchronized admission step (R5 with RC15), shared with API-014's
// network originals (GE G2; advisor 603.33: the same route 1-A reservation adoption and the
// SESSION-012 budget check at G4). `guarded` selects the guarded registration and simulated
// input, the code/token size check and, for M1/M2, P15 last (G5). The caller has checked the
// thread and opened the token (only AuthHost may); it returns the admitted Q or the refusal.
AuthResult<std::shared_ptr<Request>>
admit_network(const std::shared_ptr<State> &s, const si::Handoff &handoff,
              std::optional<PeerLease> lease, api_host::detail::PeerRef peer,
              std::optional<FirstRead> read, AuthPurpose purpose,
              std::optional<GuardedPurpose> guarded) {
    // Route 1-A (#1129): the IO step's job or the port's refusal, taken once (§R4 step 5).
    // `reserved` is declared before every other local, so on any return that did not adopt
    // it, it is destroyed last and before the caller resumes: the job is wiped and freed and
    // the reservation released (§R5 "Reserves nothing"). A job of another port, or of the
    // other kind (a guarded route's job at login or the reverse, #1266), is no reservation of
    // this admission; it is dropped (released by its own port) and counts as none (item 9).
    auto taken = handoff.job.take();
    std::unique_ptr<Reservation> reserved;
    std::optional<si::AuthReservationRefusal> recorded;
    const bool kind = taken && (taken->kind == si::AuthJobKind::guarded) == guarded.has_value();
    if (taken && taken->job) {
        auto *own = dynamic_cast<Reservation *>(taken->job.get());
        if (kind && own && own->state.lock() == s) {
            (void)taken->job.release();
            reserved.reset(own);
        }
    } else if (taken && kind)
        recorded = taken->refusal;
    const bool hooked = taken.has_value();
    const auto e = s->engine.lock();
    if (!e || !s->host || !lease || !peer)
        return AuthFailure::unavailable;
    auto q = std::make_shared<Request>(std::move(lease));
    q->peer = std::move(peer);
    q->purpose = purpose;
    Admission step(*s, *e, q);
    // The Qt-owned facts of the step, in R:237-243's order; the first refusal is applied in
    // the section after the ordered and live checks, so nothing is reserved before it.
    const auto &pin = handoff.provenance.pin;
    bool known;
    if (guarded)
        known = registered(*s, *guarded, Route::network) != nullptr; // GE G1-G3
    else {
        const auto r = s->purposes.find(purpose);
        known = r != s->purposes.end() && r->second.dispatcher && !r->second.revoked;
    }
    const auto &producer = guarded ? s->guarded_input : s->producer;
    std::optional<ProducedInput> input;
    if (!(s->policy && pin && s->policy->is_current(pin) && s->policy->acquire() == pin))
        step.pre = AuthFailure::unavailable; // R4: current and not suspended
    else if (!known)
        step.pre = AuthFailure::unavailable; // C:154-155: missing registration
    else if (hooked ? !reserved && !recorded : !producer || !(input = producer(handoff)))
        step.pre = AuthFailure::unavailable; // §R5 item 9: no reserved job (R4 interim)
    else if (!s->budget && !s->edge)
        step.pre = AuthFailure::unavailable; // G4: no transport budget registered
    else if (recorded == si::AuthReservationRefusal::password_size ||
             recorded == si::AuthReservationRefusal::token_size ||
             (input && input->password.size() > s->limits.password_bytes) ||
             (guarded && input && input->token.size() > token_bytes))
        step.pre = AuthFailure::resource_limit; // C:486, GE §5: before any job copy
    if (!step.pre) {
        // The simulated budget (API-013 seam) or T = min(D, R, H) of the registered producer.
        const auto edge = s->budget ? s->budget() : transport_deadline(*s->edge, handoff, read);
        const auto now = sample_qt(*s, *e);
        if (!edge)
            step.pre = AuthFailure::unavailable; // C:81: unknown budget
        else if (!now || s->limits.margin_ms > never / 1000000)
            step.pre = AuthFailure::elapsed_unavailable; // HC06: overflow refuses, checked first
        else if (*edge <= *now || *edge - *now <= s->limits.margin_ms * 1000000)
            step.pre = AuthFailure::expired; // C:128-129: <= margin refuses
        else {
            const auto lease_end = after(*now, s->limits.lease_ms);
            const auto pipeline = after(*now, s->limits.pipeline_ms);
            if (!lease_end || !pipeline)
                step.pre = AuthFailure::elapsed_unavailable; // HC06: overflow refuses
            else {
                // C:80-81: lease = min(admission + 12000, edge - margin); pipeline clipped.
                q->lease_deadline = std::min(*lease_end, *edge - s->limits.margin_ms * 1000000);
                q->pipeline_deadline = std::min(*pipeline, q->lease_deadline);
            }
        }
    }
    if (!step.pre) {
        q->pin = pin;
        if (input) {
            q->selection = input->selection;
            step.job_bytes = std::max<std::size_t>(input->password.size(), 1);
        } else {
            q->selection = std::move(taken->selection);
            step.reserved = reserved.get();
            step.recorded = recorded;
            if (reserved)
                q->job_length = reserved->length;
        }
        if (guarded) {
            // GE G5: the original's private binding, fixed here; M1/M2 add P15, last. An IO
            // job (#1266, M1) carries its username; it has no actor or target.
            q->guarded = guarded;
            if (input) {
                q->username = input->username;
                q->actor = input->actor;
                q->target = input->target;
            } else
                q->username = std::move(taken->username);
            step.p15 = guarded_row(*guarded)->m <= 2;
        }
        auto c = std::make_shared<ElapsedControl>();
        c->state = s;
        c->request = q;
        c->qt = e->owner_thread_serial();
        c->io = e->peer_owner_serial(q->peer);
        q->elapsed = std::move(c);
    }
    s->live.reserve(s->live.size() + 1);
    const auto result = api_host::detail::latch_auth_submission(*s->host, *q->lease, &step);
    const auto wipe = [&] {
        if (input && !input->password.empty())
            sodium_memzero(input->password.data(), input->password.size());
        // GE §5: the code/token is checked for size only and never retained (#1266).
        if (input && !input->token.empty())
            sodium_memzero(input->token.data(), input->token.size());
    };
    switch (result) {
    case api_host::detail::AuthSubmission::admitted:
        break;
    case api_host::detail::AuthSubmission::ordered_peer:
        wipe();
        return AuthFailure::ordered_peer;
    case api_host::detail::AuthSubmission::disconnected:
        wipe();
        return AuthFailure::disconnected;
    case api_host::detail::AuthSubmission::wrong_thread:
        wipe();
        return AuthFailure::wrong_thread;
    case api_host::detail::AuthSubmission::refused:
        wipe();
        return step.refusal.value_or(AuthFailure::unavailable);
    }
    // Only after the reservation: the one job copy (C:289, C:486). The job is Q's alone. An
    // adopted IO job already holds pass 2's bytes and needs no copy.
    if (input) {
        q->job_length = input->password.size();
        if (q->job_length)
            std::memcpy(q->job, input->password.data(), q->job_length);
        wipe();
    }
    return q;
}
// GE G3/G4: a console original's admission, the console counterpart of the latch section.
// It takes a request slot, the first-stage record and the permit (as a network original,
// ER34), and no association: its peer is a host-private local peer with no IO owner. Its
// lease and pipeline run from admission without a transport budget. Qt owner.
AuthResult<std::shared_ptr<Request>>
admit_console(const std::shared_ptr<State> &s, const std::shared_ptr<ConsoleInvocation> &invocation,
              GuardedPurpose purpose) {
    const auto e = s->engine.lock();
    if (!e || !s->host || !registered(*s, purpose, Route::console))
        return AuthFailure::unavailable; // GE G1, G3: a console purpose, registered
    auto peer = e->local_peer();
    if (!peer)
        return AuthFailure::resource_limit;
    auto q = std::make_shared<Request>(std::nullopt);
    q->peer = std::move(peer);
    q->guarded = purpose;
    q->console = true;
    q->invocation = invocation;
    const auto now = sample_qt(*s, *e);
    const auto lease_end = now ? after(*now, s->limits.lease_ms) : std::nullopt;
    const auto pipeline = now ? after(*now, s->limits.pipeline_ms) : std::nullopt;
    if (!lease_end || !pipeline)
        return AuthFailure::elapsed_unavailable;
    q->lease_deadline = *lease_end;
    q->pipeline_deadline = std::min(*pipeline, *lease_end);
    auto c = std::make_shared<ElapsedControl>();
    c->state = s;
    c->request = q;
    c->qt = e->owner_thread_serial();
    c->io = e->peer_owner_serial(q->peer); // 0: no IO owner
    q->elapsed = std::move(c);
    Admission step(*s, *e, q);
    s->live.reserve(s->live.size() + 1);
    {
        std::lock_guard lock(e->host_mutex());
        if (!step.check(e->host_stopping(), e->storage_active_locked(), true))
            return step.refusal.value_or(AuthFailure::unavailable);
        step.commit();
    }
    return q;
}
} // namespace

detail::Request::~Request() {
    if (token) { // #1266: the code/token, whole, before its job's floors retire
        sodium_memzero(token, std::max<std::size_t>(token_length, 1));
        sodium_free(token);
    }
    if (job) {
        sodium_memzero(job, std::max<std::size_t>(job_length, 1));
        sodium_free(job);
        if (elapsed)
            retire_floors(*elapsed);
    }
}
void detail::State::turn() noexcept {
    try {
        const auto e = engine.lock();
        if (!e)
            return;
        std::vector<std::shared_ptr<Request>> all;
        {
            std::lock_guard lock(e->host_mutex());
            all = live;
        }
        if (all.empty())
            return;
        // Qt-only facts before the section: each Pin's currency and one elapsed read.
        std::vector<char> currents(all.size());
        for (std::size_t i = 0; i < all.size(); ++i)
            currents[i] = current(*this, *all[i]);
        const auto now = sample_qt(*this, *e);
        std::vector<Freed> freed;
        std::vector<std::function<void()>> ended; // #1280: on_ended hooks, run after the section
        bool released = false;
        {
            std::lock_guard lock(e->host_mutex());
            for (std::size_t i = 0; i < all.size(); ++i) {
                auto &q = *all[i];
                // C:215 cancel_auth: disconnect, expiry, stop, policy revocation or an
                // off-Qt reader's elapsed failure close Q (gates_locked ends it).
                if (q.state == RequestState::live)
                    (void)gates_locked(*this, *e, q, currents[i], now);
                if (q.state == RequestState::ended && q.on_ended)
                    ended.push_back(std::exchange(q.on_ended, nullptr));
                release_work_locked(*this, q, freed);
                released = release_request_locked(*this, *e, q) || released;
            }
            std::erase_if(live, [](const auto &q) { return q->released; });
        }
        free_jobs(*this, freed);
        for (const auto &f : ended)
            try {
                f();
            } catch (...) {
            }
        if (released)
            e->host_wake(); // released charges may let cleanup or pending work proceed
    } catch (...) {
    }
}

AuthHost::AuthHost(Host &host, session_policy::Policy &policy, AuthPorts ports)
    : impl_(std::make_unique<Impl>()) {
    auto s = std::make_shared<State>();
    const auto e = api_host::detail::AuthLatchAccess::engine(host);
    s->engine = e;
    s->owner = e->owner_thread();
    s->host = &host;
    s->policy = &policy;
    const auto &o = e->host_options();
    s->limits = o.auth;
    s->store_limits = o.store_limits;
    s->installation = o.installation;
    s->directory = std::move(ports.directory);
    s->lifecycle = std::move(ports.lifecycle); // SESSION-002 Z1: null leaves lifecycle unavailable
    // RC20: each dispatcher's compiled kinds are read once, here, and kept.
    for (auto &[purpose, dispatcher] : ports.dispatchers) {
        Purpose p;
        p.dispatcher = dispatcher;
        if (dispatcher)
            for (const auto k : dispatcher->stage_kinds())
                if (static_cast<std::size_t>(k) < p.kinds.size())
                    p.kinds[static_cast<std::size_t>(k)] = true;
        s->purposes[purpose] = std::move(p);
    }
    if (sodium_init() < 0) // no guarded job allocation is possible: admission refuses
        s->purposes.clear();
    e->bind_auth_turn(s);
    impl_->state = std::move(s);
}
AuthHost::~AuthHost() {
    const auto s = impl_->state;
    const auto e = s->engine.lock();
    if (e) {
        std::lock_guard lock(e->host_mutex());
        s->closed = true; // the reservation port refuses stopping from here on
        for (const auto &q : s->live)
            end_locked(*q, AuthFailure::unavailable);
    }
    // Retained stages, borrows, leases and IO reservations keep the state; they drain through
    // the sweep or give their reservation back when dropped.
    s->host = nullptr;
    s->policy = nullptr;
    s->turn();
    if (e)
        e->host_wake();
}
AuthResult<AuthRequestHandle> AuthHost::try_begin_auth(AuthPeer token, const si::Handoff &handoff,
                                                       AuthPurpose purpose) {
    const auto s = impl_->state;
    if (!on(s->owner))
        return AuthFailure::wrong_thread; // the handle is not touched (§R5 reading 2 scope)
    auto *t = token.impl_.get();
    // SESSION-012 (#606): the token's first-read observation, consumed here once (TB §3).
    auto q = admit_network(
        s, handoff, t ? std::optional(std::move(t->lease)) : std::nullopt, t ? t->peer : nullptr,
        t ? std::exchange(t->first_read, std::nullopt) : std::nullopt, purpose, std::nullopt);
    if (const auto *f = std::get_if<AuthFailure>(&q))
        return *f;
    auto h = std::make_unique<AuthRequestHandle::Impl>();
    h->state = s;
    h->request = std::get<std::shared_ptr<Request>>(q);
    h->owner = s->owner;
    return AuthRequestHandle(std::move(h));
}
AuthHost::AuthHost(Host &host, session_policy::Policy &policy, AuthPorts ports,
                   GuardedPorts guarded)
    : AuthHost(host, policy, std::move(ports)) {
    const auto &s = impl_->state;
    if (sodium_init() < 0) // as above: no guarded job allocation, so nothing is registered
        return;
    // GE G1, G11, M10: each compiled purpose with its dispatcher and its own producer binding.
    for (auto &[purpose, dispatcher] : guarded.dispatchers) {
        const auto p = guarded.producers.find(purpose);
        s->guarded[purpose] = GuardedRegistration{
            std::move(dispatcher), p == guarded.producers.end() ? nullptr : p->second, false};
    }
    s->candidate_keys = std::move(guarded.candidate_keys);
}
AuthResult<AuthRequestHandle>
AuthHost::try_begin_guarded(AuthPeer token, const si::Handoff &handoff, GuardedPurpose purpose) {
    const auto s = impl_->state;
    if (!on(s->owner))
        return AuthFailure::wrong_thread;
    auto *t = token.impl_.get();
    auto q = admit_network(
        s, handoff, t ? std::optional(std::move(t->lease)) : std::nullopt, t ? t->peer : nullptr,
        t ? std::exchange(t->first_read, std::nullopt) : std::nullopt, AuthPurpose{}, purpose);
    if (const auto *f = std::get_if<AuthFailure>(&q))
        return *f;
    auto h = std::make_unique<AuthRequestHandle::Impl>();
    h->state = s;
    h->request = std::get<std::shared_ptr<Request>>(q);
    h->owner = s->owner;
    return AuthRequestHandle(std::move(h));
}
AuthResult<AuthRequestHandle> AuthHost::try_begin_console(ConsoleIssuerScope &scope,
                                                          GuardedPurpose purpose) {
    const auto s = impl_->state;
    if (!on(s->owner))
        return AuthFailure::wrong_thread;
    auto *c = scope.impl_.get();
    // G3: only this host's own scope, for one admission call, while its invocation is live.
    if (!c || c->used || c->state.lock() != s || !c->invocation || !c->invocation->live.load())
        return AuthFailure::unavailable;
    c->used = true; // revoked on this call's return, whatever it answers
    auto q = admit_console(s, c->invocation, purpose);
    if (const auto *f = std::get_if<AuthFailure>(&q))
        return *f;
    auto h = std::make_unique<AuthRequestHandle::Impl>();
    h->state = s;
    h->request = std::get<std::shared_ptr<Request>>(q);
    h->owner = s->owner;
    return AuthRequestHandle(std::move(h));
}
// identity C4/C5 (#245): a fresh invocation record holding the adapter's sink; a null sink
// gives an ended record, so its scope admits nothing.
AuthHost::ConsoleGrant AuthHost::console_invocation(const ConsoleAdapterKey &,
                                                    std::shared_ptr<ConsoleSink> sink) {
    auto invocation = std::make_shared<detail::ConsoleInvocation>();
    invocation->live = sink != nullptr;
    invocation->sink = std::move(sink);
    auto impl = std::make_unique<ConsoleIssuerScope::Impl>();
    impl->state = impl_->state;
    impl->invocation = invocation;
    ConsoleLease lease;
    lease.invocation_ = std::move(invocation);
    return ConsoleGrant{ConsoleIssuerScope(std::move(impl)), std::move(lease)};
}
void ConsoleLease::end() noexcept {
    if (invocation_)
        invocation_->live = false;
}
bool ConsoleLease::live() const noexcept { return invocation_ && invocation_->live.load(); }
ConsoleIssuerScope::ConsoleIssuerScope(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ConsoleIssuerScope::ConsoleIssuerScope(ConsoleIssuerScope &&) noexcept = default;
ConsoleIssuerScope &ConsoleIssuerScope::operator=(ConsoleIssuerScope &&) noexcept = default;
ConsoleIssuerScope::~ConsoleIssuerScope() = default;
std::shared_ptr<si::AuthReservationPort> AuthHost::reservation_port() {
    const auto s = impl_->state;
    if (!on(s->owner))
        return nullptr;
    auto port = std::make_shared<ReservationPort>();
    port->state = s;
    return port;
}
AuthResult<BudgetRegistered> AuthHost::register_budget(EdgeIdentity id) {
    const auto s = impl_->state;
    if (!on(s->owner))
        return AuthFailure::wrong_thread;
    if (s->edge || s->budget || !s->host || s->host->inspect().state != api_host::State::cold ||
        !id.artifact || !id.config || !id.grammar)
        return AuthFailure::unavailable; // the earlier registration (or none) stays
    s->edge = id;
    return BudgetRegistered{};
}
void AuthHost::attach_first_read(AuthPeer &token, FirstRead read) noexcept {
    auto *t = token.impl_.get();
    if (!t)
        return;
    // Once, on the issuing IO owner; otherwise no value is kept (606.4 item 1).
    const bool valid = !t->attached && t->io_owner == std::this_thread::get_id();
    t->attached = true;
    t->first_read = valid ? std::optional(read) : std::nullopt;
}

struct AuthJob::Impl {
    std::weak_ptr<State> state;
    std::shared_ptr<Request> request;
    std::shared_ptr<Borrow> borrow = std::make_shared<Borrow>();
    ~Impl() {
        // The borrow returned (C:331): its facades lose their worker reader (600.24), and the
        // sweep releases the permit and the job. Without the engine no facade reads anyway.
        const auto s = state.lock();
        const auto e = s ? s->engine.lock() : nullptr;
        if (!e)
            return;
        {
            std::lock_guard lock(e->host_mutex());
            --request->borrows;
            borrow->live = false;
        }
        e->host_wake();
    }
};
AuthRequestHandle::AuthRequestHandle(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthRequestHandle::AuthRequestHandle(AuthRequestHandle &&) noexcept = default;
AuthRequestHandle &AuthRequestHandle::operator=(AuthRequestHandle &&) noexcept = default;
AuthRequestHandle::~AuthRequestHandle() = default;
// Dropping the handle cancels a live Q (on the owner; elsewhere the sweep does it).
AuthRequestHandle::Impl::~Impl() {
    const auto s = state.lock();
    if (!s || !request)
        return;
    if (on(owner)) {
        cancel_request(s, *request);
        return;
    }
    if (const auto e = s->engine.lock()) {
        {
            std::lock_guard lock(e->host_mutex());
            if (request->state == RequestState::live && !request->revoke)
                request->revoke = AuthFailure::unavailable;
        }
        e->host_wake();
    }
}
AuthResult<std::uint64_t> AuthRequestHandle::try_stage(StageKind k,
                                                       std::span<const std::byte> payload) {
    if (!impl_)
        return AuthFailure::invalid_completion;
    const auto s = impl_->state.lock();
    if (!s)
        return AuthFailure::unavailable;
    return post_stage(s, impl_->request, k, payload);
}
AuthResult<std::uint64_t> AuthRequestHandle::try_guarded_stage(GuardedStage g,
                                                               std::span<const std::byte> payload) {
    if (!impl_)
        return AuthFailure::invalid_completion;
    const auto s = impl_->state.lock();
    if (!s)
        return AuthFailure::unavailable;
    return post_guarded(s, impl_->request, g, payload);
}
AuthResult<AuthJob> AuthRequestHandle::job() {
    if (!impl_)
        return AuthFailure::invalid_completion;
    if (!on(impl_->owner))
        return AuthFailure::wrong_thread;
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    if (!e)
        return AuthFailure::unavailable;
    auto &q = *impl_->request;
    auto job = std::make_unique<AuthJob::Impl>();
    {
        std::lock_guard lock(e->host_mutex());
        if (q.state != RequestState::live)
            return q.cause.value_or(AuthFailure::unavailable);
        if (q.work_ended || !q.job)
            return AuthFailure::unavailable;
        ++q.borrows; // the permit and the job stay while any borrow lives (C:329-338)
    }
    job->state = s;
    job->request = impl_->request;
    return AuthJob(std::move(job));
}
void AuthRequestHandle::end_password_work() {
    if (!impl_ || !on(impl_->owner))
        return;
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    if (!e)
        return;
    std::vector<Freed> freed;
    {
        std::lock_guard lock(e->host_mutex());
        auto &q = *impl_->request;
        q.work_ended = true;
        q.pipeline_live = false;
        release_work_locked(*s, q, freed);
    }
    free_jobs(*s, freed);
}
void AuthRequestHandle::cancel() {
    if (!impl_ || !on(impl_->owner))
        return;
    if (const auto s = impl_->state.lock())
        cancel_request(s, *impl_->request);
}
RequestStatus AuthRequestHandle::status() const {
    if (!impl_)
        return {RequestState::ended, std::nullopt};
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    const auto &q = *impl_->request;
    if (!e)
        return {q.state, q.cause};
    std::lock_guard lock(e->host_mutex());
    return {q.state, q.cause};
}
void AuthRequestHandle::on_ended(std::function<void()> ended) {
    if (!impl_ || !on(impl_->owner))
        return;
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    if (!e)
        return;
    std::lock_guard lock(e->host_mutex());
    impl_->request->on_ended = std::move(ended);
}

AuthJob::AuthJob(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthJob::AuthJob(AuthJob &&) noexcept = default;
AuthJob &AuthJob::operator=(AuthJob &&) noexcept = default;
AuthJob::~AuthJob() = default;
std::span<const std::byte> AuthJob::password() const {
    if (!impl_ || !impl_->request->job)
        return {};
    return {reinterpret_cast<const std::byte *>(impl_->request->job), impl_->request->job_length};
}
std::span<const std::byte> AuthJob::token() const {
    if (!impl_ || !impl_->request->job || !impl_->request->token)
        return {};
    return {reinterpret_cast<const std::byte *>(impl_->request->token),
            impl_->request->token_length};
}

// One facade obtained from a job borrow. Its worker reader is the thread that obtained it
// (600.24, 600.27 MB), by thread serial, and only while that borrow is live; copies share
// both, so a copy read on any other thread (not the Qt or the peer's IO owner) is foreign
// (C:423-428).
struct AuthElapsed::Impl {
    std::shared_ptr<ElapsedControl> control;
    std::shared_ptr<Borrow> borrow; // the borrow this facade was obtained from
    U64 obtainer = 0;               // the obtaining thread's serial; 0: no worker reader
};
AuthElapsed::AuthElapsed(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthElapsed::AuthElapsed(const AuthElapsed &) = default;
AuthElapsed &AuthElapsed::operator=(const AuthElapsed &) = default;
AuthElapsed::~AuthElapsed() = default;
AuthResult<AuthElapsed> AuthJob::elapsed() const {
    if (!impl_)
        return AuthFailure::elapsed_unavailable;
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    if (!e)
        return AuthFailure::elapsed_unavailable;
    auto facade = std::make_shared<AuthElapsed::Impl>();
    {
        std::lock_guard lock(e->host_mutex());
        const auto &q = *impl_->request;
        if (q.state != RequestState::live || !q.elapsed)
            return AuthFailure::elapsed_unavailable;
        facade->control = q.elapsed;
    }
    facade->borrow = impl_->borrow;
    const auto &c = *facade->control;
    // A worker (by serial, neither owner) obtains: it becomes this facade's reader. Its floor
    // for this job is made at its first read and kept across its facades and borrows (F7).
    if (const auto self = thread_serial(); self && self != c.qt && self != c.io)
        facade->obtainer = self;
    return AuthElapsed(std::move(facade));
}
// C:422-431: one checked observation of the host's one source for a reader (600.24): the Qt
// owner, the peer's IO owner, or the facade's obtaining thread while the borrow it was
// obtained from is live, each matched by thread serial (V600P-1). Before the source is
// sampled, under the host lock, Q must be live and not revoked and its job not freed. A
// refused read observes no time and revokes nothing. Unavailability or a same-reader
// regression cancels Q (C:437-438).
AuthResult<std::uint64_t> AuthElapsed::read() const {
    if (!impl_ || !impl_->control)
        return AuthFailure::elapsed_unavailable;
    auto &c = *impl_->control; // qt and io are fixed before Q is admitted
    const auto self = thread_serial();
    std::size_t reader;
    if (!self) // serials exhausted: no reader
        return AuthFailure::elapsed_unavailable;
    if (self == c.qt)
        reader = 0;
    else if (self == c.io)
        reader = 1;
    else if (self == impl_->obtainer)
        reader = 2; // the facade's obtaining worker
    else
        return AuthFailure::elapsed_unavailable;
    const auto s = c.state.lock();
    const auto q = c.request.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    if (!q || !e)
        return AuthFailure::elapsed_unavailable;
    std::shared_ptr<const native_ws::ElapsedSource> source;
    {
        std::lock_guard lock(e->host_mutex());
        if (q->state != RequestState::live || q->revoke || !q->job ||
            (reader == 2 && !impl_->borrow->live))
            return AuthFailure::elapsed_unavailable;
        source = e->elapsed_locked();
    }
    // The worker's own floor for this job, linked before the sample. nullptr: the job was
    // freed after the check above, no memory, or the worker's floor storage is gone (its
    // thread is exiting, T600A-1); refused like the check, before any sample, revoking nothing.
    WorkerFloor *mine = nullptr;
    if (reader == 2 && !(mine = worker_floor(impl_->control)))
        return AuthFailure::elapsed_unavailable;
    std::optional<U64> value;
    bool retired = false;
    if (source) {
        const auto sample = source->sample();
        if (const auto *n = std::get_if<native_ws::ElapsedInstant>(&sample)) {
            // Per-reader nonregression; no order is claimed across readers (C:427-428).
            std::lock_guard lock(c.mutex);
            auto *last = !mine ? &c.last[reader] : mine->linked ? &mine->last : nullptr;
            if (!last)
                retired = true; // the job was freed while this read sampled: no floor remains
            else if (!*last || n->nanoseconds >= **last) {
                *last = n->nanoseconds;
                value = n->nanoseconds;
            }
        }
    }
    if (value)
        return *value;
    if (retired) // no reader remains for a freed job; nothing to revoke
        return AuthFailure::elapsed_unavailable;
    {
        std::lock_guard lock(e->host_mutex());
        if (q->state == RequestState::live && !q->revoke)
            q->revoke = AuthFailure::elapsed_unavailable;
    }
    e->host_wake();
    return AuthFailure::elapsed_unavailable;
}

// SESSION-002 Z1 (R:243, H l.531-533): Q's binding, made once, only while Q is live and its
// password work and every borrow have drained.
AuthResult<LifecycleBinding> AuthRequestHandle::lifecycle_binding() {
    if (!impl_)
        return AuthFailure::unavailable;
    if (!on(impl_->owner))
        return AuthFailure::wrong_thread;
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    const auto &q = impl_->request;
    if (!e || !s->lifecycle || q->guarded || q->console)
        return AuthFailure::unavailable;
    std::lock_guard lock(e->host_mutex());
    if (q->state != RequestState::live || q->revoke || !q->work_ended || q->borrows || q->permit ||
        q->job)
        return AuthFailure::unavailable;
    if (!q->lifecycle) {
        auto h = std::make_shared<LifecycleHost>();
        h->s = s;
        h->q = q;
        q->lifecycle = std::move(h);
    }
    return LifecycleBinding{q->lifecycle, q->id};
}
// R:243-253: after drain, one matching prepared pair enters as Q's next record, charged like a
// stage (attempt, record, copy, entry deadline) before posting. Every refusal here uses an
// existing AuthFailure value (262.14). Writer admission happens later, at entry: a refused
// admission invokes no body or completion (LC l.145-146) and is not observable here; only the
// record unwinds and Q stays live (StageCore::enter).
AuthResult<std::uint64_t> AuthRequestHandle::try_lifecycle(SessionLifecyclePreparedWork prepared) {
    if (!impl_)
        return AuthFailure::unavailable;
    if (!on(impl_->owner))
        return AuthFailure::wrong_thread;
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    const auto &q = impl_->request;
    if (!e || !s->lifecycle || !q->lifecycle)
        return AuthFailure::unavailable;
    auto [work, done] = q->lifecycle->take(std::move(prepared));
    if (!work || !done) // not made on this Q's binding, or already consumed
        return AuthFailure::unavailable;
    {
        std::lock_guard lock(e->host_mutex());
        if (q->state == RequestState::live && (!q->work_ended || q->borrows || q->permit || q->job))
            return AuthFailure::unavailable;
    }
    auto record = std::make_shared<LifecycleRecord>();
    record->host = q->lifecycle;
    record->work = std::move(work);
    record->done = std::move(done);
    auto posted = post_record(s, q, record, {});
    if (std::holds_alternative<AuthFailure>(posted))
        e->host_wake(); // a gate that ended Q drains it promptly (R:268-269)
    return posted;
}
// R2 l.22-24: inside this Q's active lifecycle work only, one read of the host's elapsed
// source on the Qt owner with its nonregression; unavailability or regression cancels Q.
AuthResult<std::uint64_t> AuthRequestHandle::lifecycle_elapsed(std::uint64_t work) const {
    if (!impl_ || !on(impl_->owner))
        return AuthFailure::elapsed_unavailable;
    const auto s = impl_->state.lock();
    const auto e = s ? s->engine.lock() : nullptr;
    const auto &q = impl_->request;
    if (!e)
        return AuthFailure::elapsed_unavailable;
    {
        std::lock_guard lock(e->host_mutex());
        if (q->state != RequestState::live || q->revoke || !q->lifecycle || !work ||
            q->lifecycle->body != work)
            return AuthFailure::elapsed_unavailable;
    }
    if (const auto now = sample_qt(*s, *e))
        return *now;
    {
        std::lock_guard lock(e->host_mutex());
        if (q->state == RequestState::live && !q->revoke)
            q->revoke = AuthFailure::elapsed_unavailable;
    }
    e->host_wake();
    return AuthFailure::elapsed_unavailable;
}
namespace detail {
namespace {
// An inert clock: no binding, no sample (R2 l.19-20 suppression).
struct InertClock final : CurrentSessionClock {
    SessionClockResolution sample_current() override { return SessionSourceUnavailable{}; }
};
} // namespace
// R:255-259: inside the body of Q's active work, after BEGIN: compare Q's original directory
// binding and installation facts in this transaction, then one unit with the body's clock. A
// failed comparison ends Q unavailable and binds nothing.
std::pair<std::unique_ptr<SessionLifecycleUnit>, std::shared_ptr<CurrentSessionClock>>
LifecycleHost::bind_execution(const SqliteWorkContext &c, const SqliteWorkSession &session,
                              const SessionLifecycleLimits &limits) {
    const auto st = s.lock();
    const auto r = q.lock();
    const auto e = st ? st->engine.lock() : nullptr;
    if (!e || !r || !on(st->owner) || !st->lifecycle)
        return {};
    U64 work = 0;
    {
        std::lock_guard lock(e->host_mutex());
        if (r->state != RequestState::live || r->revoke)
            return {};
        work = body;
    }
    if (!work)
        return {};
    const auto fail = [&] {
        std::lock_guard lock(e->host_mutex());
        r->failed = true;
        end_locked(*r, AuthFailure::unavailable);
    };
    try {
        bool same_binding = false;
        if (st->directory) {
            const SeamBinding seams(
                session, [&] { return session_clock::detail::bind_body(e->clock_binding(), c); },
                st->directory);
            const auto answer = st->directory->resolve(st->installation, r->selection);
            const auto *entry = std::get_if<DirectoryEntry>(&answer);
            std::lock_guard lock(e->host_mutex());
            same_binding = entry && r->entry && same(*r->entry, *entry);
        }
        bool same_facts = false;
        if (same_binding) {
            SqliteAccountSessionUnit unit(session, {}, st->store_limits);
            const auto read = unit.read_installation(st->installation);
            const auto *facts = std::get_if<StoredInstallationFacts>(&read);
            std::lock_guard lock(e->host_mutex());
            same_facts = facts && r->facts && same(*r->facts, *facts);
        }
        if (!same_facts) {
            fail();
            return {};
        }
        auto clock = session_clock::detail::bind_body(e->clock_binding(), c);
        auto unit = st->lifecycle->bind_unit(c, session, limits, clock, {r->id, work});
        return {std::move(unit), std::move(clock)};
    } catch (const SqliteWorkFailure &) {
        fail(); // writer truth propagates
        throw;
    } catch (...) {
        fail();
        return {};
    }
}
// R:264-266, R2 l.16-20: only during the matching work's completion, with fresh gates in the
// same turn: claims Q's once-only reply latch, then one independent publication clock on the
// private command handle. Otherwise inert.
std::shared_ptr<CurrentSessionClock> LifecycleHost::bind_publication() {
    const auto st = s.lock();
    const auto r = q.lock();
    const auto e = st ? st->engine.lock() : nullptr;
    if (!e || !r || !on(st->owner) || !completing)
        return std::make_shared<InertClock>();
    e->consume_host_stop();
    const bool is_current = current(*st, *r);
    const auto now = sample_qt(*st, *e);
    {
        std::lock_guard lock(e->host_mutex());
        if (gates_locked(*st, *e, *r, is_current, now) || r->failed)
            return std::make_shared<InertClock>();
        end_locked(*r, std::nullopt, RequestState::finished);
    }
    return session_clock::detail::bind_completion(e->clock_binding(), *completing);
}
} // namespace detail
} // namespace subathon::server::api_host::auth
