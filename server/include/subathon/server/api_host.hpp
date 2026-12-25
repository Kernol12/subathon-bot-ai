// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/bounded_http.hpp>
#include <subathon/server/native_websocket_profile.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <variant>
#include <vector>

namespace subathon::server::session_clock::detail {
class HostBindingAccess;
}
namespace subathon::server::api_host {
namespace testing {
class HostAccess;
}
// Baseline markers never represent an admitted operation or an actual SQL outcome.
struct NotImplemented final : std::exception {
    const char *what() const noexcept override {
        return "APITEST-001 production host unimplemented";
    }
};
enum class State { cold, starting, serving, stopping, stopped, failed };
// start: invalid_options/wrong_thread/already_started; ingress: stopping,
// unavailable/resource_limit/expired/disconnected/elapsed_unavailable/wrong_thread;
// lease take/copy: those plus invalid_completion; handle calls: see CommandHandle.
// cancelled is owner cancellation; incomplete_shutdown never certifies stopped.
// Every unimplemented Result operation returns NotImplemented, never success.
enum class Failure {
    invalid_options,
    wrong_thread,
    already_started,
    stopping,
    unavailable,
    resource_limit,
    expired,
    disconnected,
    cancelled,
    invalid_completion,
    elapsed_unavailable,
    incomplete_shutdown
};
template <class T> using Result = std::variant<T, Failure, NotImplemented>;
struct StartAccepted {};
struct Admitted {};
struct Connected {};
struct StopDeadline {
    std::uint64_t nanoseconds;
};
struct NetworkBarrier {
    bool callbacks_revoked, sockets_removed, framework_joined, io_joined;
};
using StartupObserver = std::function<void(Result<StartAccepted>)>;
using NetworkBarrierObserver = std::function<void(NetworkBarrier)>;
// Finite trusted table. credential and account require unavailable downstream owners;
// their IDs cannot establish account authority or trusted publication UTC.
// H1 (owner decision EE: A, 560.5): protected_route is one composed protected route's
// command. The transport submits it only after that route's current access step on the
// Qt policy owner; its input names the route and the session lookup (reference_http.hpp).
// Admitted, like installation, only while storage is active; the reply is the route's
// HTTP reply.
enum class RouteId { diagnostic, installation, credential, account, protected_route };
struct CommandView {
    RouteId route;
    std::span<const std::byte> correlation, bytes;
};
struct OwnedReply {
    std::vector<std::byte> bytes;
};
// Correction 1 (API-040, api-host-lifecycle-v1-corrections.md and -2.md): ordered
// peers. A native local server Close under the §1.12 predicate: no code, or a code
// in 1000-1003, 1007-1014 or 3000-4999 other than 1010, with a complete valid UTF-8
// reason of at most 123 bytes.
struct CloseFrame {
    std::optional<std::uint16_t> code;
    std::string reason;
};
// Fence latch causes, in the rank one fence section applies to several (§1.6).
enum class LatchCause { transport, stop, requested, missed };
// Counts/capacities/durations are nonzero and fit the selected finite profile;
// per_peer <= associations, envelope_bytes <= input_capacity,
// response_bytes <= response_capacity, writer pending_batches >= associations.
// Millisecond conversion and each absolute deadline addition are checked.
struct Limits {
    std::uint64_t associations = 128, per_peer = 8, peers = 128;
    std::uint64_t envelope_bytes = 1048576, input_capacity = 8388608;
    std::uint64_t response_bytes = 1048576, response_capacity = 8388608;
    std::uint64_t input_slots = 128, response_slots = 128;
    std::uint64_t queue_ms = 5000, handoff_ms = 5000, drain_ms = 5000;
};
// Borrowed local sink for the one fatal elapsed diagnostic line. The context stays
// valid through Host cleanup. Qt calls write once, outside Host locks; it must not
// block, allocate, reenter Host or retain the span. false is a refusal; Host
// neither retries nor records it, and inspection keeps the fatal.
struct FatalDiagnosticSink {
    void *context;
    bool (*write)(void *, std::span<const char>) noexcept;
};
// API-013 auth continuation profile (host-auth-continuations rebase R6). Defaults equal
// the v1 caps (C:73-83, C:486); an alternative trusted profile keeps every inequality
// (C:137-138). Tests may only reduce values. One permit and zero waiting jobs are fixed.
struct AuthLimits {
    std::uint64_t requests = 32, stage_records = 32, stage_attempts = 16;
    std::uint64_t stage_bytes = 65536, stage_copy_bytes = 8388608;
    std::uint64_t control_bytes = 256, control_total = 16384, password_bytes = 1024;
    std::uint64_t pipeline_ms = 10000, lease_ms = 12000, margin_ms = 2000;
    std::uint64_t entry_ms = 5000, handoff_ms = 5000;
};
// API-004 (#284): a public route's composed handler. The transport calls it on the peer's IO
// owner with the admitted request. It reads only immutable data fixed before listen, never
// authoritative state (D3), and must not throw; a throw closes the peer without output.
using PublicHandler = std::function<api_negotiation::Reply(const api_negotiation::Request &)>;
// One exact public route: method token and origin-form target, compared byte for byte.
// Without a handler the route answers the fixed 503 (foundation §5 "Host public routes").
struct PublicRoute {
    std::string method, target;
    PublicHandler handler{};
};
struct Options {
    std::string store_path, installation = "I";
    // Host associations need128 pending slots; the standalone writer stays64.
    StorageLimits writer_limits = [] {
        StorageLimits limits;
        limits.pending_batches = 128;
        return limits;
    }();
    AccountSessionStoreLimits store_limits;
    Limits limits;
    native_ws::Limits native{32,      16,       1048576, 1048576, 4096,    2,
                             2097152, 16777216, 1048590, 1048576, 1048590, 254,
                             64,      5000,     10000,   30000,   1000};
    // Product composition binds a local sink; standalone callers may omit it.
    std::optional<FatalDiagnosticSink> fatal_diagnostic;
    AuthLimits auth;
    // The protocol layer's Close for cause missed (§1.8), validated by the §1.12
    // predicate; invalid fails startup. Without it, marking a peer ordered refuses
    // unavailable. Configuration, never client input.
    std::optional<CloseFrame> ordered_close;
    // #1338 (foundation correction 21, §5 "Host public routes"): exact public HTTP routes
    // admitted after the four internal POST paths. A public route without a composed
    // handler answers the fixed 503. Empty by default; configuration, never client input.
    // API-004 (#284) composes negotiate and the overlay pages here with compose_public_routes
    // (api_public_routes.hpp).
    std::vector<PublicRoute> public_routes;
};
struct PoolUsage {
    std::uint64_t capacity = 0, copies = 0, metadata = 0, peak_charge = 0;
};
struct Inspection {
    State state = State::cold;
    bool storage_active = false, writer_barrier = false, network_barrier = false;
    bool owner_cleanup = false;
    std::uint64_t associations = 0, association_charge = 0;
    std::uint64_t control_charge = 0, stop_fences = 0;
    std::uint64_t queued_diagnostics = 0, accepted_units = 0;
    PoolUsage input, response;
    std::optional<std::uint64_t> drain_deadline;
    // Set once when Qt consumes a published Foundation fatal; kept through
    // stopping and terminal failed, also when the diagnostic sink refuses.
    std::optional<bounded_http::FatalElapsed> fatal_elapsed;
    // Ordered-peer diagnostic reserves (2048 bytes each) counted over live and
    // retiring peers until each one's owner cleanup (§1.15).
    std::uint64_t diagnostic_reserves = 0;
};
class Host;
class Ingress;
class CommandHandle;
class AuthPeer; // API-013: defined in the server-private api_host_auth.hpp
// Opaque, retainable, revocable association; no public constructor/identity setter.
class PeerLease final {
  public:
    PeerLease(PeerLease &&) noexcept;
    PeerLease &operator=(PeerLease &&) noexcept;
    ~PeerLease();
    PeerLease(const PeerLease &) = delete;
    PeerLease &operator=(const PeerLease &) = delete;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit PeerLease(std::unique_ptr<Impl>);
    friend class Ingress;
};
class ResponseLease final {
  public:
    ResponseLease(ResponseLease &&) noexcept;
    ResponseLease &operator=(ResponseLease &&) noexcept;
    ~ResponseLease();
    ResponseLease(const ResponseLease &) = delete;
    ResponseLease &operator=(const ResponseLease &) = delete;
    // IO-owner check, expiry recheck and once-only consumption precede the borrow.
    Result<CommandView> take();
    // A payload copy pays another reservation, but shares once-only response authority.
    Result<ResponseLease> try_copy() const;
    void reset() noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit ResponseLease(std::unique_ptr<Impl>);
    friend class Host;
};
// Qt-owner reference to one ordered peer (§1.3). Copyable and opaque; it carries no
// account, session or installation authority and is inert after the peer's owner
// cleanup. Every call checks the Qt owner first: wrong_thread before host access.
class ConnectionRef final {
  public:
    ConnectionRef(const ConnectionRef &);
    ConnectionRef &operator=(const ConnectionRef &);
    ~ConnectionRef();
    // Appends an uncorrelated push lease to the peer's FIFO and wakes IO (§1.4).
    // Success means queued, not admitted or received. Results and order: §1.4, §1.12.
    Result<Admitted> push(OwnedReply);
    // Latches requested (with a Close) and sets D = min(D, now + cutoff_ms) in one
    // fence section; an optional diagnostic of at most 2048 bytes needs a Close and
    // is copied into the peer's reserve (§1.6, §1.12, §1.15, §1.16).
    Result<Admitted> fence(std::optional<CloseFrame> close, std::optional<std::uint64_t> cutoff_ms,
                           std::optional<std::span<const std::byte>> diagnostic);
    // Arms or replaces the peer's one wake at now + milliseconds (§1.7, §1.12).
    Result<Admitted> arm_wake(std::uint64_t milliseconds);

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
    explicit ConnectionRef(std::shared_ptr<Impl>);
    friend class Host;
    friend class CommandHandle;
};
// Host refusals have no writer completion. StorageError is only the actual
// private writer's enqueue_work result (none means accepted); never predicted.
using ForwardResult = std::variant<StorageError, Failure, NotImplemented>;

// One host-issued move-only handle for one entered command. It grants no raw
// writer, account/current-installation facade, generation or session clock.
// The dispatcher retains it across asynchronous units; destruction without finish
// abandons the command, draining all accepted bodies/completions before release.
class CommandHandle final {
  public:
    CommandHandle(CommandHandle &&) noexcept;
    CommandHandle &operator=(CommandHandle &&) noexcept;
    ~CommandHandle();
    CommandHandle(const CommandHandle &) = delete;
    CommandHandle &operator=(const CommandHandle &) = delete;

    // Owner-only checked borrow of the admitted, charged host-owned input.
    // Use only during execute or accepted bodies/completions. Storage survives
    // all accepted units through drain, including after forward/reply revocation;
    // this borrow may be retained by a unit accepted before the current callback
    // returns. No borrow escapes final cleanup and no uncharged payload copy is
    // authorized. An accepted callback may reacquire input even after stop/end.
    Result<CommandView> input() const;

    // Only execute and supplied unit completions may forward. Execute may
    // PREQUEUE multiple units (including the three-unit fail-close example).
    // Forward from a running body refuses invalid_completion and ends without
    // reply; accepted units still drain. No event pumping or nested dispatch.
    // Work/completion captures retain the existing intake resource rules; there
    // is no new capture-size limit, storage API or compile-time charging rule.
    // Host bookkeeping is bounded by pending_batches, with no secondary queue.
    // Results pass unchanged to completion on Qt, after ticket revocation and
    // writer_completed observation. Callback exceptions end without reply/replay.
    ForwardResult forward(SqliteWriter::Work, SqliteWriter::WorkCompletion);

    // Once-only end: nullopt means no reply. Finish while any unit is pending,
    // or from a running body, refuses invalid_completion and ends without reply.
    // The last unit's supplied completion may finish; handoff/next entry waits
    // until it returns normally. Finish never preempts accepted-unit drain.
    // Unknown outcome or abnormal commit latches withholding; reply then refuses
    // invalid_completion and ends without reply. Known noncommits may be replied
    // to; the host does not inspect reply content. No-unit commands may reply.
    Result<Admitted> finish(std::optional<OwnedReply> = std::nullopt);

    // Owner-only: the peer's ConnectionRef for a command or wake command of an
    // ordered peer; none on an unordered peer or a foreign thread (§1.3).
    std::optional<ConnectionRef> connection() const;

    // For input/forward/finish: wrong_thread refuses before host/writer access
    // or command mutation. Reentrant forward/finish refuses invalid_completion
    // without state change. Further forward/finish on a terminal handle or a
    // second finish refuses likewise; input remains borrowed for accepted drain.
    // No call changes a previous finish/reply or revives authority.
    // There is no active-command timeout. Disconnect/elapsed failure revoke
    // response authority only; later forward remains allowed until stop/end.
    // Before forward/finish consume stop INCLUDING pending native signal.
    // Stopped forward or finish(reply) refuses stopping and ends without reply;
    // finish(nullopt) may end without reply, subject to the pending-unit rule.
    // Finish(reply) after disconnect/elapsed failure refuses with that response
    // failure and ends without reply. A refused writer admission ends without
    // reply; no body/completion runs for it or fabricated result is emitted.
    // "Ends without reply" holds for the command. On an unordered protected route
    // the composed transport then answers 503 unavailable if nothing of the command
    // ran, else it closes the connection at once (http-api-v1 §5, #1694).
    // Returning from execute/completion unfinished with no accepted unit pending
    // ends without reply that turn. Retained inert handles cannot pin payloads.
    // Foreign-thread destruction only records bounded lifetime-safe abandonment;
    // owner cleanup drains/releases it. Handles outliving Host are inert.

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit CommandHandle(std::unique_ptr<Impl>);
    friend class Host;
    friend class subathon::server::session_clock::detail::HostBindingAccess;
};
class CommandDispatcher {
  public:
    virtual ~CommandDispatcher() = default;
    // Synchronous bounded data-only callback outside the writer FIFO.
    virtual OwnedReply diagnostic(CommandView) = 0;
    // One command at a time, including diagnostics between protected commands.
    // CommandView borrows only for this call; later units reacquire input().
    virtual void execute(CommandHandle, CommandView) = 0;
    // Close notice (§1.3): once per ordered peer on Qt, after its entered command
    // ended and before owner cleanup. It cannot forward or push.
    virtual void connection_closed(ConnectionRef) {}
    // Host-originated wake command (§1.7): no correlation, no reply. It may forward
    // units and push; returning without finish ends it without reply.
    virtual void wake(CommandHandle, ConnectionRef) {}
};
// The host's view of #1023 seams N-b and N-d (corrections-2 §1.14, §1.18): one bounded
// admission-only native step inside the fence section. It validates and copies into
// native output, whose pending bytes are bounded by native profile §4, or refuses. It
// never writes to the socket, allocates or causes a transport side effect.
enum class OutputKind { reply, push, diagnostic };
class NativeAdmission {
  public:
    virtual ~NativeAdmission() = default;
    virtual bool admit(OutputKind, std::span<const std::byte> correlation,
                       std::span<const std::byte> bytes) noexcept = 0;
};
// Transport-supplied wake for one ordered peer's IO owner. The host calls post from
// Qt; post only schedules an IO turn: it must not block, reenter the host or fail.
struct OrderedWake {
    void *context;
    void (*post)(void *) noexcept;
};
// One IO fence section of an ordered peer (§1.4, §1.6, §1.14).
struct OrderedStep {
    // idle: nothing to admit. admitted: one lease or diagnostic went through the
    // native step. close: first step to see the latch; every unadmitted lease is
    // discarded and IO starts the native Close given (none for transport). closed:
    // the latch was already reported.
    enum class Kind { idle, admitted, close, closed };
    Kind kind = Kind::idle;
    std::optional<LatchCause> cause;
    std::optional<CloseFrame> close;
    std::optional<std::uint64_t> cutoff; // D, elapsed nanoseconds, when set
};
// Native state IO reports at each kernel handoff check of an ordered peer (§1.17).
struct NativeWriteState {
    bool frame_partial = false;    // a frame is partly handed to the kernel
    bool close_handed_off = false; // a Close (ours or the echo) is fully handed off
    bool close_requested = false;  // a Close requested and not yet handed off at all
    bool close_permitted = true;   // native Close state permits a Close
};
// Decision for one kernel handoff (§1.9, §1.17). write: now < D or no D. close_only:
// discard unsent application output and hand only the one Close (continue it if
// started); close is the latched cause's body when no Close was requested. abort:
// #1023 N-a (SO_LINGER {1,0}, single close path). teardown: native teardown (ii).
struct WriteGate {
    enum class Action { write, close_only, abort, teardown };
    Action action = Action::write;
    std::optional<CloseFrame> close;
};
class Transport {
  public:
    virtual ~Transport() = default;
    virtual Result<StartAccepted> start(Ingress &, std::unique_ptr<native_ws::Profile>,
                                        StartupObserver) = 0;
    virtual void handoff(ResponseLease) = 0;
    virtual void stop(StopDeadline, NetworkBarrierObserver) = 0;
};
class Ingress final {
  public:
    // Called only for actual connect/close events on the transport's owner.
    Result<PeerLease> connected();
    Result<Admitted> try_submit(const PeerLease &, std::span<const std::byte> correlation, RouteId,
                                std::span<const std::byte>);
    void disconnected(const PeerLease &) noexcept;
    // Correction 1, all on the peer's IO owner. mark_ordered precedes the peer's first
    // try_submit; refusal order §1.12 (wrong_thread, disconnected, stopping,
    // invalid_completion, unavailable, resource_limit).
    Result<Admitted> mark_ordered(const PeerLease &, OrderedWake);
    // Latches transport at a valid peer Close (#1023 N-c) or transport failure (§1.13).
    void transport_closed(const PeerLease &) noexcept;
    // One fence section: at most one native step on the FIFO head or diagnostic.
    Result<OrderedStep> ordered_step(const PeerLease &, NativeAdmission &);
    // Each kernel handoff's own fence section reads D (§1.9, §1.14, §1.17).
    Result<WriteGate> write_gate(const PeerLease &, const NativeWriteState &);
    // API-013 (rebase R5), IO owner of the peer only: an inert token naming one live
    // peer association. It reserves nothing and grants no authority; refusals
    // wrong_thread, disconnected, stopping.
    Result<AuthPeer> auth_peer(const PeerLease &);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit Ingress(std::unique_ptr<Impl>);
    ~Ingress();
    friend class Host;
};
namespace detail {
class AuthLatchAccess; // server-private (api_host_internal.hpp): RC10/RC15 auth latch
}
// EO A (#1467, owner 1306.4): production mode. The server program's one writer, borrowed for
// the Host's whole life on the same Qt owner. The Host never opens, closes or exposes it. At
// start it inspects the compiled successor catalog head (the sealed manifest's step count,
// never the reference manifest) and then reads Options::installation on that writer, both
// acknowledged normal commits, before storage activation; any other result refuses
// activation as in reference mode. At its writer barrier it calls `drain` once in place of a
// writer shutdown of its own; `drained` sets writer_barrier. The caller opens the writer with
// Options::writer_limits plus its own background reserve; Host work stays within
// pending_batches. No getter, test hook or readiness flag.
struct ProductionStore {
    SqliteWriter &writer;
    std::function<void(std::function<void()> drained)> drain;
};
// Construct, start and destroy on the Qt owner thread: the Host owns that
// thread's 10 ms fatal timer, which only the owner can stop.
class Host final {
  public:
    Host(Options, std::unique_ptr<Transport>, std::unique_ptr<CommandDispatcher>);
    // EO A: production mode (ProductionStore). Options::store_path must be empty
    // (invalid_options at start otherwise). The constructor above is reference mode, unchanged.
    Host(Options, std::unique_ptr<Transport>, std::unique_ptr<CommandDispatcher>, ProductionStore);
    ~Host();
    Host(const Host &) = delete;
    Host &operator=(const Host &) = delete;
    Result<StartAccepted> start(StartupObserver);
    void request_stop() noexcept;
    Inspection inspect() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend class testing::HostAccess;
    friend class subathon::server::session_clock::detail::HostBindingAccess;
    friend class detail::AuthLatchAccess;
};
} // namespace subathon::server::api_host
