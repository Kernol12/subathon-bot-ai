// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606): the bundled-edge budget producer (auth_budget.hpp, TB §2-§3).
#include "auth_budget.hpp"

#include <limits>

namespace subathon::server::api_host::auth {
std::optional<std::uint64_t> edge_deadline(const EdgeIdentity &registered,
                                           const session_ingress::Handoff &handoff,
                                           const FirstRead &read) noexcept {
    constexpr std::uint64_t e = edge_budget_ms * 1000000;
    const auto &p = handoff.provenance;
    if (read.listener != p.listener || read.connection != p.connection ||
        read.sequence != p.sequence || !read.anchor || !p.pin)
        return std::nullopt;
    const auto &f = p.pin->facts;
    if (f.mode != session_policy::Facts::Mode::proxied || !registered.artifact ||
        !registered.config || !registered.grammar || f.forwarding_grammar != registered.grammar ||
        f.edge_artifact != registered.artifact || f.edge_config != registered.config)
        return std::nullopt;
    if (*read.anchor > std::numeric_limits<std::uint64_t>::max() - e)
        return std::nullopt; // A + E overflows: no saturation or wrap
    return *read.anchor + e;
}
} // namespace subathon::server::api_host::auth
