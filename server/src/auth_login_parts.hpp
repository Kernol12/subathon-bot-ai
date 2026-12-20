// SPDX-License-Identifier: GPL-3.0-or-later
// #1280 (API-013-REG) part B, advisor 1280.2 Q-D: the production success path of a desktop
// login as composable parts; #1429 constructs them. LoginIssue is both the ACCESS-008
// AcceptedHandoff (local_login.hpp) and the SESSION-002 Z1 LifecycleUnitSource
// (api_host_auth.hpp): it takes each accepted login, issues one normal session for it on its own
// original Q (IssueAccountSession, session-lifecycle-v1) and publishes the token once through
// the emitter claimed for that original (http-api-login-v1 §3). Server-private.
#pragma once

#include "api_host_auth.hpp"
#include "local_login.hpp"
#include "session_lifecycle_p.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <subathon/server/session_lifecycle.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <vector>

namespace subathon::server::auth_login {

// 1280.7 Q7 = A: the session store and record identities come from composition.
struct IssuePorts {
    std::string installation_ref;    // the installation the host selected
    std::string lifetime_policy_ref; // the lifetime policy of a normal session
    SessionLifecycleLimits limits;
    // Writer thread: the account-session store over the work's own session.
    std::function<std::unique_ptr<SqliteAccountSessionUnit>(const SqliteWorkSession &,
                                                            AccountSessionReadScope)>
        store;
    // Writer thread: the new session's record identity; nullopt is unavailable.
    std::function<std::optional<LifecycleRecordIdentity>(
        const api_host::auth::LifecycleWorkIdentity &)>
        record_identity;
};

class LoginIssue final : public local_login::AcceptedHandoff,
                         public api_host::auth::LifecycleUnitSource {
  public:
    // Qt owner: one emitter claim (production: AuthBridge::claim_login_emitter). Called by
    // start_original inside the bridge's starter call, and by take() only as the fallback when
    // no kept emitter waits (production: bound to nothing, fails closed).
    using ClaimEmitter = std::function<std::shared_ptr<SessionCredentialEmitter>()>;
    LoginIssue(std::weak_ptr<local_login::LocalLoginOwner>, ClaimEmitter, IssuePorts);
    ~LoginIssue() override;
    LoginIssue(const LoginIssue &) = delete;
    LoginIssue &operator=(const LoginIssue &) = delete;

    // Qt owner: the production sign_in starter (AuthBridge::bind's login StartOriginal). Inside
    // the bridge's starter call it claims the emitter bound to `q`, keeps it in a one-entry slot
    // until the next take() and passes q to the login owner; a refused start drops it.
    void start_original(api_host::auth::AuthRequestHandle q);
    // Qt owner: one accepted login whose password work ended; starts its one issue work with the
    // kept emitter (attempt 0 and every retry) and empties the slot; none kept: one claim.
    void take(local_login::AcceptedLogin) override;
    std::unique_ptr<SessionLifecycleUnit>
    bind_unit(const SqliteWorkContext &, const SqliteWorkSession &, const SessionLifecycleLimits &,
              std::shared_ptr<CurrentSessionClock> execution,
              const api_host::auth::LifecycleWorkIdentity &) override;
    void settle(const api_host::auth::LifecycleWorkIdentity &,
                const SqliteWorkResult &) noexcept override;
    // Qt owner: the completions of the issue works so far, in order (token-free).
    std::vector<SessionLifecycleCompletion> completions() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace subathon::server::auth_login
