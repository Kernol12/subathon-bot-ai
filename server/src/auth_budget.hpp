// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606): the bundled-edge AUTH-route transport budget of
// docs/contracts/auth-route-transport-budget-v1.md (TB) §2-§5, owner decision AK = D.
// Server-private additive surface of the auth host (api_host_auth.hpp); this header is its
// contract (advisor 606.1 Q2). The producer has no log site, owns no secret and allocates
// nothing after composition (TB l.181-185, l.199-200).
#pragma once
#include "session_ingress.hpp"

#include <cstdint>
#include <optional>

namespace subathon::server::api_host {
class AuthPeer;
}
namespace subathon::server::api_host::auth {
// TB l.53-55: E, the response budget of the admitted bundled edge (its server write_timeout).
// A fact of the registered edge identity, never read from a request.
inline constexpr std::uint64_t edge_budget_ms = 15000;

// TB §3: the one admitted bundled edge, selected by identity, never by a copied value: the
// pinned Caddy binary (Facts::edge_artifact), the template admitted under #1206 (Facts::
// edge_config; bundled-edge-upstream-v1 D3) and the #888 stock forwarding grammar that
// SESSION-010 implements (Facts::forwarding_grammar).
struct EdgeIdentity {
    session_policy::Identity artifact = 0, config = 0, grammar = 0;
};
// AuthHost::register_budget's success value.
struct BudgetRegistered {};

// TB §2-§4: what Q's IO owner observed for Q, read in the IO0 callback of Q's SESSION-010
// release, keyed by the foundation's (listener, connection, sequence). The foundation
// observation itself is owner item CG; tests supply it as labelled simulated input. Every
// value is a host elapsed instant in nanoseconds and nonsecret (TB l.199).
struct FirstRead {
    std::uint64_t listener = 0, connection = 0, sequence = 0;
    // A: the sample at the positive read that started Q. nullopt for a buffered or pipelined
    // successor (TB l.49-52); a later sample never stands in for it.
    std::optional<std::uint64_t> anchor = std::nullopt;
    // R = A + request_ms: the foundation request deadline, anchored with A (TB l.151-154).
    std::optional<std::uint64_t> request_deadline = std::nullopt;
    // H: the earliest other host network deadline the IO owner exposes for Q's response at
    // admission, if any (TB l.161-162). A later or shorter one stays with the IO owner alone
    // (TB l.144-148).
    std::optional<std::uint64_t> exposed_deadline = std::nullopt;
};

// The producer (TB §2-§3): D = A + E, or nullopt (unknown). D is known only when all hold:
// - read's key equals handoff.provenance's (listener, connection, sequence) exactly;
// - A is known;
// - the handoff pin's Facts are mode proxied, with registered's forwarding grammar,
//   edge_artifact and edge_config, every id nonzero;
// - A + E fits in U64 nanoseconds (no saturation or wrap).
// It reads no request field, header, body or target, and checks no policy currency (the
// existing check stays the only one, TB l.127-129). Pure, any thread.
std::optional<std::uint64_t> edge_deadline(const EdgeIdentity &registered,
                                           const session_ingress::Handoff &handoff,
                                           const FirstRead &read) noexcept;

// The producer step in the transport's IO0 request callback (TB §3; bounded-http-foundation
// R4 correction 20; advisor 606.12 Q2): bounded_http::take_first_read(request); any non-value
// result (unavailable, wrong_thread, NI) leaves the token with an unknown A; a value becomes
// FirstRead{its key, anchor, request_deadline, no exposed H} and is attached with
// AuthHost::attach_first_read. Call it on the peer's IO owner, inside the IO0 callback of Q's
// SESSION-010 release, before that callback returns, once per token: an attach off the IO
// owner, after the callback or a second time leaves D unknown (606.4 item 1).
void attach_foundation_first_read(AuthPeer &token, bounded_http::Request &request) noexcept;
} // namespace subathon::server::api_host::auth
