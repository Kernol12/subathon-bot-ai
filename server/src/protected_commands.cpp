// SPDX-License-Identifier: GPL-3.0-or-later
// #560 (H1, advisor 560.7 O7): the Qt access step of a composed command route. The transport
// itself, with both route kinds, is in api_host_drogon.cpp.
#include "protected_commands.hpp"

#include "session_host.hpp"

#include <optional>

namespace subathon::server::protected_commands {
namespace se = session_egress;

// The order of session_access::execute; only a resolved session's outcome differs.
Access access(const session_access::Composition &composition, std::uint32_t route,
              bool require_fresh, const session_ingress::Handoff &handoff) {
    try {
        if (!composition.policy)
            return se::failure_reply(AccountTransportFailure::ingress_unavailable);
        // A reference refusal before credential preparation (the binding's GET checks): invalid
        // syntax.
        const auto *result = std::get_if<AccountTransportResult>(&handoff.outcome);
        if (!result)
            return se::failure_reply(AccountTransportFailure::invalid_syntax);
        std::optional<Access> out;
        const int dispatched = session_host::execute(
            *composition.policy, handoff, [&](const session_ingress::Handoff &current) {
                auto access =
                    se::authorize(*composition.policy, current.provenance.pin, *result,
                                  composition.installation_ref, require_fresh, composition.resolve);
                if (std::holds_alternative<ResolvedAccountSession>(access)) {
                    // authorize resolves only a prepared session; its digest is the lookup.
                    const auto &prepared = std::get<PreparedTransportSession>(*result);
                    out = protected_route::encode_command(
                        {route, {composition.installation_ref, prepared.digest}});
                } else
                    out = std::get<api_negotiation::Reply>(std::move(access));
            });
        // ST l.426-427: the S4 entry found the request's pin no longer current.
        if (dispatched != 200 || !out)
            return se::failure_reply(se::PolicyChanged{});
        return std::move(*out);
    } catch (...) {
        return api_negotiation::Reply{}; // status 0: the transport closes without output
    }
}

} // namespace subathon::server::protected_commands
