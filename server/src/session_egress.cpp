// SPDX-License-Identifier: GPL-3.0-or-later
#include "session_egress.hpp"

namespace subathon::server::session_egress {

// #264 phase T stub (fail-closed): no reply is formed (status 0 closes without output) and no
// session is ever authorized. Phase C replaces both bodies.
api_negotiation::Reply failure_reply(const Observation &) { return {}; }

Access authorize(session_policy::Policy &, const session_policy::Pin &,
                 const AccountTransportResult &, std::string_view, bool, const Resolve &) {
    return api_negotiation::Reply{};
}

} // namespace subathon::server::session_egress
