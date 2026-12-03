// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 tests only: inert definitions of the proposed auth surface, linked into the
// API-013 test targets and never into subathon_api_host (API-040 stub precedent). Each
// operation reports an inert success and changes nothing: no association, permit, stage,
// body or reply. So every row fails at its own oracle (intended red), not at link time or
// in a shared helper. The implementation stage replaces this file.
#include "auth_access.hpp"

namespace subathon::server::api_host {
struct AuthPeer::Impl {};
AuthPeer::AuthPeer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthPeer::AuthPeer(AuthPeer &&) noexcept = default;
AuthPeer &AuthPeer::operator=(AuthPeer &&) noexcept = default;
AuthPeer::~AuthPeer() = default;
Result<AuthPeer> Ingress::auth_peer(const PeerLease &) { return AuthPeer(nullptr); }
} // namespace subathon::server::api_host

namespace subathon::server::api_host::auth {
struct AuthJob::Impl {};
AuthJob::AuthJob(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthJob::AuthJob(AuthJob &&) noexcept = default;
AuthJob &AuthJob::operator=(AuthJob &&) noexcept = default;
AuthJob::~AuthJob() = default;
std::span<const std::byte> AuthJob::password() const { return {}; }

struct AuthRequestHandle::Impl {};
AuthRequestHandle::AuthRequestHandle(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthRequestHandle::AuthRequestHandle(AuthRequestHandle &&) noexcept = default;
AuthRequestHandle &AuthRequestHandle::operator=(AuthRequestHandle &&) noexcept = default;
AuthRequestHandle::~AuthRequestHandle() = default;
AuthResult<std::uint64_t> AuthRequestHandle::try_stage(StageKind, std::span<const std::byte>) {
    static std::uint64_t next = 0;
    return ++next;
}
AuthResult<AuthJob> AuthRequestHandle::job() { return AuthJob(nullptr); }
struct AuthElapsed::Impl {};
AuthElapsed::AuthElapsed(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}
AuthElapsed::AuthElapsed(const AuthElapsed &) = default;
AuthElapsed &AuthElapsed::operator=(const AuthElapsed &) = default;
AuthElapsed::~AuthElapsed() = default;
AuthResult<std::uint64_t> AuthElapsed::read() const { return std::uint64_t{0}; }
AuthResult<AuthElapsed> AuthJob::elapsed() const { return AuthElapsed(nullptr); }
void AuthRequestHandle::end_password_work() {}
void AuthRequestHandle::cancel() {}
RequestStatus AuthRequestHandle::status() const { return {RequestState::live, std::nullopt}; }

struct AuthHost::Impl {};
AuthHost::AuthHost(Host &, session_policy::Policy &, AuthPorts) : impl_(std::make_unique<Impl>()) {}
AuthHost::~AuthHost() = default;
AuthResult<AuthRequestHandle> AuthHost::try_begin_auth(AuthPeer, const si::Handoff &, AuthPurpose) {
    return AuthRequestHandle(nullptr);
}

void testing::AuthAccess::register_simulated_producer(AuthHost &, SimulatedProducer) {}
void testing::AuthAccess::register_simulated_budget(AuthHost &, SimulatedBudget) {}
void testing::AuthAccess::refuse_next_writer_admission(AuthHost &, StorageError) {}
void testing::AuthAccess::observe_job_release(AuthHost &,
                                              std::function<void(std::span<const std::byte>)>) {}
testing::AuthInspection testing::AuthAccess::inspect(const AuthHost &) { return {}; }
std::optional<StoredInstallationFacts>
testing::AuthAccess::original_facts(const AuthRequestHandle &) {
    return std::nullopt;
}
} // namespace subathon::server::api_host::auth
