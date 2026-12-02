// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600) test-only seams, declared and defined only in test targets (rebase R4,
// R600C-3; G4). The simulated producer is the only path to a successful try_begin_auth;
// rows that use it are evidence level "simulated", never "integrated" (#1129 converts).
#pragma once
#include "api_host_auth.hpp"

namespace subathon::server::api_host::auth::testing {
struct SimulatedInput {
    std::string selection, password;
};
using SimulatedProducer = std::function<std::optional<SimulatedInput>(const si::Handoff &)>;
// Absolute edge deadline in elapsed nanoseconds, or nullopt when unknown (C:81, C:124).
using SimulatedBudget = std::function<std::optional<std::uint64_t>()>;
struct AuthInspection {
    std::uint64_t requests = 0, stage_records = 0, jobs = 0;
    std::uint64_t permit_acquisitions = 0, permit_releases = 0;
    bool permit_held = false;
};
class AuthAccess final {
  public:
    static void register_simulated_producer(AuthHost &, SimulatedProducer);
    static void register_simulated_budget(AuthHost &, SimulatedBudget);
    static AuthInspection inspect(const AuthHost &);
    // RC17: Q's original installation facts, once established.
    static std::optional<StoredInstallationFacts> original_facts(const AuthRequestHandle &);
};
} // namespace subathon::server::api_host::auth::testing
