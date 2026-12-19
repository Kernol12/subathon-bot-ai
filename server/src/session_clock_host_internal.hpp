// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <functional>
#include <subathon/server/detail/session_clock_host.hpp>
#include <subathon/server/session_clock.hpp>
#include <thread>

namespace subathon::server::session_clock::detail {
enum class ScopeKind { body, completion };
struct ScopeState {
    const std::thread::id owner = std::this_thread::get_id();
    std::atomic<bool> live{true};
    ScopeKind kind;
    const void *record;
    std::uint64_t unit;
    std::weak_ptr<subathon::server::detail::SqliteWorkState> work;
    ScopeState(ScopeKind k, const void *r, std::uint64_t u) : kind(k), record(r), unit(u) {}
};
// Engine owns this single slot until destruction. No strong reference back to
// Engine, no history and no per-pending-unit allocation. Scope tokens are weak.
struct BindingState {
    const std::thread::id owner = std::this_thread::get_id();
    std::atomic<bool> alive{true};
    bool sampling = false;
    std::shared_ptr<CurrentSessionClock> source;
    std::shared_ptr<ScopeState> scope;
    std::function<bool(const void *, std::uint64_t, ScopeKind)> eligible;
};
// API-013 rebase R2: HostClock::bind for an auth stage body, through the host's existing
// binding (no second claim, so ordinary commands keep theirs). Null state or a context
// that is not the running unit's: a nonnull inert unavailable clock.
std::shared_ptr<CurrentSessionClock> bind_body(const std::shared_ptr<BindingState> &,
                                               const SqliteWorkContext &);
// SESSION-002 (R2 l.16-19): HostClock::bind_completion for the lifecycle unit's publication
// sample, through the same binding, on the host's private command handle. Outside the eligible
// matching last-unit completion: a nonnull inert unavailable clock.
std::shared_ptr<CurrentSessionClock> bind_completion(const std::shared_ptr<BindingState> &,
                                                     const api_host::CommandHandle &);
} // namespace subathon::server::session_clock::detail
