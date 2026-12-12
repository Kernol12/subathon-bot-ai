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
    std::uint64_t stage_copy_bytes = 0; // retained stage command/reply copies (C:77)
    bool permit_held = false;
    // every per-worker floor entry retained for this host's auth state
    std::uint64_t worker_floors = 0;
};
class AuthAccess final {
  public:
    static void register_simulated_producer(AuthHost &, SimulatedProducer);
    static void register_simulated_budget(AuthHost &, SimulatedBudget);
    static AuthInspection inspect(const AuthHost &);
    // 600.13 Q1: the next actual writer admission (enqueue_work) refuses with the given
    // error at its real refusal path; one-shot. Test targets only.
    static void refuse_next_writer_admission(AuthHost &, StorageError);
    // 600.13 Q4: called with the whole job allocation immediately before it is freed
    // (C:519-521), on the thread that frees it. It only observes; it never changes when or
    // whether the wipe happens.
    static void observe_job_release(AuthHost &, std::function<void(std::span<const std::byte>)>);
    // RC17: Q's original installation facts, once established.
    static std::optional<StoredInstallationFacts> original_facts(const AuthRequestHandle &);
    // #1225 (600.53 Q1 rule): a weak observation of Q's elapsed control, the one record that
    // Q's request, every AuthElapsed facade of Q and every worker floor retained for Q's job
    // (on any thread) each keep alive. It expires once none of them holds the control any
    // more. Empty when Q was never given a control.
    static std::weak_ptr<const void> elapsed_control(const AuthRequestHandle &);
};
} // namespace subathon::server::api_host::auth::testing
