// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/server/api_host.hpp>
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
    virtual void handoff_peer(const void *, ResponseLease) = 0;
    virtual void configure(std::shared_ptr<const native_ws::ElapsedSource>, const Limits &) = 0;
    // Called once on the Qt owner before transport start.
    virtual void bind_fatal(FatalRelay) noexcept = 0;
};
bool signal_pending() noexcept;
// API-040 (#1020) for API-013 (#600): the auth admission latch of RC10 and RC15
// (host-auth-continuations-v1-rebase-corrections.md l.201-216, l.278-289). Qt owner only.
// One Engine::mutex section, the same lock in which mark_ordered checks the submitted
// latch and sets the ordered mark, so exactly one order holds:
// - an ordered peer, closed or not: ordered_peer; nothing is latched or reserved;
// - a closed peer: disconnected; nothing changes;
// - otherwise: the peer's submitted latch is set (idempotent) and admitted is returned;
//   from then on mark_ordered refuses invalid_completion permanently (§1.2, RC10).
// Off the Qt owner it reads and changes no host state and returns wrong_thread. It
// reserves nothing and checks no stop; try_begin_auth's other gates are #600's.
enum class AuthSubmission { admitted, ordered_peer, disconnected, wrong_thread };
AuthSubmission latch_auth_submission(Host &, const PeerLease &) noexcept;
// Host's server-private friend (api_host.hpp), like session_clock's HostBindingAccess:
// latch_auth_submission's only way to the host lock. No other use.
class AuthLatchAccess final {
  public:
    static AuthSubmission latch(Host &, const PeerLease &) noexcept;
};
} // namespace subathon::server::api_host::detail
