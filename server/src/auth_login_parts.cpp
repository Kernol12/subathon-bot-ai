// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 phase T stub: fail-closed bodies (an accepted login is dropped, no unit is bound);
// replaced in the implementation.
#include "auth_login_parts.hpp"

namespace subathon::server::auth_login {

struct LoginIssue::Impl {};

LoginIssue::LoginIssue(std::weak_ptr<local_login::LocalLoginOwner>, ClaimEmitter, IssuePorts)
    : impl_(std::make_unique<Impl>()) {}
LoginIssue::~LoginIssue() = default;

void LoginIssue::take(local_login::AcceptedLogin) {}

std::unique_ptr<SessionLifecycleUnit>
LoginIssue::bind_unit(const SqliteWorkContext &, const SqliteWorkSession &,
                      const SessionLifecycleLimits &, std::shared_ptr<CurrentSessionClock>,
                      const api_host::auth::LifecycleWorkIdentity &) {
    return nullptr;
}

void LoginIssue::settle(const api_host::auth::LifecycleWorkIdentity &,
                        const SqliteWorkResult &) noexcept {}

std::vector<SessionLifecycleCompletion> LoginIssue::completions() const { return {}; }

} // namespace subathon::server::auth_login
