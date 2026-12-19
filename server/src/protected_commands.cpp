// SPDX-License-Identifier: GPL-3.0-or-later
// #560 phase T stub (fail closed): the command routes are composed as #264 protected routes
// whose handler answers status 0, so each one runs the shipped access step and then closes
// without output. Phase C moves the real factory into api_host_drogon.cpp.
#include "protected_commands.hpp"

namespace subathon::server::protected_commands {

api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition composition) {
    if (composition.in_flight == 0)
        return api_host::Failure::invalid_options;
    for (const auto &command : composition.commands) {
        if (command.target.empty())
            return api_host::Failure::invalid_options;
        composition.access.routes.push_back(
            {command.target, command.require_fresh,
             [](const ResolvedAccountSession &) { return api_negotiation::Reply{}; }});
    }
    return session_access::make_drogon_transport(std::move(options), std::move(observer),
                                                 std::move(composition.access));
}

} // namespace subathon::server::protected_commands
