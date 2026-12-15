// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245) tests commit: declarations only. Every function answers an empty or
// refusing value until the code commit implements identity-enrollment-v1.md §3-§7.
#include "identity_enrollment.hpp"

namespace subathon::server::identity {
Digest code_digest(const Code &) { return {}; }
Code random_code() { return {}; }
std::string encode(const ControlFacts &) { return {}; }
std::optional<ControlFacts> decode_control(std::string_view) { return std::nullopt; }
std::string encode(const ControlChange &) { return {}; }
std::optional<ControlChange> decode_change(std::string_view) { return std::nullopt; }
std::string encode(const RecoveryFacts &) { return {}; }
std::optional<RecoveryFacts> decode_recovery(std::string_view) { return std::nullopt; }
std::string encode(const InitialSet &) { return {}; }
std::optional<InitialSet> decode_set(std::string_view) { return std::nullopt; }
namespace {
struct Refusing final : EnrollmentPolicy, SecretOutput, PasswordWork {
    std::optional<bool> accepts_password(std::span<const std::byte>) override { return {}; }
    bool reserve() override { return false; }
    void deliver(std::span<const char>) override {}
    void release() override {}
    std::optional<std::string> create(std::span<const std::byte>) override { return {}; }
};
} // namespace
std::shared_ptr<EnrollmentPolicy> unavailable_policy() { return std::make_shared<Refusing>(); }
std::shared_ptr<SecretOutput> unavailable_output() { return std::make_shared<Refusing>(); }
std::shared_ptr<PasswordWork> argon2id_work() { return std::make_shared<Refusing>(); }

struct SetupIssuer::Impl {};
SetupIssuer::SetupIssuer() : impl_(std::make_unique<Impl>()) {}
SetupIssuer::~SetupIssuer() = default;
std::optional<api_host::OwnedReply> SetupIssuer::execute(auth::EnrollmentExecution &,
                                                         auth::GuardedStageView) {
    return std::nullopt;
}
void SetupIssuer::settle(const auth::GuardedSettlementView &) {}
void SetupIssuer::complete(auth::GuardedCompletion &, const auth::GuardedResultView &) {}
void SetupIssuer::discard() noexcept {}
bool SetupIssuer::holds_code() const noexcept { return false; }

struct InitialOwner::Impl {};
InitialOwner::InitialOwner(Seams) : impl_(std::make_unique<Impl>()) {}
InitialOwner::~InitialOwner() = default;
bool InitialOwner::start(auth::AuthRequestHandle) { return false; }
bool InitialOwner::running() const noexcept { return false; }
std::optional<api_host::OwnedReply> InitialOwner::execute(auth::EnrollmentExecution &,
                                                          auth::GuardedStageView) {
    return std::nullopt;
}
void InitialOwner::settle(const auth::GuardedSettlementView &) {}
void InitialOwner::complete(auth::GuardedCompletion &, const auth::GuardedResultView &) {}
} // namespace subathon::server::identity
