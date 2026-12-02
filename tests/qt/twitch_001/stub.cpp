// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 implementation stage, test-only: fail-closed definitions for the members not yet
// implemented, linked into the twitch_001 test targets and never into a production target.
// Nothing here implements a specified behaviour, so every remaining intended-red row fails at
// its own assertion, not at compile, link or abort. SecretBytes, the TWA1 codec and the
// writer-outcome mapping are production code since I1 (subathon_twitch_authorization and
// subathon_twitch_grant_store); I5 deletes this file (advisor 333.39 Q11).
// - Authorization refuses every call with Refusal::invalid_input (no example row expects it),
//   never leases, calls no port and reports nothing as known.
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::twitch {
struct Authorization::State {};
Authorization::Authorization(HttpPort &, Clock &, StateSource &, GrantStore &, AuthorityPort &,
                             GrantObserver &, AuditPort &)
    : state_(std::make_unique<State>()) {}
Authorization::~Authorization() = default;
ApplicationGuidance Authorization::guidance(const ConnectorSetupContext &) const { return {}; }
Outcome<ApplicationGuidance> Authorization::submit_application(const SessionBinding &,
                                                               std::string_view,
                                                               std::span<const unsigned char>,
                                                               const ConnectorSetupContext &) {
    return Refusal::invalid_input;
}
Outcome<std::string> Authorization::begin_authorization(const SessionBinding &, GrantRole,
                                                        AuthorizationIntent,
                                                        const ConnectorSetupContext &) {
    return Refusal::invalid_input;
}
Outcome<GrantHealth> Authorization::complete_callback(const CallbackQuery &) {
    return Refusal::invalid_input;
}
void Authorization::register_required_scopes(GrantRole, std::string_view, ScopeSet) {}
Outcome<TokenLease> Authorization::acquire_user_token(GrantRole, const ScopeSet &) {
    return Refusal::invalid_input;
}
bool Authorization::lease_current(GrantRole, std::uint64_t) const { return false; }
void Authorization::report_rejected(GrantRole, std::uint64_t) {}
void Authorization::start() {}
void Authorization::maintain() {}
Outcome<DisconnectReport> Authorization::disconnect(const SessionBinding &, GrantRole) {
    return Refusal::invalid_input;
}
GrantHealth Authorization::health(GrantRole role) const {
    GrantHealth out;
    out.role = role;
    return out;
}
ConnectorReport Authorization::report(GrantRole) const { return {}; }
} // namespace subathon::server::twitch
