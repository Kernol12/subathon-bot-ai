// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1588 part D: the read and the signed correction of the remaining time
// (docs/contracts/http-api-timer-commands-v1.md), and the same read with the outstanding time debt
// (#2069, docs/contracts/http-api-timer-lifecycle-v1.md §2.1). host.cpp runs the works: a complete
// command goes to TimerPorts::adjust, and everything else is one of the two read-only answers here.
#include "auth_json_scan.hpp"
#include "timer_adjustment_record.hpp"
#include "timer_ports.hpp"

#include <span>
#include <subathon/server/sqlite_account_sessions.hpp>

namespace subathon::server::program::adjustment_http {
inline constexpr std::string_view capability = "api.timer-adjustment.v1";
inline constexpr std::string_view state_target = "/api/v1/timer/adjustment";
inline constexpr std::string_view debt_capability = "api.timer-debt.v1";
inline constexpr std::string_view debt_target = "/api/v1/timer/with-debt";
inline constexpr std::string_view command_target = "/api/v1/timer/editorial-commands";

// Before the credentials: only the syntax and the limits. Whether the shape is right is told to
// an authorized account alone.
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte> body) noexcept;

// `command` is set only for a complete one and then has no actor yet. `amount` is set for each
// usable requested_ms, also beside another wrong member.
struct Request {
    std::optional<std::int64_t> amount{};
    std::optional<adjustment::Command> command{};
};
Request decode(std::span<const std::byte> body);

api_negotiation::Reply reply(const AdjustResult &result);

// The two read-only answers, each inside a unit that the caller rolls back.
struct Answer {
    api_negotiation::Reply reply;
    // Of a sound read alone: whether the timer has started. The clock has to agree afterwards.
    std::optional<bool> started{};
};
// Why a request that cannot be executed is refused: the session, the right, then the clock and the
// shape. This decides between refusals only and never permits an effect.
Answer refuse(const SqliteWorkSession &session, const SessionLookupRequest &lookup,
              AccountSessionReadScope scope, CurrentSessionClock &clock, const std::string &timer,
              std::optional<std::int64_t> amount, bool clock_available);
// The timer and its revision in one committed cut, for a session with timer.state.read. The body of
// debt_target has the outstanding time debt of that cut too.
enum class Selection { adjustment, with_debt };
Answer read(const SqliteWorkSession &session, const SessionLookupRequest &lookup,
            AccountSessionReadScope scope, CurrentSessionClock &clock,
            const ServerFileConfiguration &file, Selection selection);
} // namespace subathon::server::program::adjustment_http
