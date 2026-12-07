// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001b (#965) tests stage T1, test-only: fail-closed definitions of the slice-2 members the
// header declares and no production source defines yet, linked only into the twitch_001b test
// targets, so each intended-red row fails at its own assertion, not at link time. It changes no
// shipped definition; the implementation stage removes it (as #333's I3 removed its stub.cpp).
// The #965 constructor delegates to the slice-1 one (the header: "behaves as this one with no
// app-token consumer"); every Outcome refuses invalid_input, which no T1 row expects; nothing is
// leased or current, no port is called and AppTokenState{} (absent) is reported.
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::twitch {
Authorization::Authorization(HttpPort &http, Clock &clock, StateSource &states, GrantStore &store,
                             AuthorityPort &authority, GrantObserver &observer, AuditPort &audit,
                             AppTokenObserver &, SignInAvailability)
    : Authorization(http, clock, states, store, authority, observer, audit) {}
void Authorization::register_app_token_consumer(std::string_view) {}
Outcome<AppTokenLease> Authorization::acquire_app_token() { return Refusal::invalid_input; }
bool Authorization::app_token_current(std::uint64_t) const { return false; }
void Authorization::report_app_token_rejected(std::uint64_t) {}
AppTokenState Authorization::app_token_state() const { return AppTokenState{}; }
SignInAvailability Authorization::sign_in_availability() const {
    return SignInAvailability::unavailable_until_live_check;
}
Outcome<std::string> Authorization::begin_sign_in(std::span<const unsigned char>,
                                                  const ConnectorSetupContext &) {
    return Refusal::invalid_input;
}
Outcome<CallbackResult>
Authorization::complete_callback(const CallbackQuery &,
                                 std::optional<std::span<const unsigned char>>) {
    return Refusal::invalid_input;
}
} // namespace subathon::server::twitch
