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
// #1129 H3 (additive): the leaves of one admitted request Q that E20
// (RealAdmissionEqualsSimulated) compares, read under the shipped lock order (host mutex,
// then the control's floor mutex). `peer_io` is the admitted peer's IO owner serial; `qt` and
// `io` are the elapsed control's owner serials; `workers` the linked worker floors' values.
struct RequestLeaves {
    std::uint64_t id = 0;
    AuthPurpose purpose{};
    bool peer_live = false;
    std::uint64_t peer_io = 0;
    session_policy::Pin pin;
    std::string selection;
    RequestState state{};
    std::optional<AuthFailure> cause;
    std::uint64_t lease_deadline = 0, pipeline_deadline = 0;
    bool pipeline_live = false, first_record = false, stage_open = false;
    std::uint64_t attempts = 0, live_stages = 0;
    std::optional<StoredInstallationFacts> facts;
    std::optional<DirectoryEntry> entry;
    bool success_barred = false, failed = false;
    std::vector<std::byte> job; // the job's password bytes (job_length of them)
    bool job_allocated = false;
    std::uint64_t borrows = 0;
    bool work_ended = false, permit = false, released = false;
    std::optional<AuthFailure> revoke;
    bool control = false; // an elapsed control exists
    std::uint64_t qt = 0, io = 0;
    std::optional<std::uint64_t> last_qt, last_io;
    std::vector<std::optional<std::uint64_t>> workers;
    bool retired = false;
};
class AuthAccess final {
  public:
    // #1129 H3 (additive): the leaves of every live request, in admission order.
    static std::vector<RequestLeaves> requests(const AuthHost &);
    // #1129 H3 (additive): the host's Qt reader floor State::qt_last ([Qt]: Qt owner only).
    static std::optional<std::uint64_t> qt_last(const AuthHost &);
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
