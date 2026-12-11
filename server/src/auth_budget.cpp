// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) tests stage: interface stub. Every D is unknown until the implementation
// stage (TB §2-§3).
#include "auth_budget.hpp"

namespace subathon::server::api_host::auth {
std::optional<std::uint64_t> edge_deadline(const EdgeIdentity &, const session_ingress::Handoff &,
                                           const FirstRead &) noexcept {
    return std::nullopt;
}
// Fail closed (606.12 Q2): attaches nothing, so D stays unknown.
void attach_foundation_first_read(AuthPeer &, bounded_http::Request &) noexcept {}
} // namespace subathon::server::api_host::auth
