// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1463: desktop logout, POST /api/v1/logout (http-api-login-v1 §§1-4), as a protected POST
// command route (protected_post.hpp). The command runs one LogoutAccountSession
// (session-lifecycle-v1) on the Host's writer, outside the AUTH deadline producer (LG
// l.165-166): the unit resolves the request's original digest again in its own transaction and
// revokes exactly that session. Self-logout needs no permission and no freshness (LG l.79-81).
// #1306/#1429 compose it. Server-private.
// #976: the same works for an account's own sign-ins (http-api-own-sessions-v1): a list of the
// active ones, and the end of one of them with its audit row in the same transaction.
#include "protected_post.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <subathon/server/api_host.hpp>
#include <subathon/server/session_lifecycle.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>

namespace subathon::server::session_clock {
class HostClock;
} // namespace subathon::server::session_clock

namespace subathon::server::logout_route {

inline constexpr std::string_view target = "/api/v1/logout";
inline constexpr std::string_view capability = "api.own-sessions.v1",
                                  list_target = "/api/v1/sessions/list",
                                  end_target = "/api/v1/sessions/end";

// The route entry for protected_post::Composition::posts: no freshness, body exactly `{}`
// (auth_body::check_logout_body).
protected_post::PostRoute route();
// The list, then the end: two routes that follow each other, each with its closed body check.
std::vector<protected_post::PostRoute> own_routes();

// What composition gives the logout command.
struct Ports {
    std::string installation_ref;    // the installation the host selected
    std::string policy_revision_ref; // the host's ingress-policy revision
    SessionLifecycleLimits limits;
    // The Host's clock; the unit's execution clock is bound inside the work. Outlives the route.
    session_clock::HostClock *clock = nullptr;
    // Writer thread: the account-session store over the work's own session.
    std::function<std::unique_ptr<SqliteAccountSessionUnit>(const SqliteWorkSession &,
                                                            AccountSessionReadScope)>
        store;
    // Own sign-ins only. Any thread: whether the published policy is still in force.
    std::function<bool()> current{};
    // Qt owner: the sign-in with this digest, whichever one asked for it, has just ended, or its
    // end has an unknown outcome.
    std::function<void(const AccountSessionDigest &)> ended{};
};

// The Host dispatcher's part for the logout command route `route` (its Command::route), or with
// `own` for the two own_routes() from `route` on.
class Dispatcher final {
  public:
    Dispatcher(std::uint32_t route, Ports, bool own = false);
    ~Dispatcher();
    Dispatcher(const Dispatcher &) = delete;
    Dispatcher &operator=(const Dispatcher &) = delete;

    // Whether `view` is a protected_route command of this route (protected_post::decode_input).
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: forwards one logout unit and finishes with the reply. 200 `{}`
    // (K1) only after a committed revocation; 401 not_authorized with the challenge when the
    // session is no longer current; 503 unavailable for every other known outcome; no reply
    // where the Host withholds it (an unknown commit outcome, api_host.hpp CommandHandle). The end
    // of a sign-in that is not one of the account gives 403, like one that does not exist.
    void execute(api_host::CommandHandle, api_host::CommandView);

  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace subathon::server::logout_route
