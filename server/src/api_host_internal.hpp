// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <subathon/server/api_host.hpp>
#include <subathon/server/session_resolution.hpp>
#include <thread>
namespace subathon::server::session_clock::detail {
struct BindingState;
}
namespace subathon::server::api_host::detail {
// The Host Engine's once-only fatal relay (API-023 r4 §2). publish is noexcept,
// callable from the transport's IO owner, and only stores the first valid value:
// no allocation, Qt call, log, wait, wake or quit. The Engine outlives its
// transport, so the binding stays valid for every transport callback.
struct FatalRelay {
    void *owner;
    void (*publish)(void *owner, bounded_http::FatalElapsed) noexcept;
};
// Private production composition; no caller can inject a second native clock.
class TransportComposition {
  public:
    virtual ~TransportComposition() = default;
    virtual void peer_connected(const void *) = 0;
    virtual void close_peer(const void *) = 0;
    // #1694: answers the peer's open protected command with 503 unavailable, for a command of
    // which nothing ran. A peer that is gone is ignored.
    virtual void refuse_peer(const void *) = 0;
    virtual void handoff_peer(const void *, ResponseLease) = 0;
    // The host's limits and its public routes (Options::public_routes, #1338), before start.
    virtual void configure(std::shared_ptr<const native_ws::ElapsedSource>, const Limits &,
                           const std::vector<PublicRoute> &) = 0;
    // Called once on the Qt owner before transport start.
    virtual void bind_fatal(FatalRelay) noexcept = 0;
};
bool signal_pending() noexcept;
// API-013 (#600): the rest of try_begin_auth's one synchronized step (rebase R:237-243,
// RC15). latch_auth_submission calls it inside its Engine::mutex section, after the
// ordered and live checks pass. check() runs the auth gates against the host facts it is
// given (stop requested, storage active, association room for the peer) and returns false
// to refuse: then nothing is charged and the latch stays clear (R600C-29). commit() runs in
// the same section after the peer's association is charged and the latch is set. Both run
// under the host lock: they must not lock it, call out to the host, or throw.
class AuthAdmissionStep {
  public:
    virtual bool check(bool stopping, bool storage_active, bool association_room) noexcept = 0;
    virtual void commit() noexcept = 0;

  protected:
    ~AuthAdmissionStep() = default;
};
// API-040 (#1020) for API-013 (#600): the auth admission latch of RC10 and RC15
// (host-auth-continuations-v1-rebase-corrections.md l.201-216, l.278-289). Qt owner only.
// One Engine::mutex section, the same lock in which mark_ordered checks the submitted
// latch and sets the ordered mark, so exactly one order holds:
// - an ordered peer, closed or not: ordered_peer; nothing is latched or reserved;
// - a closed peer: disconnected; nothing changes;
// - a step that refuses: refused; nothing is latched or reserved;
// - otherwise: with a step, the peer's association is charged; the peer's submitted latch
//   is set (idempotent), the step commits and admitted is returned. From then on
//   mark_ordered refuses invalid_completion permanently (§1.2, RC10).
// Off the Qt owner it reads and changes no host state and returns wrong_thread. Without a
// step it reserves nothing and checks no stop.
enum class AuthSubmission { admitted, ordered_peer, disconnected, wrong_thread, refused };
AuthSubmission latch_auth_submission(Host &, const PeerLease &,
                                     AuthAdmissionStep * = nullptr) noexcept;
// API-013 (rebase R1): one auth stage as a host-internal Engine record. The Engine calls it
// on the Qt owner: enter() at a passed entry, with the record active (it forwards at most one
// unit through the shipped wrapper); denied() at a refused entry, after the record left the
// engine; released_locked() under Engine::mutex when the record leaves the engine, also
// later for a record whose reply lease was still live. released_locked must not lock.
class AuthStage {
  public:
    virtual ~AuthStage() = default;
    virtual void enter(CommandHandle) = 0;
    virtual void denied(Failure) noexcept = 0;
    virtual void released_locked() noexcept = 0;
};
// API-013 (#600; T600I-39, V600P-1): the calling thread's nonreusable identity for the auth
// elapsed readers. A process-wide serial, taken on the thread's first call and kept in
// thread-local storage. Unlike std::thread::id, which the runtime may give to a new thread once
// the old one has exited, a serial is never given out twice: the counter does not wrap. 0 means
// none (counter exhausted): such a thread matches no reader.
std::uint64_t thread_serial() noexcept;
// The auth host's sweep, run by the Engine on the Qt owner at the top of every owner turn,
// outside the host lock.
class AuthTurn {
  public:
    virtual ~AuthTurn() = default;
    virtual void turn() noexcept = 0;
};
// The Engine services API-013 uses (server-private; no consumer reaches them). Functions
// ending in _locked require Engine::mutex held by the caller; the others take no lock or
// their own. A PeerRef is the type-erased peer of an AuthPeer token of this Engine
// (Ingress::auth_peer sets it); it grants nothing by itself.
using PeerRef = std::shared_ptr<void>;
class AuthEngine {
  public:
    virtual std::mutex &host_mutex() noexcept = 0;
    virtual std::thread::id owner_thread() const noexcept = 0;
    // The Qt owner's thread_serial(), taken when the Engine was built on it (V600P-1).
    virtual std::uint64_t owner_thread_serial() const noexcept = 0;
    virtual const Options &host_options() const noexcept = 0;
    virtual std::shared_ptr<const native_ws::ElapsedSource> elapsed_locked() noexcept = 0;
    virtual bool host_stopping() const noexcept = 0;
    virtual bool storage_active_locked() const noexcept = 0;
    virtual void host_wake() noexcept = 0;
    virtual bool peer_live(const PeerRef &) const noexcept = 0;
    // The peer's IO owner's thread_serial(), taken in Ingress::connected on that owner
    // (V600P-1); 0 when there is no peer.
    virtual std::uint64_t peer_owner_serial(const PeerRef &) const noexcept = 0;
    virtual void release_association_locked(const PeerRef &) noexcept = 0;
    // API-014 (#603, GE G4 and ER34): a new host-private local peer for one console original.
    // It is live from the start, is not a transport peer, has no IO owner (serial 0) and takes
    // no association; its stage records hand no reply to the transport. null: no memory.
    virtual PeerRef local_peer() noexcept = 0;
    // C:78: AuthLimits::control_bytes per live request or stage record, charged to
    // Inspection::control_charge and released with the record's slot.
    virtual void charge_control_locked(std::uint64_t) noexcept = 0;
    virtual void release_control_locked(std::uint64_t) noexcept = 0;
    // Posts one stage record for the peer: an owned copy of `payload` charged to the host
    // input pool and `reply_reserve` charged to the host response pool (C:77), entry deadline
    // `entry`, reply handoff deadline at most `reply_cap` (RC14), and the record's admission
    // fault slot (test-only seam; production leaves it empty). false: no room, nothing done.
    virtual bool post_stage_locked(const PeerRef &, std::shared_ptr<AuthStage>, std::uint64_t entry,
                                   std::uint64_t reply_cap, std::span<const std::byte> payload,
                                   std::uint64_t reply_reserve,
                                   std::optional<StorageError> *fault) noexcept = 0;
    // R2: the host's one SESSION-009 binding (null when no HostClock attached); the auth
    // host binds the running unit's context through it as HostClock::bind does.
    virtual std::shared_ptr<session_clock::detail::BindingState> clock_binding() noexcept = 0;
    // Keeps the auth host's state for the Engine's life: its requests hold associations the
    // sweep must still drain after the AuthHost object is gone.
    virtual void bind_auth_turn(std::shared_ptr<AuthTurn>) noexcept = 0;
    // Qt owner, outside the host lock: consume a pending stop first (C:531), as forward does.
    virtual void consume_host_stop() = 0;

  protected:
    ~AuthEngine() = default;
};
// Host's server-private friend (api_host.hpp), like session_clock's HostBindingAccess:
// latch_auth_submission's only way to the host lock, and AuthHost's way to its Engine.
class AuthLatchAccess final {
  public:
    static AuthSubmission latch(Host &, const PeerLease &, AuthAdmissionStep *) noexcept;
    static std::shared_ptr<AuthEngine> engine(Host &) noexcept;
};
} // namespace subathon::server::api_host::detail
