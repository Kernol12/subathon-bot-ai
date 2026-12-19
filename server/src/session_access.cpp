// SPDX-License-Identifier: GPL-3.0-or-later
#include "session_access.hpp"

#include "session_host.hpp"

#include <optional>

namespace subathon::server::session_access {
namespace se = session_egress;

api_negotiation::Reply execute(const Composition &composition, std::size_t route,
                               const session_ingress::Handoff &handoff) {
    try {
        if (route >= composition.routes.size() || !composition.policy)
            return se::failure_reply(AccountTransportFailure::ingress_unavailable);
        // A reference refusal before credential preparation. The shipping advice already refuses
        // content-encoding, so only a body on the GET route reaches here: invalid syntax.
        const auto *result = std::get_if<AccountTransportResult>(&handoff.outcome);
        if (!result)
            return se::failure_reply(AccountTransportFailure::invalid_syntax);
        const auto &target = composition.routes[route];
        std::optional<api_negotiation::Reply> reply;
        const int dispatched = session_host::execute(
            *composition.policy, handoff, [&](const session_ingress::Handoff &current) {
                auto access = se::authorize(*composition.policy, current.provenance.pin, *result,
                                            composition.installation_ref, target.require_fresh,
                                            composition.resolve);
                if (auto *resolved = std::get_if<ResolvedAccountSession>(&access))
                    reply = target.handler(*resolved); // metadata for this execution only
                else
                    reply = std::get<api_negotiation::Reply>(std::move(access));
            });
        // ST l.426-427: the S4 entry found the request's pin no longer current.
        if (dispatched != 200 || !reply)
            return se::failure_reply(se::PolicyChanged{});
        return std::move(*reply);
    } catch (...) {
        return {}; // status 0: the host closes without output
    }
}

} // namespace subathon::server::session_access
