// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// PRIVATE first-party seam (#1127, API-013-NATIVE): the earlier AUTH capture credits of
// host-auth-continuations-v1.md C:84 and C:269-270 (HC37, C:627). Never installed or exported.
// #1127's own declaration (advisor 1127.4 point 4): the ingress fence, the restricted public
// header and the SDK are unchanged.
#include <subathon/server/bounded_http.hpp>

#include <cstdint>

namespace subathon::server::bounded_http::auth_credits {
// C:84: eight host-wide, one raw scope per peer.
inline constexpr U64 limit = 8;
// The AUTH route set. `auth` answers whether a route index of the table given to create binds
// an AUTH route. IO0, synchronous, noexcept, allocation-free; the answers are fixed before
// listener registration.
struct Routes {
    const void *owner;
    bool (*auth)(const void *, std::uint32_t route) noexcept;
};
// Creator thread, cold, before listener registration, at most one owner. A null owner or
// function removes a cold installation (used to unwind a failed composition).
// SESSION-010's Binding::install installs the set that Binding::install_auth fills (its AUTH
// and guarded routes); before install_auth no route is an AUTH route.
// A request whose line binds an AUTH route takes one credit after the route match and before
// method/target slot copy, field capture or body ownership; with none free, its peer is closed
// before any of those copies. A taken credit stays held, also for a request refused later,
// until that sequence's raw slots and body are wiped (drained), and is returned after those
// wipes; a failed wipe keeps it. invalid_state: late or a second owner; wrong_thread: off the
// creator thread.
Result<Done> install(Foundation &, Routes) noexcept;
// Any thread: the credits held now (0..limit). Nonsecret; read by tests (C:627, row 35.8).
U64 held(Foundation &) noexcept;
} // namespace subathon::server::bounded_http::auth_credits
