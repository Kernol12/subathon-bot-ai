// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-003 (#264): the closed account-auth failure replies (session-transport-v1 §4,
// http-api-v1 §4) and the execution-time access step the Qt policy owner runs on a released
// handoff (session-transport-v1 §3, last paragraph). Pure: no transport, Qt or SQL dependency.
#include "session_policy.hpp"

#include <functional>
#include <string_view>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/session_resolution.hpp>
#include <variant>

namespace subathon::server::session_egress {

// The effective-permission results the access table maps (http-api-v1 l.142-144).
enum class PermissionFailure : std::uint8_t {
    deny,
    facts_unavailable,
    invalid_limits,
    invalid_reference,
    invalid_catalog,
    invalid_facts,
    invalid_request,
    invalid_policy,
    invalid_number,
    contradictory_individual,
    input_limit,
    result_limit,
    allocation_failure
};
// The prepared request's ingress-policy revision is no longer current at execution.
struct PolicyChanged {};
// #264 narrowing (#1303 l.15, l.44): the browser cookie path is cut and refuses visibly.
struct CookieUnavailable {};
using Observation = std::variant<AccountTransportFailure, SessionFailure, PermissionFailure,
                                 PolicyChanged, CookieUnavailable>;

// The one closed reply for an observation: status, the bounded-http-foundation §5 header lines
// in table order and the CommonFailure body with a null correlation. Any thread.
api_negotiation::Reply failure_reply(const Observation &);

// Current supplier resolution for the host's installation, the original digest and the route's
// freshness (production: resolve_current_account_session over the real store and clock).
using Resolve =
    std::function<AccountSessionResolution(const SessionLookupRequest &, bool require_fresh)>;
using Access = std::variant<ResolvedAccountSession, api_negotiation::Reply>;

// Qt policy owner thread. Maps a transport refusal, refuses a pin that is no longer current and
// a browser-cookie session without calling `resolve`, then resolves the original digest. The
// resolved session is metadata for this execution only, never later authority.
Access authorize(session_policy::Policy &, const session_policy::Pin &,
                 const AccountTransportResult &, std::string_view installation_ref,
                 bool require_fresh, const Resolve &);

} // namespace subathon::server::session_egress
