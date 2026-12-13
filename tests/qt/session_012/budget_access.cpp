// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) tests only: the testing::BudgetAccess definition. It fills the auth host's
// empty production producer slot through the server-private state header; no production
// library compiles it.
#include "budget_access.hpp"
#include "api_host_auth_state.hpp"

namespace subathon::server::api_host::auth {
void testing::BudgetAccess::register_simulated_producer(AuthHost &h,
                                                        std::function<std::string()> password) {
    h.impl_->state->producer = [p = std::move(password)](const si::Handoff &) {
        return std::optional<detail::ProducedInput>{detail::ProducedInput{"alice", p()}};
    };
}
} // namespace subathon::server::api_host::auth
