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

namespace subathon::server {
class SessionLifecyclePreparedWork;
}
// SESSION-002 Z1 (262.11): the lifecycle composition types the Z1 declarations below name.
namespace subathon::server {
class SessionLifecyclePorts;
class SessionLifecycleUnit;
struct SessionLifecycleLimits;
} // namespace subathon::server
namespace subathon::server::api_host {
namespace auth {
class AuthHost;
namespace testing {
class AuthAccess; // simulated producer/budget seams: test targets only (R4, R600C-3)
// API-014 simulated network input, console adapter and fault seams: test targets only
// (guarded-enrollment-recovery-v1 G2, G3, P15).
class GuardedAccess;
} // namespace testing
} // namespace auth
// SESSION-012 (#606): its own simulated password producer seam, #606 test targets only.
namespace auth::testing {
class BudgetAccess;
} // namespace auth::testing
namespace auth::detail {
struct ConsoleInvocation;
// ACCESS-001 (#245): the console adapter's private key source, defined only in
// identity_console.cpp (identity C5). No `identity` name is declared here: includers may
// already use it (session_012's edge host aliases a namespace of that name).
struct ConsoleAdapterKeySource;
} // namespace auth::detail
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
// RC18: a value or `missing` or a directory `missing` only when the host comparison passes;
// otherwise unavailable.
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
// ACCESS-001b (#1401; advisor 1387.1 S1 = A, 1401.3 Q2, 1401.5): the writer-session seam of
// GE G9/G11 ("the host binds actual concrete adapters to its SAME private writer session for one
// execution"). A concrete storage adapter bound as a port (AuthPorts::directory, a purpose's
// GuardedProducers) may also implement it. Each stage body (API-013 Stage::body, API-014
// GuardedRecord::body) binds every distinct port object that implements it, after building its
// unit, to that body's own writer session and stage clock (the binding the consumer's clock()
// gets in that body), and revokes it when the consumer body returns or throws: before F5's
// read_installation and before COMMIT. A bound adapter works only on that session; an unbound
// one answers unavailable before any storage access. A port object that does not implement it
// behaves as before. No port signature changes. Writer thread, inside one body only.
class WriterSessionSeam {
  public:
    virtual void bind(const SqliteWorkSession &, std::shared_ptr<CurrentSessionClock>) noexcept = 0;
    virtual void revoke() noexcept = 0;

  protected:
    ~WriterSessionSeam() = default;
};
// SESSION-002 Z1 (262.11): composition's lifecycle dependencies (sources, identity producer,
// settings) given to the real host. Only the host's Q-bound binding calls them; composition
// never sees the command handle, an execution facade or take_work.
struct LifecycleWorkIdentity {
    std::uint64_t request = 0, work = 0; // Q's correlation and its lifecycle work ordinal
};
class LifecycleUnitSource {
  public:
    virtual ~LifecycleUnitSource() = default;
    // Writer thread, inside the body of Q's matching lifecycle work after begin and the host's
    // comparison (R:255-257): one unit on that session with a fresh read scope, the validated
    // limits and the host's execution clock. The host revokes it at body exit. Null: unavailable.
    virtual std::unique_ptr<SessionLifecycleUnit>
    bind_unit(const SqliteWorkContext &, const SqliteWorkSession &, const SessionLifecycleLimits &,
              std::shared_ptr<CurrentSessionClock> execution, const LifecycleWorkIdentity &) = 0;
    // Qt owner, once per admitted work, from its actual matching result even when completion
    // is withheld, before any eligible emission (R:262-263, LA:447).
    virtual void settle(const LifecycleWorkIdentity &, const SqliteWorkResult &) noexcept = 0;
};
// SESSION-002 Z1: Q's host-owned lifecycle binding. `ports` is the host's private
// SessionLifecyclePorts implementation bound to this Q only; its methods stay private to
// SessionLifecycleService and the host is the only caller of take_work (LC:136-137). Pass it
// to SessionLifecycleService and the prepared work back to this Q's try_lifecycle; a work made
// on another binding is refused unavailable. After Q ends it binds nothing (unavailable).
struct LifecycleBinding {
    std::shared_ptr<SessionLifecyclePorts> ports;
    std::uint64_t request = 0; // the value LifecycleWorkIdentity::request carries for this Q
};
struct AuthPorts {
    std::map<AuthPurpose, std::shared_ptr<AuthStageDispatcher>> dispatchers;
    std::shared_ptr<DirectoryPort> directory; // null: unavailable before lookup (C:358)
    std::shared_ptr<LifecycleUnitSource> lifecycle{}; // SESSION-002 Z1; null: unavailable
};

// API-014 (#603): guarded enrollment and recovery, docs/contracts/
// guarded-enrollment-recovery-v1.md revision 3 (cited GE). The §2 draft header follows
// verbatim; the port shapes, producer bindings, admission and stage entries below it are the
// tests stage's minimal additive refinement (GE Z1), each marked "Z1".
// clang-format off: GE §2 draft header, verbatim
// Compiled purposes (G1): registered by composition before serving, never client data.
enum class GuardedPurpose : std::uint8_t {
    initial_owner, invitation_registration, recovery_code_reset, helper_reset,
    console_owner_reset, issue_setup, issue_invitation, issue_helper_reset, issue_console_reset,
    replace_recovery_codes, revoke_invitation, revoke_helper_reset, revoke_console_reset };
// Finite stages (G6): each purpose has exactly one select/final pair; select is READ ONLY.
enum class GuardedStage : std::uint8_t {
    select_enrollment, commit_enrollment, select_recovery, commit_reset,
    select_issue, commit_issue, select_recovery_set, commit_recovery_set };
// clang-format on
// Port shapes owned with the ACCESS-001/005 producers. Z1: each carries only the keys the P and
// G rows name; every other fact is in `detail`, opaque to the host and compared only by the
// owning producer's CAS (G9). An owner or inviter reference is never compared as target/actor.
struct BindingFacts { // P6/P7: original directory key and its binding
    std::string installation_ref, original_key, account_ref, revision_ref, detail;
};
struct EnrollmentControl { // P8: carries the installation key copied into P9/P14 in M4-M6
    std::string installation_ref, revision_ref, detail;
};
struct ControlTransition { // P9: named transition only
    std::string installation_ref, target_account_ref, actor_account_ref, detail;
};
struct AccessAbsence { // P10 witness of absence, copied into P11 as `expected`
    std::string installation_ref, account_ref, revision_ref;
};
struct AccessFacts { // P10
    std::string installation_ref, target_account_ref, revision_ref, detail;
    std::optional<AccessAbsence> absence; // M1/M2 only: producer-derived
};
struct InitialAccess { // P11
    std::string installation_ref, account_ref, detail;
};
struct RecoveryControl { // P12: names the M3 target
    std::string installation_ref, target_account_ref, revision_ref, detail;
};
struct RecoveryTransition { // P13
    std::string installation_ref, target_account_ref, actor_account_ref, detail;
};
struct AuditEvent { // P14: each role kept separately; the same account may hold several
    std::string installation_ref, target_account_ref, actor_account_ref, subject_ref, owner_ref,
        inviter_ref, detail;
};
struct PortWrite { // the CAS result; staged_ref: in M5, P9's staged invitation reference
    LifecycleWriteResult result;
    std::string staged_ref;
};
struct CandidateAccountKey { // P15: opaque, copied unchanged into current.account_ref
    std::string account_ref;
};
// clang-format off: GE §2 draft header, verbatim
template <class T> using PortRead = std::variant<T, AccountSessionReadFailure>;
// R1 stage body scope (G9): built per stage over its own unit, revoked before F5 and COMMIT.
// Host-only construction; noncopyable synchronous borrow; every port call binds the original's keys.
class EnrollmentExecution {
  public:
    virtual AuthResult<PortRead<StoredAccountFacts>> read_bound_account() = 0;          // P1 a
    virtual AuthResult<BoundRead> read_bound_local_credential() = 0;                    // P2 c
    virtual AuthResult<LifecycleWriteResult> insert_bound_account(
        const StoredAccountFacts &new_account) = 0;                                     // P3 I
    virtual AuthResult<LifecycleWriteResult> replace_bound_account(
        const StoredAccountFacts &expected, const StoredAccountFacts &replacement) = 0; // P4 A
    virtual AuthResult<LifecycleWriteResult> replace_bound_local_credential(
        const std::optional<StoredLocalCredential> &expected, const StoredLocalCredential &next,
        const StoredAccountFacts &account) = 0;                                         // P5 C
    virtual AuthResult<DirectoryAnswer> read_original_binding() = 0;                   // P6 d
    virtual AuthResult<PortWrite> compare_exchange_original_binding(
        const std::optional<BindingFacts> &expected, const BindingFacts &replacement) = 0; // P7 D
    virtual AuthResult<PortRead<EnrollmentControl>> read_enrollment_control() = 0;      // P8 e
    virtual AuthResult<PortWrite> compare_exchange_enrollment_control(
        const EnrollmentControl &expected, const ControlTransition &) = 0;              // P9 E
    virtual AuthResult<PortRead<AccessFacts>> read_bound_access() = 0;                  // P10 p
    virtual AuthResult<PortWrite> install_enrollment_access(
        const AccessAbsence &expected, const InitialAccess &) = 0;                      // P11 P
    virtual AuthResult<PortRead<RecoveryControl>> read_recovery_control() = 0;          // P12 r
    virtual AuthResult<PortWrite> compare_exchange_recovery_control(
        const RecoveryControl &expected, const RecoveryTransition &) = 0;               // P13 R
    virtual AuthResult<PortWrite> append_security_audit(const AuditEvent &) = 0;       // P14 L
    virtual std::shared_ptr<CurrentSessionClock> clock() = 0; // G8, R2: expires at body exit, inert outside
  protected:
    ~EnrollmentExecution() = default;
};
// clang-format on
// identity-enrollment-v1.md C6 (#245): what a console original hands its invocation's sink.
struct ConsoleOutput {
    enum class Kind : std::uint8_t { setup_code, owner_exists };
    Kind kind = Kind::owner_exists;
    std::span<const char> code;      // setup_code: the code's symbols, borrowed for the call
    std::int64_t expires_utc_ms = 0; // setup_code: its expiry
};
// identity C4: the bounded sink of one console invocation, supplied by the console adapter.
// write() runs on the host's Qt thread inside the original's completion, at most once.
class ConsoleSink {
  public:
    virtual ~ConsoleSink() = default;
    virtual bool write(const ConsoleOutput &) = 0;
};
// identity C4/G4: the adapter's handle on its invocation record. end() is the actual
// invocation end (disconnect, sink loss or stop): later stages and completions of its original
// refuse, and its sink is never written.
class ConsoleLease final {
  public:
    void end() noexcept;
    bool live() const noexcept;

  private:
    std::shared_ptr<detail::ConsoleInvocation> invocation_;
    friend class AuthHost;
};
// identity C5: only the console adapter's key source (identity_console.cpp) can make this
// key, so only the adapter reaches the production scope factory (AuthHost::console_invocation).
class ConsoleAdapterKey final {
    ConsoleAdapterKey() = default;
    friend struct detail::ConsoleAdapterKeySource;
};
// G3: created only by the trusted server-console adapter; borrowed for ONE synchronous
// admission call and revoked on its return. Interim (G3, C245-1): ACCESS-001's adapter
// (identity::ConsoleAdapter) creates it through AuthHost::console_invocation for issue_setup;
// until #1306 composes that adapter, production console admission answers unavailable and
// reserves nothing. Otherwise only the simulated console adapter in the `testing` namespace
// (testing::GuardedAccess), linked only into test targets, creates one; every row using the
// simulated one has evidence level "simulated". Z1: move-only, no public constructor.
class ConsoleIssuerScope final {
  public:
    ConsoleIssuerScope(ConsoleIssuerScope &&) noexcept;
    ConsoleIssuerScope &operator=(ConsoleIssuerScope &&) noexcept;
    ~ConsoleIssuerScope();
    ConsoleIssuerScope(const ConsoleIssuerScope &) = delete;
    ConsoleIssuerScope &operator=(const ConsoleIssuerScope &) = delete;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit ConsoleIssuerScope(std::unique_ptr<Impl>);
    friend class AuthHost;
    friend class testing::GuardedAccess;
};
// clang-format off: GE §2 draft header, verbatim
class CandidateKeyPort { public: virtual AuthResult<PortRead<CandidateAccountKey>> next_candidate_account_key() = 0; protected: ~CandidateKeyPort() = default; }; // P15 q (G5): host-only ACCESS-001 admission producer for M1/M2; production binding answers unavailable.
// clang-format on

// Z1: the ACCESS-001/005 producer adapters of P7-P14 (G11). The host calls them only inside a
// stage body, on its writer session, with the keys of G9 already filled or compared; they
// cannot begin or commit. Each GuardedPurpose has its own binding (P12/P13 are purpose-bound:
// ACCESS-001 for enrollment, ACCESS-005 for later recovery; M10, G5, G11). The host selects the
// binding by the bound original's purpose and never calls another purpose's binding; an
// unbound purpose answers unavailable before access.
class GuardedProducers {
  public:
    virtual ~GuardedProducers() = default;
    virtual PortRead<PortWrite> compare_exchange_binding(const std::optional<BindingFacts> &,
                                                         const BindingFacts &) = 0; // P7
    virtual PortRead<EnrollmentControl> read_enrollment_control(std::string_view installation,
                                                                std::string_view selection) = 0;
    virtual PortRead<PortWrite>
    compare_exchange_enrollment_control(const EnrollmentControl &,
                                        const ControlTransition &) = 0; // P9
    // P10: target is the bound account of G5/P10 (empty in M4), actor where the purpose has one.
    virtual PortRead<AccessFacts> read_access(std::string_view installation,
                                              std::string_view target, std::string_view actor) = 0;
    virtual PortRead<PortWrite> install_access(const AccessAbsence &,
                                               const InitialAccess &) = 0; // P11
    virtual PortRead<RecoveryControl> read_recovery_control(std::string_view installation,
                                                            std::string_view selection) = 0;
    virtual PortRead<PortWrite>
    compare_exchange_recovery_control(const RecoveryControl &,
                                      const RecoveryTransition &) = 0; // P13
    virtual PortRead<PortWrite> append_audit(const AuditEvent &) = 0;  // P14
};
// Z1: one view per stage, as StageView/AuthSettlementView/StageResultView of API-013.
struct GuardedStageView {
    GuardedPurpose purpose;
    GuardedStage stage;
    std::uint64_t ordinal;
    std::span<const std::byte> payload;
};
struct GuardedSettlementView {
    GuardedStage stage;
    std::uint64_t ordinal;
    TransactionOutcome transaction;
    WorkError error;
    Envelope envelope;
};
struct GuardedResultView {
    GuardedStage stage;
    std::uint64_t ordinal;
    std::span<const std::byte> envelope;
};
// Z1: finish_auth publishes the nonsecret result only (T3); try_stage posts the next G6 stage.
// identity C6 (#245): finish_console is the console counterpart of finish_auth. For a console
// original only: a setup code at the final comparing stage, or `owner_exists` at any comparing
// stage. It ends the original finished and writes once into its invocation's sink, with no
// transport handoff; on a network original it answers unavailable. finish_auth on a console
// original still ends it unavailable and publishes nothing.
class GuardedCompletion {
  public:
    virtual AuthResult<Admitted> finish_auth(ReplyKind, OwnedReply) = 0;
    virtual AuthResult<std::uint64_t> try_stage(GuardedStage, std::span<const std::byte>) = 0;
    virtual AuthResult<Admitted> finish_console(const ConsoleOutput &) = 0;

  protected:
    ~GuardedCompletion() = default;
};
// Z1: the compiled consumer dispatcher of one GuardedPurpose (G1), supplied by ACCESS-001/005.
class GuardedStageDispatcher {
  public:
    virtual ~GuardedStageDispatcher() = default;
    // Returns the normal envelope; nullopt is an absent envelope.
    virtual std::optional<OwnedReply> execute(EnrollmentExecution &, GuardedStageView) = 0;
    virtual void settle(const GuardedSettlementView &) = 0;
    virtual void complete(GuardedCompletion &, const GuardedResultView &) = 0;
};
// Z1: trusted composition (G1, G11), bound once when AuthHost is constructed.
struct GuardedPorts {
    std::map<GuardedPurpose, std::shared_ptr<GuardedStageDispatcher>> dispatchers;
    // P7-P14 per purpose (M10); a missing or null entry: unavailable before access.
    std::map<GuardedPurpose, std::shared_ptr<GuardedProducers>> producers;
    std::shared_ptr<CandidateKeyPort> candidate_keys; // P15; null: M1/M2 admission unavailable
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
    // #1266 (GE §5 "Job input", S6): a guarded job's code/token, borrowed like the password
    // and kept until the last borrower returns; empty for a login job and for an empty code.
    std::span<const std::byte> token() const;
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
    // API-014 Z1: the guarded counterpart; only the original purpose's G6 pair, in order.
    AuthResult<std::uint64_t> try_guarded_stage(GuardedStage, std::span<const std::byte>);
    AuthResult<AuthJob> job();
    // Declares the password pipeline done; the permit releases after the last borrow.
    void end_password_work();
    // After password drain, consume one matching lifecycle unit on Q and return its ordinal.
    // Separate from try_stage and RC20. Refused entry without a writer result has no settle.
    AuthResult<std::uint64_t> try_lifecycle(SessionLifecyclePreparedWork);
    // Checked host nanoseconds inside this Q's active lifecycle work only, independent of AuthJob.
    AuthResult<std::uint64_t> lifecycle_elapsed(std::uint64_t work) const;
    // SESSION-002 Z1 (262.11): Q's lifecycle binding, only after password work and all borrows
    // drained (R:243). Unavailable before drain, after Q ended or with no AuthPorts::lifecycle.
    AuthResult<LifecycleBinding> lifecycle_binding();
    void cancel();
    RequestStatus status() const;
    // #1280 (EV A): optional, empty by default. Qt owner: `ended` runs once on the Qt owner in a
    // host turn after Q reached `ended` (never after `finished`); it must not re-enter the host.
    void on_ended(std::function<void()> ended);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit AuthRequestHandle(std::unique_ptr<Impl>);
    friend class AuthHost;
    friend class testing::AuthAccess;
    friend class testing::GuardedAccess;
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
    // API-014 Z1 (GE G1): the same host with the guarded composition bound before serving.
    AuthHost(Host &, session_policy::Policy &, AuthPorts, GuardedPorts);
    // GE G2: a network original through the same guarded admission as try_begin_auth; M1/M2
    // also call P15 once, last (G5). Production answers unavailable (G2 interim).
    AuthResult<AuthRequestHandle> try_begin_guarded(AuthPeer, const si::Handoff &, GuardedPurpose);
    // GE G3/G4: a console original; the scope is borrowed for this call only.
    AuthResult<AuthRequestHandle> try_begin_console(ConsoleIssuerScope &, GuardedPurpose);
    // identity C5 (#245): one live invocation record with the adapter's sink, its scope for
    // one admission call and the adapter's lease on it. Reachable only by the console adapter.
    struct ConsoleGrant {
        ConsoleIssuerScope scope;
        ConsoleLease lease;
    };
    ConsoleGrant console_invocation(const ConsoleAdapterKey &, std::shared_ptr<ConsoleSink>);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class testing::AuthAccess;
    friend class testing::BudgetAccess;
    friend class testing::GuardedAccess;
};
// Additive sink (R5, R600C-7); session_host::HandoffSink stays unchanged.
using AuthHandoffSink = std::function<void(AuthPeer, si::Handoff, AuthPurpose)>;
} // namespace subathon::server::api_host::auth
