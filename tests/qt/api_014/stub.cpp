// SPDX-License-Identifier: GPL-3.0-or-later
// API-014 tests only: inert definitions of the proposed guarded surface (GE §2 refined under
// Z1), linked into the API-014 test target and never into subathon_api_host_auth (API-013
// T1a stub precedent). Each guarded entry answers NotImplemented and reserves nothing, so every
// row fails at its own first guarded call (intended red), not at link time. The seams record
// nothing. The implementation stage replaces this file with seams over the host state.
#include "guarded_access.hpp"

namespace subathon::server::api_host::auth {
struct ConsoleIssuerScope::Impl {};
ConsoleIssuerScope::ConsoleIssuerScope(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ConsoleIssuerScope::ConsoleIssuerScope(ConsoleIssuerScope &&) noexcept = default;
ConsoleIssuerScope &ConsoleIssuerScope::operator=(ConsoleIssuerScope &&) noexcept = default;
ConsoleIssuerScope::~ConsoleIssuerScope() = default;

AuthHost::AuthHost(Host &h, session_policy::Policy &p, AuthPorts ports, GuardedPorts)
    : AuthHost(h, p, std::move(ports)) {}
AuthResult<AuthRequestHandle> AuthHost::try_begin_guarded(AuthPeer, const si::Handoff &,
                                                          GuardedPurpose) {
    return NotImplemented{};
}
AuthResult<AuthRequestHandle> AuthHost::try_begin_console(ConsoleIssuerScope &, GuardedPurpose) {
    return NotImplemented{};
}
AuthResult<std::uint64_t> AuthRequestHandle::try_guarded_stage(GuardedStage,
                                                               std::span<const std::byte>) {
    return NotImplemented{};
}

void testing::GuardedAccess::register_simulated_input(AuthHost &, SimulatedGuardedProducer) {}
ConsoleIssuerScope testing::GuardedAccess::console_scope(AuthHost &) {
    return ConsoleIssuerScope(std::make_unique<ConsoleIssuerScope::Impl>());
}
void testing::GuardedAccess::observe_storage(AuthHost &, std::function<void(const StorageCall &)>) {
}
void testing::GuardedAccess::inject_installation_read(AuthHost &, InstallationRead) {}
std::optional<std::string> testing::GuardedAccess::bound_candidate(const AuthRequestHandle &) {
    return std::nullopt;
}
} // namespace subathon::server::api_host::auth
