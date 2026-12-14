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

#include <algorithm>
#include <cstring>
#include <limits>
#include <list>
#include <sodium.h>

namespace subathon::server::api_host::auth {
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
// [Qt] Whether Q's Pin is still the current snapshot (R4: every later use, is_current).
bool current(const State &s, const Request &q) {
    return s.policy && q.pin && s.policy->is_current(q.pin);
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
    else if (s.purposes.at(q.purpose).revoked || !current || !e.storage_active_locked())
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
        if (q->purpose == purpose)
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
        const bool go = q->state == RequestState::live && !q->revoke && is_current &&
                        !s->purposes.at(q->purpose).revoked;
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
        // unaccepted stage unwinds and Q stays as it was. No hidden retry.
        std::lock_guard lock(e->host_mutex());
        resolve_locked(*e);
    }
}
void StageCore::denied(Failure f) noexcept {
    const auto e = s->engine.lock();
    if (!e)
        return;
    std::lock_guard lock(e->host_mutex());
    resolve_locked(*e);
    // A missed entry cutoff cancels only this stage (C:226, C:592); stop, disconnect,
    // elapsed failure and readiness end Q too.
    if (f != Failure::expired)
        end_locked(*q, from_host(f));
}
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
            Execution x(*this, *e, unit, c);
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
    if (!on(thread) || !live || busy)
        return session_clock::detail::bind_body(nullptr, context);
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
    // RC7 item 4: the facade's own installation read in the same transaction (RC16).
    AccountSessionRead<StoredInstallationFacts> installation = AccountSessionReadFailure::missing;
    try {
        installation = unit.read_installation(st.s->installation);
    } catch (...) {
        (void)fail();
        throw;
    }
    const auto *facts = std::get_if<StoredInstallationFacts>(&installation);
    if (!facts || !compare(*facts))
        return fail();
    st.installation_comparing = true;
    return BoundRead{AccountSessionReadFailure::missing};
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

// Route 1-A (#1129; rebase part 2 §R4 step 3): one IO reservation of this host: the permit,
// the request and first-stage records with their control charge, and the guarded job of
// max(length, 1) bytes. Destroyed unadopted, on any thread, it gives all of them back and
// wipes and frees the whole job (C:482, C:486); try_begin_auth's adoption takes the job.
struct Reservation final : si::AuthReservation {
    std::weak_ptr<State> state;
    unsigned char *job = nullptr; // null once Q adopted it
    std::size_t length = 0;
    std::span<std::byte> password() noexcept override {
        return {reinterpret_cast<std::byte *>(job), job ? length : 0};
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
        const std::vector<Freed> freed{{job, std::max<std::size_t>(length, 1), nullptr}};
        if (s)
            free_jobs(*s, freed);
        else {
            sodium_memzero(job, freed[0].capacity);
            sodium_free(job);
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
            if (s->requests >= s->limits.requests)
                return R::requests; // C:73
            if (s->permit)
                return R::busy; // C:79, C:285: one permit, zero waiting jobs
            if (s->stage_records >= s->limits.stage_records)
                return R::stage_records; // the first-stage record (R:242)
            r->job = static_cast<unsigned char *>(sodium_malloc(std::max<std::size_t>(length, 1)));
            if (!r->job)
                return R::allocation; // C:486: guarded, locked; after the permit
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
// place (rebase part 3 §R5 items 6, 17-20; item 11 is in `pre`).
struct Admission final : api_host::detail::AuthAdmissionStep {
    State &s;
    Engine &e;
    std::shared_ptr<Request> q;
    std::optional<AuthFailure> pre, refusal;
    std::size_t job_bytes = 1;
    unsigned char *job = nullptr;
    Reservation *reserved = nullptr;                    // this host's IO reservation
    std::optional<si::AuthReservationRefusal> recorded; // the port's refusal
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
        return !refusal;
    }
    void commit() noexcept override {
        if (reserved) {
            // The IO reservation becomes Q's: its permit acquisition and control charge were
            // counted on IO, and adoption counts neither again (advisor 1129.5).
            job = std::exchange(reserved->job, nullptr);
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
} // namespace

detail::Request::~Request() {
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
        bool released = false;
        {
            std::lock_guard lock(e->host_mutex());
            for (std::size_t i = 0; i < all.size(); ++i) {
                auto &q = *all[i];
                // C:215 cancel_auth: disconnect, expiry, stop, policy revocation or an
                // off-Qt reader's elapsed failure close Q (gates_locked ends it).
                if (q.state == RequestState::live)
                    (void)gates_locked(*this, *e, q, currents[i], now);
                release_work_locked(*this, q, freed);
                released = release_request_locked(*this, *e, q) || released;
            }
            std::erase_if(live, [](const auto &q) { return q->released; });
        }
        free_jobs(*this, freed);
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
    // Route 1-A (#1129): the IO step's job or the port's refusal, taken once (§R4 step 5).
    // `reserved` is declared before every other local, so on any return that did not adopt
    // it, it is destroyed last and before the caller resumes: the job is wiped and freed and
    // the reservation released (§R5 "Reserves nothing"). A job of another port is no
    // reservation of this host; it is dropped (released by its own port) and counts as none.
    auto taken = handoff.job.take();
    std::unique_ptr<Reservation> reserved;
    std::optional<si::AuthReservationRefusal> recorded;
    if (taken && taken->job) {
        auto *own = dynamic_cast<Reservation *>(taken->job.get());
        if (own && own->state.lock() == s) {
            (void)taken->job.release();
            reserved.reset(own);
        }
    } else if (taken)
        recorded = taken->refusal;
    const bool hooked = taken.has_value();
    const auto e = s->engine.lock();
    if (!e || !s->host || !token.impl_ || !token.impl_->peer)
        return AuthFailure::unavailable;
    // SESSION-012 (#606): the token's first-read observation, consumed here once (TB §3).
    const auto read = std::exchange(token.impl_->first_read, std::nullopt);
    auto q = std::make_shared<Request>(std::move(token.impl_->lease));
    q->peer = token.impl_->peer;
    q->purpose = purpose;
    Admission step(*s, *e, q);
    // The Qt-owned facts of the step, in R:237-243's order; the first refusal is applied in
    // the section after the ordered and live checks, so nothing is reserved before it.
    const auto &pin = handoff.provenance.pin;
    const auto registered = s->purposes.find(purpose);
    std::optional<ProducedInput> input;
    if (!(s->policy && pin && s->policy->is_current(pin) && s->policy->acquire() == pin))
        step.pre = AuthFailure::unavailable; // R4: current and not suspended
    else if (registered == s->purposes.end() || !registered->second.dispatcher ||
             registered->second.revoked)
        step.pre = AuthFailure::unavailable; // C:154-155: missing registration
    else if (hooked ? !reserved && !recorded : !s->producer || !(input = s->producer(handoff)))
        step.pre = AuthFailure::unavailable; // §R5 item 9: no reserved job (R4 interim)
    else if (!s->budget && !s->edge)
        step.pre = AuthFailure::unavailable; // G4: no transport budget registered
    else if (recorded == si::AuthReservationRefusal::password_size ||
             (input && input->password.size() > s->limits.password_bytes))
        step.pre = AuthFailure::resource_limit; // C:486: before any job copy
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
            const auto lease = after(*now, s->limits.lease_ms);
            const auto pipeline = after(*now, s->limits.pipeline_ms);
            if (!lease || !pipeline)
                step.pre = AuthFailure::elapsed_unavailable; // HC06: overflow refuses
            else {
                // C:80-81: lease = min(admission + 12000, edge - margin); pipeline clipped.
                q->lease_deadline = std::min(*lease, *edge - s->limits.margin_ms * 1000000);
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
        auto c = std::make_shared<ElapsedControl>();
        c->state = s;
        c->request = q;
        c->qt = e->owner_thread_serial();
        c->io = e->peer_owner_serial(q->peer);
        q->elapsed = std::move(c);
    }
    s->live.reserve(s->live.size() + 1);
    const auto result = api_host::detail::latch_auth_submission(*s->host, q->lease, &step);
    const auto wipe = [&] {
        if (input && !input->password.empty())
            sodium_memzero(input->password.data(), input->password.size());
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
    auto h = std::make_unique<AuthRequestHandle::Impl>();
    h->state = s;
    h->request = q;
    h->owner = s->owner;
    return AuthRequestHandle(std::move(h));
}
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

AuthJob::AuthJob(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthJob::AuthJob(AuthJob &&) noexcept = default;
AuthJob &AuthJob::operator=(AuthJob &&) noexcept = default;
AuthJob::~AuthJob() = default;
std::span<const std::byte> AuthJob::password() const {
    if (!impl_ || !impl_->request->job)
        return {};
    return {reinterpret_cast<const std::byte *>(impl_->request->job), impl_->request->job_length};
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
} // namespace subathon::server::api_host::auth
