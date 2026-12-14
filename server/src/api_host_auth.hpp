// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600): bounded host authentication continuation, the additive surface of
// docs/contracts/host-auth-continuations-v1.md as rebased (…-rebase.md, cited R:) and
// corrected (…-rebase-corrections.md RC1-RC16, …-corrections-2.md RC17-RC19,
// …-corrections-3.md RC20).
// Server-private: it names the SESSION-010 handoff. Implemented in api_host_auth.cpp
// (library subathon_api_host_auth); testing::AuthAccess lives in test targets only.
#pragma once
#include "auth_budget.hpp"
#include "session_ingress.hpp"

#include <map>
#include <subathon/server/api_host.hpp>
#include <subathon/server/password_hashing.hpp>
#include <subathon/server/session_lifecycle_values.hpp>
#include <subathon/server/session_resolution.hpp>

namespace subathon::server::api_host {
namespace auth {
class AuthHost;
namespace testing {
class AuthAccess; // simulated producer/budget seams: test targets only (R4, R600C-3)
}
} // namespace auth
// SESSION-012 (#606): its own simulated password producer seam, #606 test targets only.
namespace auth::testing {
class BudgetAccess;
} // namespace auth::testing
// R5: IO-issued, move-only, inert. Names one live peer association; no authority.
class AuthPeer final {
  public:
    AuthPeer(AuthPeer &&) noexcept;
    AuthPeer &operator=(AuthPeer &&) noexcept;
    ~AuthPeer();
    AuthPeer(const AuthPeer &) = delete;
    AuthPeer &operator=(const AuthPeer &) = delete;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit AuthPeer(std::unique_ptr<Impl>);
    friend class Ingress;
    friend class auth::AuthHost;
};
} // namespace subathon::server::api_host

namespace subathon::server::api_host::auth {
namespace si = session_ingress;
// R5 (R600C-5): a separate result type; api_host::Failure and Result stay frozen (B:68).
enum class AuthFailure {
    wrong_thread,
    stopping,
    unavailable,
    resource_limit,
    busy,
    expired,
    disconnected,
    elapsed_unavailable,
    ordered_peer,
    invalid_completion
};
template <class T> using AuthResult = std::variant<T, AuthFailure, NotImplemented>;
// From the trusted compiled route table only (R5, RC3: C:50-51).
enum class AuthPurpose : std::uint8_t { sign_in, reauthentication };
// R7: identifiers only; payloads and results are opaque and bounded.
enum class StageKind : std::uint8_t {
    initial_read,
    accept_verified,
    upgrade_read,
    upgrade_check_before,
    upgrade_check_after,
    save_upgrade
};
// RC7: finish_auth declares its reply kind; refusal bytes come from the consumer's
// fixed nonsecret refusal set (RC13).
enum class ReplyKind : std::uint8_t { success, refusal };

// ACCESS-001 directory port (C:358). Runs synchronously in the stage's transaction.
struct DirectoryEntry {
    std::string account_ref, binding_ref, revision_ref;
};
using DirectoryAnswer = std::variant<DirectoryEntry, AccountSessionReadFailure>;
class DirectoryPort {
  public:
    virtual ~DirectoryPort() = default;
    virtual DirectoryAnswer resolve(std::string_view installation, std::string_view selection) = 0;
};
// RC18: a value or `missing` only when the host comparison passes; otherwise unavailable.
using BoundRead = std::variant<CompleteLocalCredentialFacts, AccountSessionReadFailure>;

// Host-only, noncopyable synchronous borrows, valid only inside execute (C:351-354).
class AuthDirectory {
  public:
    virtual AuthResult<DirectoryAnswer> resolve_original_username() = 0;

  protected:
    ~AuthDirectory() = default;
};
class AuthCredentials {
  public:
    // RC1, RC7, RC12, RC16-RC18.
    virtual AuthResult<BoundRead> read_bound_local_credential() = 0;
    // R3, RC1 item 3, RC8, RC12: the only mutation (R600C-10).
    virtual AuthResult<LifecycleWriteResult>
    replace_bound_password_upgrade(const PasswordReplacement &, std::string_view new_revision,
                                   const CompleteLocalCredentialFacts &expected) = 0;

  protected:
    ~AuthCredentials() = default;
};
struct StageView {
    StageKind kind;
    std::uint64_t stage;
    std::span<const std::byte> payload;
};
// R1 body scope: no context, session, unit or writer reaches the consumer.
class AuthExecution {
  public:
    virtual AuthDirectory &directory() = 0;
    virtual AuthCredentials &credentials() = 0;
    // R2: HostClock::bind of this stage body; expires at body exit.
    virtual std::shared_ptr<CurrentSessionClock> clock() = 0;

  protected:
    ~AuthExecution() = default;
};
enum class Envelope : std::uint8_t { normal, abnormal, absent };
// C:158-163: actual outcome only; no execution, SQL, clock or response capability.
struct AuthSettlementView {
    StageKind kind;
    std::uint64_t stage;
    TransactionOutcome transaction;
    WorkError error;
    Envelope envelope;
};
// RC11: stale with unchanged installation facts reaches complete with stale and the bar.
struct StageResultView {
    StageKind kind;
    std::uint64_t stage;
    bool stale, success_barred;
    std::span<const std::byte> envelope;
};
// RC4: finish_auth is called through this, inside complete, in the stage's supplied
// completion; the host hands the reply off before that owner turn returns.
class AuthCompletion {
  public:
    virtual AuthResult<Admitted> finish_auth(ReplyKind, OwnedReply) = 0;
    virtual AuthResult<std::uint64_t> try_stage(StageKind, std::span<const std::byte>) = 0;

  protected:
    ~AuthCompletion() = default;
};
// Compiled consumer port, one per allowed purpose (C:144-156); supplied by ACCESS-008.
class AuthStageDispatcher {
  public:
    virtual ~AuthStageDispatcher() = default;
    // Returns the normal envelope; nullopt is an absent envelope.
    virtual std::optional<OwnedReply> execute(AuthExecution &, StageView) = 0;
    // Must not throw; the host catches one that does at its boundary (C:183-191).
    virtual void settle(const AuthSettlementView &) = 0;
    virtual void complete(AuthCompletion &, const StageResultView &) = 0;
    // RC20: the compiled stage kinds of this purpose, read once when AuthHost binds the
    // dispatcher. try_stage of any other kind refuses unavailable before any reservation.
    virtual std::span<const StageKind> stage_kinds() const noexcept = 0;
};
struct AuthPorts {
    std::map<AuthPurpose, std::shared_ptr<AuthStageDispatcher>> dispatchers;
    std::shared_ptr<DirectoryPort> directory; // null: unavailable before lookup (C:358)
};
class AuthElapsed;
// Worker borrow of the guarded job password (C:486). While any borrow lives, the
// permit and the job stay held (C:329-338).
class AuthJob final {
  public:
    AuthJob(AuthJob &&) noexcept;
    AuthJob &operator=(AuthJob &&) noexcept;
    ~AuthJob();
    AuthJob(const AuthJob &) = delete;
    AuthJob &operator=(const AuthJob &) = delete;
    std::span<const std::byte> password() const;
    // C:423: the host gives the admitted job its retainable scheduling facade (600.15).
    AuthResult<AuthElapsed> elapsed() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit AuthJob(std::unique_ptr<Impl>);
    friend class AuthRequestHandle;
};
// C:422-431 (advisor 600.13 Q3). read() returns one checked U64 nanosecond observation or
// unavailable (elapsed_unavailable). The host gives this retainable READ-ONLY facade to the
// admitted job/source/cell, valid on its worker and IO/Qt owners. It uses EXACTLY the API-001
// shared native_ws::ElapsedSource also passed to the native profile; no factory, domain or
// client time injection. Before forwarding it checks host lifetime and job membership and
// cancellation; it keeps per-reader-owner nonregression without ordering concurrent
// cross-thread reads. It may span a worker wait and grants no SQL, installation facts, session
// time or authority. Revocation makes it unavailable; its inert shared control may survive to
// keep native cleanup safe.
class AuthElapsed final {
  public:
    AuthElapsed(const AuthElapsed &);
    AuthElapsed &operator=(const AuthElapsed &);
    ~AuthElapsed();
    AuthResult<std::uint64_t> read() const;

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
    explicit AuthElapsed(std::shared_ptr<Impl>);
    friend class AuthJob;
};
enum class RequestState : std::uint8_t { live, finished, ended };
struct RequestStatus {
    RequestState state;
    std::optional<AuthFailure> cause; // why an ended request ended
};
// Qt-owned handle of one original request Q (C:49-55).
class AuthRequestHandle final {
  public:
    AuthRequestHandle(AuthRequestHandle &&) noexcept;
    AuthRequestHandle &operator=(AuthRequestHandle &&) noexcept;
    ~AuthRequestHandle();
    AuthRequestHandle(const AuthRequestHandle &) = delete;
    AuthRequestHandle &operator=(const AuthRequestHandle &) = delete;
    // C:212, C:226: reserves a stage record before posting; returns its stage id.
    AuthResult<std::uint64_t> try_stage(StageKind, std::span<const std::byte>);
    AuthResult<AuthJob> job();
    // Declares the password pipeline done; the permit releases after the last borrow.
    void end_password_work();
    void cancel();
    RequestStatus status() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit AuthRequestHandle(std::unique_ptr<Impl>);
    friend class AuthHost;
    friend class testing::AuthAccess;
};
// Qt owner only. Binds one Host and its SESSION-010 policy owner.
class AuthHost final {
  public:
    AuthHost(Host &, session_policy::Policy &, AuthPorts);
    ~AuthHost();
    AuthHost(const AuthHost &) = delete;
    AuthHost &operator=(const AuthHost &) = delete;
    // R5 with RC15: one synchronized step under the host lock. Route 1-A (#1129): after the
    // thread check it takes the handoff's job handle once; it adopts this host's IO
    // reservation on success, and returns a refusal the port recorded at the place of the
    // check it replaces. Any refusal wipes and frees the job and releases the reservation
    // before it returns, and reserves nothing else. Without a reserved job (and, in tests,
    // without a simulated producer) it answers unavailable (R4 interim).
    AuthResult<AuthRequestHandle> try_begin_auth(AuthPeer, const si::Handoff &, AuthPurpose);
    // Route 1-A (#1129; rebase part 2 §R4 step 3): this host's reservation port, which host
    // composition passes to the SESSION-010 AUTH hook (no reverse dependency, C:499). Its
    // reserve runs on the peer's IO owner: one step under the host lock that reserves the
    // permit, the request and first-stage records (charging AuthLimits::control_bytes each)
    // and the guarded job of max(length, 1) bytes, or refuses and reserves nothing. Once this
    // host is gone it refuses stopping. Qt owner, any time; null off the owner.
    std::shared_ptr<si::AuthReservationPort> reservation_port();
    // SESSION-012 (#606), TB §3 and advisor 606.1 Q5: registers this host's one bundled-edge
    // budget producer (auth_budget.hpp) with its admitted edge identity. Qt owner, cold:
    // before Host::start, hence before listener registration. It refuses unavailable and
    // changes nothing when a budget is already registered on this host (by this call or by
    // the test-only simulated budget), when the host has started, or when an id is zero;
    // wrong_thread off the owner. An earlier valid registration stays; with none, admission
    // refuses unavailable (G4). try_begin_auth then fixes Q's T = min(D, H, R) once, at the
    // G4 position after the password-size check: unknown D refuses unavailable, a failed Qt
    // sample elapsed_unavailable, T - admission <= margin expired (606.1 Q8, 606.2).
    AuthResult<BudgetRegistered> register_budget(EdgeIdentity);
    // SESSION-012 (#606), TB §3: on the peer's IO owner, in the IO0 callback of Q's
    // SESSION-010 release and before it returns, attaches Q's first-read observation to the
    // inert token. It travels to Qt only in this host-private token state; try_begin_auth
    // consumes it once. A token without one gives an unknown D (TB24).
    // An attach off the peer's IO owner, after the IO0 release callback returned, or a second
    // attach on the same token leaves the token with an unknown D, and neither keeps nor
    // overwrites an earlier value (606.4 item 1). After the callback the producer step
    // (attach_foundation_first_read) has no value to attach: take_first_read refuses there.
    static void attach_first_read(AuthPeer &, FirstRead) noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class testing::AuthAccess;
    friend class testing::BudgetAccess;
};
// Additive sink (R5, R600C-7); session_host::HandoffSink stays unchanged.
using AuthHandoffSink = std::function<void(AuthPeer, si::Handoff, AuthPurpose)>;
} // namespace subathon::server::api_host::auth
