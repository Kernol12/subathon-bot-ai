// SPDX-License-Identifier: GPL-3.0-or-later
#include "session_access.hpp"

namespace subathon::server::session_access {

// #264 phase T stub (fail-closed): the composition is ignored, so no protected route exists and
// no binding is installed; every protected request is refused by the plain host. Phase C
// replaces this body.
api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition) {
    return api_host::make_drogon_transport(std::move(options), std::move(observer));
}

} // namespace subathon::server::session_access
