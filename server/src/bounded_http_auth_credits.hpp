// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// PRIVATE first-party seam (#1127, API-013-NATIVE): the earlier AUTH capture credits of
// host-auth-continuations-v1.md C:84 and C:269-270 (HC37, C:627). Never installed or exported.
// #1127's own declaration (advisor 1127.4 point 4): the ingress fence, the restricted public
// header and the SDK are unchanged.
#include <subathon/server/bounded_http.hpp>

#include <cstdint>
#include <span>

namespace subathon::server::bounded_http::auth_credits {
// C:84: eight host-wide, one raw scope per peer.
inline constexpr U64 limit = 8;
// Creator thread, cold, before listener registration, at most once per Foundation. `routes`
// are AUTH route indices into the table given to create (SESSION-010's Binding::install_auth
// passes its AUTH routes). A request whose line binds one of them takes one credit after the
// route match and before method/target slot copy, field capture or body ownership; with none
// free, its peer is closed before any of those copies. A taken credit stays held, also for a
// request refused later, until that sequence's raw slots are wiped (or drained), and is
// returned after those wipes. invalid_config: an index outside the table; invalid_state: late
// or repeated; wrong_thread: off the creator thread.
Result<Done> install(Foundation &, std::span<const std::uint32_t> routes) noexcept;
// Any thread: the credits held now (0..limit). Nonsecret; read by tests (C:627, row 35.8).
U64 held(Foundation &) noexcept;
} // namespace subathon::server::bounded_http::auth_credits
