// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-004 (#374): stub for the tests commit. Every function returns an empty or
// default value; the rules are in streamelements_astro_session.hpp.
#include <subathon/server/streamelements_astro_session.hpp>

namespace subathon::server::streamelements_astro_session {
void Session::Counter::record(streamelements_astro::Gap) {}

std::vector<Effect> Session::advance(const Input &, const Now &) { return {}; }

std::optional<std::int64_t> Session::next_deadline_ms() const { return std::nullopt; }

ConnectorReport Session::report(const SetupFacts &) const { return {}; }

const std::vector<GapRecord> &Session::gaps() const { return gaps_; }

std::uint64_t Session::dropped_gaps() const { return 0; }

std::uint64_t Session::item_gaps(streamelements_astro::Gap) const { return 0; }

streamelements_astro::CoverageJournal &Session::journal() { return journal_; }

std::string subscribe_frame(const Subscribe &, std::span<const std::byte>) { return {}; }

std::string connect_url(const Open &) { return {}; }
} // namespace subathon::server::streamelements_astro_session
