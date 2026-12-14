// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-005 (#341): stub bodies for the tests commit; the implementation commit replaces them.
#include <subathon/server/twitch_eventsub_session.hpp>

namespace subathon::server::twitch_eventsub_session {

std::vector<Effect> Session::advance(const Input &, const Now &) { return {}; }

std::optional<std::int64_t> Session::next_deadline_ms() const { return std::nullopt; }

ConnectorReport Session::report(const ConnectorReport &) const { return {}; }

const std::vector<GapRecord> &Session::gaps() const { return gaps_; }

std::uint64_t Session::dropped_gaps() const { return 0; }

twitch::HttpRequest create_request(Type, std::string_view, std::string_view) { return {}; }

CreateOutcome classify_create(const std::variant<twitch::HttpResponse, twitch::TransportFailure> &,
                              Type, std::string_view) {
    return CreateOutcome::no_token;
}

} // namespace subathon::server::twitch_eventsub_session
