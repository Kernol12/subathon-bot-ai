// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-008 (#585) tests stage: fail-closed stubs of local_login.hpp. Every owner method
// answers unavailable or does nothing; no stage is posted and no reply is published.
#include "local_login.hpp"

namespace subathon::server::local_login {
struct AcceptedLogin::Binding {};
struct LocalLoginOwner::Impl {};

AcceptedLogin::AcceptedLogin(auth::AuthRequestHandle q, std::shared_ptr<const Binding> b,
                             std::string attempt)
    : request_(std::move(q)), binding_(std::move(b)), attempt_(std::move(attempt)) {}
AcceptedLogin::AcceptedLogin(AcceptedLogin &&) noexcept = default;
AcceptedLogin &AcceptedLogin::operator=(AcceptedLogin &&) noexcept = default;
AcceptedLogin::~AcceptedLogin() = default;
auth::AuthRequestHandle &AcceptedLogin::request() noexcept { return *request_; }
std::string_view AcceptedLogin::attempt_ref() const noexcept { return attempt_; }

LocalLoginOwner::LocalLoginOwner(LoginOptions) : impl_(std::make_shared<Impl>()) {}
LocalLoginOwner::~LocalLoginOwner() = default;
std::optional<Category> LocalLoginOwner::start(auth::AuthRequestHandle) {
    return Category::unavailable;
}
void LocalLoginOwner::set_handoff(std::shared_ptr<AcceptedHandoff>) {}
void LocalLoginOwner::shutdown() {}
std::variant<MintReservation, Category>
LocalLoginOwner::with_accepted(AcceptedLogin &, std::uint64_t, std::string_view,
                               const CompleteLocalCredentialFacts &, std::optional<std::int64_t>,
                               std::optional<std::uint64_t>) {
    return Category::unavailable;
}
void LocalLoginOwner::settle_mint(const MintReservation &, const SqliteWorkResult &) {}
std::optional<api_host::OwnedReply> LocalLoginOwner::execute(auth::AuthExecution &,
                                                             auth::StageView) {
    return std::nullopt;
}
void LocalLoginOwner::settle(const auth::AuthSettlementView &) noexcept {}
void LocalLoginOwner::complete(auth::AuthCompletion &, const auth::StageResultView &) {}
std::span<const auth::StageKind> LocalLoginOwner::stage_kinds() const noexcept { return {}; }
std::vector<AttemptView> LocalLoginOwner::observe() const { return {}; }
void LocalLoginOwner::pause(Pause) {}
void LocalLoginOwner::release() {}
} // namespace subathon::server::local_login
