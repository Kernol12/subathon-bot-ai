// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560): the TimerSnapshot projection (reference-http-v1 (RH) §2, §4 "Snapshot
// producer/result") and the reply rule of the one-unit GET command (RH §4 phase 6 with
// api-host-lifecycle-boundary-v1 l.110-126).
#include <subathon/server/reference_http.hpp>

#include "public_reply.hpp"

namespace subathon::server::reference_http {
namespace {
namespace an = api_negotiation;
namespace pr = public_reply;

constexpr std::size_t revision_bytes = 4096; // RH §2 state_revision, decoded

an::Reply unavailable() { return pr::failure(503, "unavailable"); }

std::string hex(std::string_view bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const unsigned char c : bytes) {
        out += digits[c >> 4];
        out += digits[c & 0xf];
    }
    return out;
}
std::string quoted(std::int64_t value) { return '"' + std::to_string(value) + '"'; }

} // namespace

// The only representable state is an Active countdown in Main with no debt and no pending
// confirmation (RH §2: lifecycle `active`, `debt_ms` "0", `paused` false). Anything else, an
// empty or over-long revision, or a negative Main, Grace or cap is 503, never a 200 with a
// substituted value (RH l.196-200, l.222).
an::Reply encode_snapshot(const ReferenceSnapshot &s) try {
    const auto &state = s.committed.snapshot;
    const auto &timer = state.timer;
    if (state.token.empty() || state.token.size() > revision_bytes ||
        timer.lifecycle != core::TimerLifecycle::Active ||
        timer.phase != core::CountdownPhase::Main || timer.awaiting_confirmation ||
        state.time_debt_ms != 0 || timer.main_remaining_ms < 0 || timer.grace_remaining_ms < 0 ||
        (s.maximum_main_ms && *s.maximum_main_ms < 0))
        return unavailable();
    an::Reply reply{200, {pr::no_store, pr::json, pr::nosniff}, {}};
    reply.body = R"({"profile_version":")" + std::string(version) + R"(","state_revision":")" +
                 hex(state.token) + R"(","lifecycle":"active","main_ms":)" +
                 quoted(timer.main_remaining_ms) + R"(,"grace_ms":)" +
                 quoted(timer.grace_remaining_ms) + R"(,"debt_ms":"0","maximum_main_ms":)" +
                 (s.maximum_main_ms ? quoted(*s.maximum_main_ms) : std::string("null")) +
                 R"(,"observed_utc_ms":)" + quoted(s.committed.observation.observed_utc_ms) +
                 R"(,"paused":false})";
    return reply;
} catch (...) {
    return {}; // allocation only: status 0, the host closes without output (RH §1)
}

// BND l.113-119: outcome unknown, or a commit with an error or without a value, is no reply. A
// committed normal value is the projection (200 or 503). A rollback with a typed refusal is
// 401 + challenge or 403; every other known noncommit is 503 (RH §4 phase 6).
std::optional<an::Reply> snapshot_reply(const SnapshotReadCompletion &c) try {
    const auto &work = c.work;
    switch (work.transaction) {
    case TransactionOutcome::outcome_unknown:
        return std::nullopt;
    case TransactionOutcome::committed:
        if (work.error != WorkError::none || !work.value)
            return std::nullopt;
        return c.snapshot ? encode_snapshot(*c.snapshot) : unavailable();
    case TransactionOutcome::rolled_back:
        if (c.refusal == SnapshotRefusal::unauthenticated) {
            auto reply = pr::failure(401, "not_authorized");
            reply.headers.push_back({"WWW-Authenticate", "Bearer realm=\"subathon\""});
            return reply;
        }
        if (c.refusal == SnapshotRefusal::forbidden)
            return pr::failure(403, "not_authorized");
        return unavailable();
    case TransactionOutcome::not_started:
        return unavailable();
    }
    return std::nullopt;
} catch (...) {
    return an::Reply{}; // allocation only: status 0 closes without output
}

} // namespace subathon::server::reference_http
