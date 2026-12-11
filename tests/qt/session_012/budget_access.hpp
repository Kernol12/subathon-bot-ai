// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) test-only seam (advisor 606.2 item 3): the simulated password producer
// that T1's admitted rows need, and nothing else. Declared and defined only in #606's test
// targets. It never registers a budget; the budget always comes from the real producer under
// test (AuthHost::register_budget). Rows that use it are evidence level "simulated".
#pragma once
#include "api_host_auth.hpp"

#include <functional>
#include <string>

namespace subathon::server::api_host::auth::testing {
class BudgetAccess final {
  public:
    // Every admission's input is the synthetic selection with the password it returns.
    static void register_simulated_producer(AuthHost &, std::function<std::string()> password);
};
} // namespace subathon::server::api_host::auth::testing
