// SPDX-License-Identifier: GPL-3.0-or-later
// API-014 (#603) test-only seams, declared and defined only in test targets (GE G2, G3, P15;
// the symbol and link check of the test review). Rows that use them have evidence level
// "simulated" (GE Z2): they establish host guard/forwarding behaviour only.
#pragma once
#include "api_host_auth.hpp"

namespace subathon::server::api_host::auth::testing {
// G2: what the simulated network producer fills for one original. `username` is set only when
// the original selection includes one (M3, P2/P6); `actor` is the account of the current
// session the purpose's guard admits (G5, network M5-M9); `target` is the M7/M8 original target.
struct SimulatedGuardedInput {
    std::optional<std::string> username;
    std::string selection, password, token, actor, target;
};
using SimulatedGuardedProducer =
    std::function<std::optional<SimulatedGuardedInput>(const si::Handoff &)>;
// #1266 (N13): the guarded leaves of one live request, read under the host lock.
struct GuardedLeaves {
    std::optional<GuardedPurpose> guarded;
    bool console = false;
    std::optional<std::string> username;
    std::string actor, target;
    std::optional<std::string> candidate, recovery_target;
    unsigned guarded_stages = 0;
    std::optional<AuthFailure> closing;
};
// One storage call of a host adapter (P1-P5) or of F5, reported immediately before the call.
struct StorageCall {
    std::string operation; // the SqliteAccountSessionUnit member name
    std::string installation_ref, account_ref;
};
using InstallationRead = AccountSessionRead<StoredInstallationFacts>;
class GuardedAccess final {
  public:
    static void register_simulated_input(AuthHost &, SimulatedGuardedProducer);
    // G3: the simulated console adapter's scope for one admission call.
    static ConsoleIssuerScope console_scope(AuthHost &);
    static void observe_storage(AuthHost &, std::function<void(const StorageCall &)>);
    // ER00/ER39 fault injection: the next F5 read answers this instead of storage; one-shot.
    static void inject_installation_read(AuthHost &, InstallationRead);
    // G5: the candidate account key bound to this original, once bound.
    static std::optional<std::string> bound_candidate(const AuthRequestHandle &);
    // #1266 (N13): the guarded leaves of every live request, in admission order.
    static std::vector<GuardedLeaves> leaves(const AuthHost &);
};
// P15: the simulated ACCESS-001 candidate-key producer (evidence level "simulated").
class SimulatedCandidateKeys final : public CandidateKeyPort {
  public:
    std::vector<std::string> keys{"N", "N2"}; // yielded in order, one per call
    std::optional<AuthResult<PortRead<CandidateAccountKey>>> answer; // overrides keys
    unsigned calls = 0;
    AuthResult<PortRead<CandidateAccountKey>> next_candidate_account_key() override {
        const auto index = calls++;
        if (answer)
            return *answer;
        return PortRead<CandidateAccountKey>{CandidateAccountKey{keys.at(index)}};
    }
};
} // namespace subathon::server::api_host::auth::testing
