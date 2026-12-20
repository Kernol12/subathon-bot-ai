// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-010 S3 (#893): binds the #591 capture lane to the reference GET path under
// the pinned S2 snapshot (contract r2, ordering steps 1-4), and (route 1-A, #1129) runs
// the AUTH hook on an installed AUTH POST route; (#1266) the same hook carries a guarded
// route's second secret, the code/token. Private server header.
#include "session_policy.hpp"

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <subathon/server/account_capture.hpp>
#include <utility>
#include <variant>
#include <vector>

namespace subathon::server::session_ingress {
namespace bh = bounded_http;
namespace ac = account_capture;

// Reference preflight/primitive/media refusals checked BEFORE credential
// preparation. API-010 owns their public codes (400 and 415); this is private.
enum class ReferenceRefusal : std::uint8_t { invalid_primitive, unsupported_media };
using Outcome = std::variant<AccountTransportResult, ReferenceRefusal>;

// Private same-request provenance. Only the binding issues it; a public request,
// DTO or test cannot construct one that a later serialized check would accept.
// The peer port is ephemeral evidence, never a trust key. `fields` and `projection`
// are bounded nonsecret counts of the scoped request (field occurrences and
// method+target+12+H), carried for evidence reports only.
struct Provenance {
    session_policy::Pin pin; // the snapshot pinned at this request's start fence
    bh::U64 listener, connection, sequence;
    std::array<char, 46> peer_address;
    std::uint16_t peer_port;
    bh::U64 fields, projection;
};
// Trusted admitted registry from host composition (#894; synthetic in tests): S2's
// opaque Facts::native_artifact/profile ids -> the SHA-256 the running artifact and
// profile must carry (reading 893.3). Unknown or mismatched: unavailable, no handoff.
// Duplicate ids are refused (unavailable), fail-closed (893.3).
using Sha256 = std::array<std::byte, 32>;
struct AdmittedRegistry {
    std::vector<std::pair<session_policy::Identity, Sha256>> artifacts, profiles;
};
// Route 1-A (#1129; host-auth rebase part 2 §R4): the AUTH hook's ports. Host
// composition passes the host's reservation port and the compiled route decoder to the
// binding; SESSION-010 depends on neither the auth host nor a login wire format.
//
// One reserved auth job: the host's IO reservation of the permit, the request and
// first-stage records and one guarded, locked job allocation of max(length, 1) bytes.
// Destroying it unadopted wipes the whole allocation and releases the reservation
// (C:482, C:486), on whatever thread drops it.
class AuthReservation {
  public:
    virtual ~AuthReservation() = default;
    // The job's password bytes, exactly the reserved length (empty for 0).
    virtual std::span<std::byte> password() noexcept = 0;
    // #1266 (rebase part 2 §R4 "Second secret"): a guarded job's code/token bytes, exactly
    // the reserved length (empty for 0 and for a login job). The guarded allocation holds
    // max(length, 1) bytes, at most 256 (GE §5 "Job input").
    virtual std::span<std::byte> token() noexcept { return {}; }
};
// What the reservation port refused, recorded for the Qt step (rebase part 3 §R5 items 6,
// 11, 17, 18, 19 and 20). Nothing is reserved after any of them.
enum class AuthReservationRefusal : std::uint8_t {
    stopping,      // item 6: stop requested
    password_size, // item 11: over AuthLimits::password_bytes, before any job exists
    requests,      // item 17: auth requests at AuthLimits::requests
    busy,          // item 18: the one permit is held
    stage_records, // item 19: stage records full
    allocation,    // item 20: the guarded job allocation failed
    token_size     // item 11 (#1266): a guarded code/token over 256 bytes, before any job
};
using AuthReserved = std::variant<std::unique_ptr<AuthReservation>, AuthReservationRefusal>;
// The host's reservation port (§R4 step 3): the peer's IO owner calls it inside the live
// visit; one short step under the host lock that touches only in-memory admission resources.
class AuthReservationPort {
  public:
    virtual ~AuthReservationPort() = default;
    virtual AuthReserved reserve(std::size_t password_bytes) noexcept = 0;
    // #1266: one guarded job of both lengths, in the same one locked step (§R4 "Second
    // secret"). The default (a port with no second region) forwards an empty code to
    // `reserve` and refuses any other with `allocation`.
    virtual AuthReserved reserve_guarded(std::size_t password_bytes,
                                         std::size_t token_bytes) noexcept;
};
// The compiled two-pass route decoder (§R4 steps 2 and 4, C:295-297). Production has the
// port and no concrete decoder (#1280); tests use a test-only grammar.
class AuthRouteDecoder {
  public:
    virtual ~AuthRouteDecoder() = default;
    // Pass 1 over the borrowed body: syntax and the decoded password length; it keeps no
    // plaintext. nullopt refuses (malformed or trailing bytes).
    virtual std::optional<std::size_t> measure(std::span<const std::byte> body) noexcept = 0;
    // Pass 2: writes the decoded password straight into `password` (exactly the measured
    // length) and the original username selection (bounded nonsecret metadata, C:485).
    // false refuses; the hook then wipes the whole job and releases the reservation (C:483).
    virtual bool decode(std::span<const std::byte> body, std::span<std::byte> password,
                        std::string &selection) noexcept = 0;
};
// #1266: the guarded route decoder (§R4 "Second secret"), the same two-pass contract as
// AuthRouteDecoder for a route whose trusted compiled purpose is a guarded purpose (GE G1-G2).
// Production has the port and no concrete decoder (#1280); tests use a test-only grammar.
struct GuardedLengths {
    std::size_t password = 0, token = 0;
};
// Bounded nonsecret metadata of a guarded original; the grammar and bound are the decoder's.
struct GuardedSelection {
    std::string selection;
    std::optional<std::string> username; // only when the grammar carries one
};
class GuardedRouteDecoder {
  public:
    virtual ~GuardedRouteDecoder() = default;
    // Pass 1 over the borrowed body: syntax and both decoded lengths; it keeps no plaintext.
    // nullopt refuses (malformed or trailing bytes).
    virtual std::optional<GuardedLengths> measure(std::span<const std::byte> body) noexcept = 0;
    // Pass 2: writes the password and the code/token straight into their allocations (exactly
    // the measured lengths) and fills `selection`. false refuses; the hook then wipes both
    // allocations whole and releases the reservation (C:483).
    virtual bool decode(std::span<const std::byte> body, std::span<std::byte> password,
                        std::span<std::byte> token, GuardedSelection &selection) noexcept = 0;
};
// Which route reserved a job: a login job is no reservation for a guarded original, and a
// guarded job none for try_begin_auth (rebase part 3 §R5 item 9, #1266).
enum class AuthJobKind : std::uint8_t { login, guarded };
// The inert job handle the hook records in the handoff (§R4 step 5). It holds the reserved
// job and its selection, or the port's refusal, or nothing. Copies share one record, which
// the Qt step takes at most once (rebase part 3 §R5); when the last copy drops with the job
// still in it, the job is wiped and the reservation released.
class AuthJobHandle {
  public:
    struct Taken {
        std::unique_ptr<AuthReservation> job; // null when the port refused
        std::string selection;
        std::optional<AuthReservationRefusal> refusal;
        std::optional<std::string> username{}; // #1266: a guarded selection's username
        AuthJobKind kind = AuthJobKind::login; // #1266: the route that reserved it
    };
    // Takes the recorded job or refusal once, from any copy; nullopt when none was recorded
    // or it was already taken.
    std::optional<Taken> take() const noexcept;
    // Whether a job or refusal is recorded and not yet taken.
    bool pending() const noexcept;

  private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
    friend struct AuthHook;
};
// The AUTH hook's IO step (§R4 steps 1-5), run inside Binding::visit for a route whose
// trusted compiled purpose is AUTH, after the registry, `bound` and guard checks.
struct AuthHook {
    // C:299-300: the largest raw AUTH body; a longer one refuses before pass 1.
    static constexpr std::size_t body_bytes = 4096;
    std::shared_ptr<AuthRouteDecoder> decoder;
    std::shared_ptr<AuthReservationPort> port;
    std::shared_ptr<GuardedRouteDecoder> guarded{}; // #1266: null when no guarded route exists
    // `scope` is the request's start-fence pin, `current` the binding's current pin. Pin
    // check, pass 1, reservation, pass 2, handle. An empty handle: refused before the
    // reservation (null, superseded or suspended pin, body over 4096 bytes, pass 1) or after
    // it by pass 2, with the reservation already released. `guarded_route` (#1266) runs the
    // guarded decoder and reserves the password and the code/token together.
    AuthJobHandle run(const session_policy::Pin &scope, const session_policy::Pin &current,
                      std::span<const std::byte> body, bool guarded_route = false) const noexcept;
};
struct Handoff {
    Outcome outcome;
    Provenance provenance;
    AuthJobHandle job = {}; // route 1-A: set only by the AUTH hook
};
// Route 1-A (#1129). Inline: the binding's library and the auth host's library (which does
// not link the binding) both use the handle.
namespace detail {
// Overwrites `bytes` with zeros through volatile stores, so the wipe is not optimized away.
inline void wipe(std::span<std::byte> bytes) noexcept {
    volatile std::byte *p = bytes.data();
    for (std::size_t i = 0; i < bytes.size(); ++i)
        p[i] = std::byte{0};
}
} // namespace detail
// The one record every copy of a handle shares. Its fields are written once by the hook
// before the handle leaves it, and moved out once by the copy that wins `taken`.
struct AuthJobHandle::Shared {
    std::unique_ptr<AuthReservation> job;
    std::string selection;
    std::optional<AuthReservationRefusal> refusal;
    std::optional<std::string> username;
    AuthJobKind kind = AuthJobKind::login;
    std::atomic<bool> taken{false};
    // The last copy dropped with the job still in it: wipe the job (both secrets of a guarded
    // job, #1266), then its reservation is released (C:482, C:486).
    ~Shared() {
        if (job) {
            detail::wipe(job->password());
            detail::wipe(job->token());
        }
    }
};
inline std::optional<AuthJobHandle::Taken> AuthJobHandle::take() const noexcept {
    if (!shared_ || shared_->taken.exchange(true))
        return std::nullopt;
    return Taken{std::move(shared_->job), std::move(shared_->selection), shared_->refusal,
                 std::move(shared_->username), shared_->kind};
}
inline bool AuthJobHandle::pending() const noexcept { return shared_ && !shared_->taken.load(); }
inline AuthReserved AuthReservationPort::reserve_guarded(std::size_t password_bytes,
                                                         std::size_t token_bytes) noexcept {
    if (token_bytes == 0)
        return reserve(password_bytes);
    return AuthReservationRefusal::allocation;
}
inline AuthJobHandle AuthHook::run(const session_policy::Pin &scope,
                                   const session_policy::Pin &current,
                                   std::span<const std::byte> body,
                                   bool guarded_route) const noexcept {
    // Step 1: the pin (null, superseded or suspended refuses), then the raw body ceiling. A
    // guarded route needs the guarded decoder (none in production, #1280).
    if (!scope || scope != current || !port || (guarded_route ? !guarded : !decoder) ||
        body.size() > body_bytes)
        return {};
    // Step 2: pass 1 over the borrowed body; it owns no plaintext.
    std::size_t password_length = 0, token_length = 0;
    if (guarded_route) {
        const auto lengths = guarded->measure(body);
        if (!lengths)
            return {};
        password_length = lengths->password;
        token_length = lengths->token;
    } else {
        const auto length = decoder->measure(body);
        if (!length)
            return {};
        password_length = *length;
    }
    AuthJobHandle out;
    try {
        out.shared_ = std::make_shared<AuthJobHandle::Shared>();
    } catch (...) {
        return {}; // nothing reserved yet
    }
    out.shared_->kind = guarded_route ? AuthJobKind::guarded : AuthJobKind::login;
    // Step 3: the host's reservation (both secrets of a guarded route in the same step); a
    // refusal is recorded for the Qt step.
    auto reserved = guarded_route ? port->reserve_guarded(password_length, token_length)
                                  : port->reserve(password_length);
    if (const auto *refusal = std::get_if<AuthReservationRefusal>(&reserved)) {
        out.shared_->refusal = *refusal;
        return out;
    }
    auto &job = std::get<std::unique_ptr<AuthReservation>>(reserved);
    if (!job)
        return {};
    // Step 4: pass 2 straight into the job. On failure the written bytes are wiped and the
    // reservation is released (C:483) when `reserved` leaves, before the visit returns.
    const auto password = job->password();
    const auto token = job->token();
    if (guarded_route) {
        GuardedSelection selection;
        if (password.size() != password_length || token.size() != token_length ||
            !guarded->decode(body, password, token, selection)) {
            detail::wipe(password);
            detail::wipe(token);
            return {};
        }
        out.shared_->selection = std::move(selection.selection);
        out.shared_->username = std::move(selection.username);
    } else {
        std::string selection;
        if (password.size() != password_length || !decoder->decode(body, password, selection)) {
            detail::wipe(password);
            return {};
        }
        out.shared_->selection = std::move(selection);
    }
    // Step 5: the inert handle.
    out.shared_->job = std::move(job);
    return out;
}

// The binding must outlive the Foundation's finish: its three installed callbacks
// (request-start fence, AUTH capture-credit route set, account capture) keep
// pointing at it until then.
class Binding {
  public:
    // Implements only the single #888 stock Caddy forwarding grammar, proxied mode;
    // direct and unspecified modes are refused. It does not resolve S2's opaque
    // Facts::forwarding_grammar, Facts::foundation or Facts::native_abi ids: host
    // composition (#894) must pair them with this binding or refuse.
    //
    // Cold only, on the creator thread before bh::register_listeners. Installs the
    // #591 account capture and a private request-start fence on the same Foundation,
    // and (#1127, C:84) the AUTH capture-credit route set: this binding's AUTH and
    // guarded routes, which install_auth fills before listener registration.
    // `routes` is the exact table given to bh::create; the native route index is
    // interpreted only in it. `registry` is retained for every request-start check.
    // Returns null if any of the three installations is refused, after a cold unwind
    // of the ones already made.
    static std::unique_ptr<Binding> install(bh::Foundation &foundation,
                                            std::span<const bh::Route> routes,
                                            AdmittedRegistry registry);
    // Any thread. Request starts after return pin `pin`; a request already past its
    // start fence keeps the snapshot it pinned. A null pin closes admission.
    void publish(session_policy::Pin pin) noexcept;
    // Any thread. No new request start pins a snapshot until the next publish; one
    // that reaches its start fence is refused unavailable or closed safely.
    void suspend() noexcept;
    // IO0, inside the ordinary request callback, after any reply commit. Retires the
    // raw request, obtains the synchronous cleanup disposition for this live
    // peer/sequence, revokes the scope and returns that request's own handoff. Empty
    // when no scope matched, cleanup failed or the request was cancelled/stopped.
    std::optional<Handoff> release(bh::Request &request) noexcept;
    // Route 1-A (#1129): installs the AUTH hook as a member of this binding, with no second
    // capture install. Cold only, once, before bh::register_listeners. `routes` are the
    // indices into the install table whose trusted compiled purpose is AUTH: there POST with
    // a raw body of at most AuthHook::body_bytes is allowed; every other route keeps the
    // GET-only and empty-body checks, except a protected POST route (install_protected_post,
    // #1463). false: refused (already installed, an index outside the table, or a missing
    // decoder or port); nothing changes. `guarded_routes` (#1266) are
    // the indices whose trusted compiled purpose is a guarded purpose, decoded by
    // `hook.guarded` in the same one cold call; refused when non-empty without `hook.guarded`,
    // when an index is outside the table or when it is also in `routes`.
    bool install_auth(std::vector<std::uint32_t> routes, AuthHook hook,
                      std::vector<std::uint32_t> guarded_routes = {});
    // #1463 (rebase part 2 "Methods and bodies"): the protected POST routes. Cold only, once,
    // before bh::register_listeners and after any install_auth. `routes` are the indices into
    // the install table of protected-access routes the host composed as protected POST routes:
    // there POST with a raw body (at most the route's foundation body ceiling of 4096 bytes) is
    // allowed, no AUTH hook runs, and the reference POST representation checks apply: exactly
    // one Content-Type `application/json`, else unsupported_media. false: refused (already
    // installed, empty, an index outside the table, or an AUTH or guarded index); nothing
    // changes.
    bool install_protected_post(std::vector<std::uint32_t> routes);

    Binding(const Binding &) = delete;
    Binding &operator=(const Binding &) = delete;

  private:
    // One IO0-owned request scope per Foundation peer slot, keyed to the live
    // connection and sequence pinned at its start fence.
    struct Scope {
        bool live = false;
        bh::U64 connection = 0, sequence = 0;
        session_policy::Pin pin;
        std::optional<Handoff> handoff;
    };
    Binding() = default;
    static void start(void *, bh::U64 slot, bh::U64 connection, bh::U64 sequence) noexcept;
    static void retired(void *, bh::U64 slot) noexcept;
    static void capture(void *, ac::CaptureLease);
    static void visit(void *, ac::CaptureView);
    Scope *find(bh::U64 connection, bh::U64 sequence) noexcept;

    std::vector<std::pair<std::string, std::string>> routes_; // method, escaped target
    AdmittedRegistry registry_;
    std::vector<std::uint32_t> auth_routes_;    // route 1-A, cold
    std::vector<std::uint32_t> guarded_routes_; // #1266, cold
    std::vector<std::uint32_t> post_routes_;    // #1463, cold
    std::optional<AuthHook> auth_;
    std::atomic<session_policy::Pin> current_;
    std::vector<Scope> scopes_; // IO0 only after install
};
} // namespace subathon::server::session_ingress
