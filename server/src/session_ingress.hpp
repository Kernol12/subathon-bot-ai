// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-010 S3 (#893): binds the #591 capture lane to the reference GET path under
// the pinned S2 snapshot (contract r2, ordering steps 1-4). Private server header.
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
struct Handoff {
    Outcome outcome;
    Provenance provenance;
};

// The binding must outlive the Foundation's finish: both installed callbacks keep
// pointing at it until then.
class Binding {
  public:
    // Implements only the single #888 stock Caddy forwarding grammar, proxied mode;
    // direct and unspecified modes are refused. It does not resolve S2's opaque
    // Facts::forwarding_grammar, Facts::foundation or Facts::native_abi ids: host
    // composition (#894) must pair them with this binding or refuse.
    //
    // Cold only, on the creator thread before bh::register_listeners. Installs the
    // #591 account capture and a private request-start fence on the same Foundation.
    // `routes` is the exact table given to bh::create; the native route index is
    // interpreted only in it. `registry` is retained for every request-start check.
    // Returns null if either installation is refused.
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
    std::atomic<session_policy::Pin> current_;
    std::vector<Scope> scopes_; // IO0 only after install
};
} // namespace subathon::server::session_ingress
