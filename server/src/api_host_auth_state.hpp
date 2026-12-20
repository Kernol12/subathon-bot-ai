// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600): the auth host's private state. Server-private and never installed: the
// auth host (api_host_auth.cpp) and the test-only testing::AuthAccess seams read it. The
// seam slots below (producer, budget, release observer, admission fault, and API-014's guarded
// input, storage observer and F5 fault read by testing::GuardedAccess) are plain data that
// production never fills: there is no production registration entry point (rebase R4,
// R600C-3; G4; advisor 600.13 Q1/Q4, 600.16 Q600-I1; guarded-enrollment-recovery-v1 G2).
//
// Locking: every field marked [host lock] is guarded by the host's Engine::mutex (the RC15
// lock), reached through detail::AuthEngine::host_mutex(). [Qt] fields are touched only on
// the host's Qt owner thread.
#pragma once
#include "api_host_auth.hpp"
#include "api_host_auth_peer.hpp"
#include "api_host_internal.hpp"
#include "session_policy.hpp"

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace subathon::server::api_host::auth::detail {
using U64 = std::uint64_t;
using Engine = api_host::detail::AuthEngine;

// The decoded nonsecret selection plus the password a producer supplies at admission. API-014
// (GE G2, G5) adds the guarded original's own fields: the username when its selection has one,
// the code/token, the actor of the current session (network M5-M9) and the M7/M8 target.
struct ProducedInput {
    std::string selection, password;
    std::optional<std::string> username{};
    std::string token{}, actor{}, target{};
};
// API-014 (GE G1, G11): one registered guarded purpose, bound once at construction: its
// dispatcher, its own producer binding (null: unavailable before access) and its registration
// generation's revocation.
struct GuardedRegistration {
    std::shared_ptr<GuardedStageDispatcher> dispatcher;
    std::shared_ptr<GuardedProducers> producers;
    bool revoked = false; // [host lock]
};
// API-014 (GE G4): the console invocation an admitted console original checks at every later
// use, in place of a SESSION-010 pin. The console adapter ends it at invocation end, sink loss,
// entitlement revocation or stop. Identity C4/C5 (#245): the adapter's sink, written at most
// once through finish_console; null for the simulated scope, which never publishes.
struct ConsoleInvocation {
    std::atomic<bool> live{true};
    std::shared_ptr<ConsoleSink> sink;
    std::atomic<bool> written{false};
};
// One registered purpose (C:144-156): its dispatcher, its compiled stage kinds read once at
// binding (RC20), and its registration generation's revocation (C:183-191).
struct Purpose {
    std::shared_ptr<AuthStageDispatcher> dispatcher;
    std::array<bool, 6> kinds{}; // indexed by StageKind; values outside the six are never members
    bool revoked = false;        // [host lock]
};
struct Request;
struct State;
struct ElapsedControl;
struct LifecycleHost; // SESSION-002: Q's host-owned lifecycle ports (api_host_auth.cpp)
// One worker thread's nonregression floor for one job (600.27 F7). It lives in that worker's
// own thread storage (api_host_auth.cpp), not in the job's control, so the control stays one
// fixed record whatever the number of workers (C:78, V600P-2). It is linked into its job's
// control from the worker's first read; the worker's exit unlinks it, and the job's
// retirement clears and unlinks it. `control` is fixed at creation and keeps the control, and
// so its mutex, alive while the floor exists; every other field is guarded by control->mutex.
struct WorkerFloor {
    std::shared_ptr<ElapsedControl> control;
    std::optional<U64> last;
    bool linked = false;
    WorkerFloor *prev = nullptr, *next = nullptr;
};
// The worker floors linked to one control: an intrusive list, so the control holds two fields
// whatever the number of workers. Guarded by the control's mutex.
class WorkerFloors {
  public:
    void link(WorkerFloor &f) noexcept {
        f.prev = nullptr;
        f.next = head_;
        if (head_)
            head_->prev = &f;
        head_ = &f;
        f.linked = true;
        ++count_;
    }
    void unlink(WorkerFloor &f) noexcept {
        (f.prev ? f.prev->next : head_) = f.next;
        if (f.next)
            f.next->prev = f.prev;
        f.prev = f.next = nullptr;
        f.linked = false;
        --count_;
    }
    WorkerFloor *front() const noexcept { return head_; }
    std::size_t size() const noexcept { return count_; } // the linked floors
  private:
    WorkerFloor *head_ = nullptr;
    std::size_t count_ = 0;
};
// The admitted job's scheduling facade control (C:422-431, 600.15). Readers (600.24, 600.27):
// the host's Qt owner and the peer's IO owner, fixed here before Q is admitted, and the
// worker thread that obtained a facade, while that facade's borrow is live. Every reader is
// matched by its thread serial, never reused (T600I-39, V600P-1), so a thread that only
// carries a retired owner's std::thread::id is no reader. Nonregression is kept per
// reader-owner thread of this job (C:427-428, 600.27 F7): one Qt and one IO floor here, and
// one floor per worker thread in that worker's storage, linked below while the job lives.
struct ElapsedControl {
    std::weak_ptr<State> state;
    std::weak_ptr<Request> request;
    U64 qt = 0, io = 0;                     // the owners' thread serials; 0 matches no thread
    std::mutex mutex;                       // guards the floors below only
    std::array<std::optional<U64>, 2> last; // Qt owner, IO owner
    WorkerFloors workers;                   // the job's worker floors (F7)
    bool retired = false; // the job was freed: its worker floors are gone and none links again
};
// One job borrow (one AuthJob), shared with the facades obtained from it: their obtainer reads
// only while it is live (600.24). A move of the AuthJob keeps it live (600.27 MB).
struct Borrow {
    bool live = true; // [host lock]
};
// One original request Q (C:49-55). Every field is [host lock] unless marked.
struct Request {
    U64 id = 0;
    AuthPurpose purpose{};
    std::optional<PeerLease> lease; // the admitted peer, for its association; none on console
    api_host::detail::PeerRef peer;
    session_policy::Pin pin; // released at the terminal state (R600C-8)
    std::string selection;   // the original username selection (C:358)
    RequestState state = RequestState::live;
    std::optional<AuthFailure> cause;
    U64 lease_deadline = 0, pipeline_deadline = 0; // elapsed nanoseconds
    bool pipeline_live = true;                     // password work not yet ended (C:80, C:82)
    bool first_record = true; // admission's first-stage record not yet used (R:242, 600.12)
    bool stage_open = false;  // a stage queued or executing (C:74)
    U64 attempts = 0;         // lifetime stage admission attempts (C:75)
    U64 live_stages = 0;      // stage records still in the engine
    // RC17: the original installation facts, set exactly once.
    std::optional<StoredInstallationFacts> facts;
    std::optional<DirectoryEntry> entry; // the first resolved directory binding (C:362-363)
    bool success_barred = false;         // RC8, RC12
    bool failed = false;                 // a recorded failed comparison (RC1)
    // Password work (C:316-338, C:486).
    unsigned char *job = nullptr; // guarded locked allocation of max(job_length, 1) bytes
    std::size_t job_length = 0;
    // #1266: a guarded route's code/token, adopted from the IO reservation with the job and
    // freed with it; a locked allocation of max(token_length, 1) bytes, or none.
    unsigned char *token = nullptr;
    std::size_t token_length = 0;
    U64 borrows = 0;
    bool work_ended = false, permit = false, released = false;
    std::optional<AuthFailure> revoke; // a cancellation an off-Qt reader asked for
    std::shared_ptr<ElapsedControl> elapsed;
    // API-014 (#603), GE G5: a guarded original's private binding. Fixed at admission unless
    // marked; `purpose` above is unused for it.
    std::optional<GuardedPurpose> guarded;
    bool console = false; // a console original: local peer, no association, no pin (G3/G4)
    std::shared_ptr<ConsoleInvocation> invocation; // console: G4's current producer and lease
    std::optional<std::string> username;           // set when the original selection has one
    std::string actor, target;                     // network M5-M9 actor; M7/M8 target
    std::optional<std::string> candidate;          // P15's key (M1/M2), bound at admission
    std::optional<std::string> recovery_target;    // [host lock] M3: named by the first P12 answer
    unsigned guarded_stages = 0;                   // [host lock] G6 stages posted: select, final
    std::optional<AuthFailure> closing; // [host lock] G7: ends once its outstanding stage drained
    std::function<void()> on_ended;     // [host lock] #1280: AuthRequestHandle::on_ended, or empty
    // SESSION-002 Z1 (R:241-270): Q's lifecycle binding, made at the first lifecycle_binding
    // after drain and kept for Q's life. [host lock]
    std::shared_ptr<LifecycleHost> lifecycle;
    explicit Request(std::optional<PeerLease> l) : lease(std::move(l)) {}
    // Wipes and frees a job still held when the host itself goes away, and retires the job's
    // worker floors.
    ~Request();
};
struct State final : api_host::detail::AuthTurn, std::enable_shared_from_this<State> {
    std::weak_ptr<Engine> engine;
    std::thread::id owner;
    Host *host = nullptr;                     // [Qt] null after AuthHost destruction
    session_policy::Policy *policy = nullptr; // [Qt] null after AuthHost destruction
    std::map<AuthPurpose, Purpose> purposes;  // bound once at construction
    std::shared_ptr<DirectoryPort> directory; // null: unavailable before lookup (C:358)
    // API-014 (GE G1, P15): the guarded composition, bound once at construction.
    std::map<GuardedPurpose, GuardedRegistration> guarded;
    std::shared_ptr<CandidateKeyPort> candidate_keys; // null: M1/M2 admission unavailable
    // SESSION-002 Z1: composition's lifecycle dependencies, bound once (null: unavailable).
    std::shared_ptr<LifecycleUnitSource> lifecycle;
    AuthLimits limits;
    AccountSessionStoreLimits store_limits;
    std::string installation;
    // Test-only seam slots: empty in production (see the file comment). [Qt]
    std::function<std::optional<ProducedInput>(const si::Handoff &)> producer;
    std::function<std::optional<U64>()> budget; // absolute edge deadline, nanoseconds
    // SESSION-012 (#606): the registered bundled-edge identity (register_budget). [Qt]
    std::optional<EdgeIdentity> edge;
    std::function<void(std::span<const std::byte>)> release_observer;
    std::optional<StorageError> admission_fault;
    // API-014 test-only slots (testing::GuardedAccess, GE G2, ER39): the simulated guarded
    // network producer; a storage observer called immediately before each P1-P5 and F5
    // storage call with its operation, installation and account; a one-shot F5 answer.
    std::function<std::optional<ProducedInput>(const si::Handoff &)> guarded_input;
    std::function<void(std::string_view, std::string_view, std::string_view)> storage_observer;
    std::optional<AccountSessionRead<StoredInstallationFacts>> installation_fault;
    // Inspection counters. [host lock]
    U64 requests = 0, stage_records = 0, jobs = 0;
    U64 permit_acquisitions = 0, permit_releases = 0, stage_copy_bytes = 0;
    bool permit = false;
    bool closed = false; // [host lock] the AuthHost is gone: its reservation port refuses
    // [Qt] the Qt owner's auth reads of the host's elapsed source (per-reader nonregression).
    std::optional<U64> qt_last;
    U64 next_request = 0, next_stage = 0;       // [host lock] nonwrapping; exhaustion refuses
    std::vector<std::shared_ptr<Request>> live; // [host lock] admitted, not yet released
    void turn() noexcept override;
};
} // namespace subathon::server::api_host::auth::detail

namespace subathon::server::api_host::auth {
struct AuthHost::Impl {
    std::shared_ptr<detail::State> state;
};
// GE G3: one borrowed console scope of this host; `used` from its one admission call on.
struct ConsoleIssuerScope::Impl {
    std::weak_ptr<detail::State> state;
    std::shared_ptr<detail::ConsoleInvocation> invocation;
    bool used = false;
};
struct AuthRequestHandle::Impl {
    std::weak_ptr<detail::State> state;
    std::shared_ptr<detail::Request> request;
    std::thread::id owner;
    ~Impl();
};
} // namespace subathon::server::api_host::auth
