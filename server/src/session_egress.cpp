// SPDX-License-Identifier: GPL-3.0-or-later
#include "session_egress.hpp"

#include <new>

namespace subathon::server::session_egress {
namespace {
using api_negotiation::Reply;

// One row of the closed auth import table (session-transport-v1 §4; http-api-v1 l.133-144).
enum class Row : std::uint8_t {
    resource_limit, // 431 resource_limit
    invalid_syntax, // 400 invalid_primitive
    unauthorized,   // 401 not_authorized + challenge
    forbidden,      // 403 not_authorized
    reauthenticate, // 403 not_authorized + reauthenticate
    unavailable     // 503 unavailable
};

Row row(AccountTransportFailure f) noexcept {
    switch (f) {
    case AccountTransportFailure::resource_limit:
        return Row::resource_limit;
    case AccountTransportFailure::invalid_syntax:
        return Row::invalid_syntax;
    case AccountTransportFailure::authentication_required:
        return Row::unauthorized;
    case AccountTransportFailure::origin_or_csrf_rejected:
        return Row::forbidden;
    case AccountTransportFailure::invalid_limits:
    case AccountTransportFailure::ingress_unavailable:
    case AccountTransportFailure::crypto_unavailable:
        break;
    }
    return Row::unavailable;
}
Row row(SessionFailure f) noexcept {
    switch (f) {
    case SessionFailure::missing:
    case SessionFailure::revoked:
    case SessionFailure::expired:
    case SessionFailure::invalid_input:
        return Row::unauthorized;
    case SessionFailure::fresh_authentication_required:
        return Row::reauthenticate;
    case SessionFailure::invalid_limits:
    case SessionFailure::resource_limit:
    case SessionFailure::unavailable:
    case SessionFailure::invalid_stored_data:
        break;
    }
    return Row::unavailable;
}
// http-api-v1 l.142-144: deny and facts_unavailable are 403, every other error 503.
Row row(PermissionFailure f) noexcept {
    return f == PermissionFailure::deny || f == PermissionFailure::facts_unavailable
               ? Row::forbidden
               : Row::unavailable;
}
Row row(PolicyChanged) noexcept { return Row::unavailable; }
// #264 narrowing (#1303 l.15, l.44): the cut browser cookie path refuses as `unavailable`.
Row row(CookieUnavailable) noexcept { return Row::unavailable; }

Reply render(Row r) {
    Reply out;
    std::string_view code = "not_authorized";
    switch (r) {
    case Row::resource_limit:
        out.status = 431, code = "resource_limit";
        break;
    case Row::invalid_syntax:
        out.status = 400, code = "invalid_primitive";
        break;
    case Row::unauthorized:
        out.status = 401;
        break;
    case Row::forbidden:
    case Row::reauthenticate:
        out.status = 403;
        break;
    case Row::unavailable:
        out.status = 503, code = "unavailable";
        break;
    }
    // bounded-http-foundation §5 table order: lines 1-3, then line 6 or 7 (correction 23).
    out.headers = {{"Cache-Control", "no-store"},
                   {"Content-Type", "application/json"},
                   {"X-Content-Type-Options", "nosniff"}};
    if (r == Row::unauthorized)
        out.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
    if (r == Row::reauthenticate)
        out.headers.push_back({"X-Subathon-Reauthenticate", "1"});
    // session-transport-v1 l.495-496: the closed CommonFailure object, no admitted correlation.
    out.body = "{\"code\":\"" + std::string(code) + "\",\"correlation_id\":null}";
    return out;
}
} // namespace

api_negotiation::Reply failure_reply(const Observation &observation) {
    try {
        return render(std::visit([](auto value) { return row(value); }, observation));
    } catch (const std::bad_alloc &) {
        return {}; // status 0: the host closes without output
    }
}

Access authorize(session_policy::Policy &policy, const session_policy::Pin &pin,
                 const AccountTransportResult &result, std::string_view installation_ref,
                 bool require_fresh, const Resolve &resolve) {
    try {
        // A transport refusal maps directly and never reaches the supplier (ST l.511-513).
        if (const auto *failure = std::get_if<AccountTransportFailure>(&result))
            return failure_reply(*failure);
        // ST l.426-427: the same ingress-policy revision must still be current.
        const auto *prepared = std::get_if<PreparedTransportSession>(&result);
        if (!pin || !policy.is_current(pin) ||
            (prepared && prepared->policy_revision_ref != pin->reference))
            return failure_reply(PolicyChanged{});
        // A sign-in guard result is no protected access: fail closed.
        if (!prepared || !resolve)
            return failure_reply(AccountTransportFailure::ingress_unavailable);
        if (prepared->transport == AccountTransportKind::browser_cookie)
            return failure_reply(CookieUnavailable{});
        auto resolution = resolve({std::string(installation_ref), prepared->digest}, require_fresh);
        if (const auto *failure = std::get_if<SessionFailure>(&resolution))
            return failure_reply(*failure);
        return std::get<ResolvedAccountSession>(std::move(resolution));
    } catch (...) {
        return api_negotiation::Reply{}; // status 0: the host closes without output
    }
}

} // namespace subathon::server::session_egress
