// SPDX-License-Identifier: GPL-3.0-or-later
// API-002 (#280): the timer lifecycle routes (docs/contracts/http-api-timer-lifecycle-v1.md,
// "TL"). The Dispatcher decides the closed bodies, the producer replies and the GET values;
// the Start admission feeds admit_timer_start the work's own observation (gate G5).
#include "timer_lifecycle_routes.hpp"

#include "auth_json_scan.hpp"

#include <array>
#include <exception>
#include <string>
#include <utility>

namespace subathon::server::timer_lifecycle {
namespace {

namespace ab = auth_body;
using api_negotiation::Header;
using api_negotiation::Reply;
using Done = std::function<void(std::optional<Reply>)>;

// ---- Replies (http-api-v1 §4: three headers in this order; compact closed bodies) ----

Reply json_reply(std::uint16_t status, std::string body) {
    return Reply{status,
                 {Header{"Cache-Control", "no-store"}, Header{"Content-Type", "application/json"},
                  Header{"X-Content-Type-Options", "nosniff"}},
                 std::move(body)};
}
// CommonFailure with a null correlation: the host echoes the request's (#560 precedent).
Reply failure(std::uint16_t status, std::string_view code) {
    return json_reply(status, R"({"code":")" + std::string(code) + R"(","correlation_id":null})");
}
Reply unavailable() { return failure(503, "unavailable"); }
Reply disposition(std::string_view value) {
    return json_reply(200, R"({"disposition":")" + std::string(value) + R"("})");
}

// ---- GET values (TL §2) ----

std::string quoted(std::int64_t value) { return '"' + std::to_string(value) + '"'; }

// The TL §2 spelling of each reason, in the order the array lists them.
constexpr std::array<std::pair<core::PauseReason, std::string_view>, 6> reason_order{{
    {core::PauseReason::Manual, "manual"},
    {core::PauseReason::Schedule, "schedule"},
    {core::PauseReason::StreamOffline, "stream_offline"},
    {core::PauseReason::DesignatedClientDisconnected, "designated_client_disconnected"},
    {core::PauseReason::RecoveryReview, "recovery_review"},
    {core::PauseReason::StreamStatusUnknown, "stream_status_unknown"},
}};

std::string reasons_json(const core::PauseReasons &reasons) {
    std::string out = "[";
    for (const auto &[reason, name] : reason_order) {
        if (!reasons.contains(reason))
            continue;
        if (out.size() > 1)
            out += ',';
        out += '"' + std::string(name) + '"';
    }
    return out + ']';
}

} // namespace

// TL §2 step 4: the head advanced to the heartbeat when one exists; a core exception and a head
// that is not Active or Finished answer 503.
Reply state_reply(const StateRead &read) {
    if (std::holds_alternative<NoCut>(read))
        return json_reply(200, R"({"lifecycle":"ready","phase":null,"main_ms":null,)"
                               R"("grace_ms":null,"awaiting_confirmation":false,)"
                               R"("pause_reasons":[],"observed_utc_ms":null})");
    const auto *cut = std::get_if<StateCut>(&read);
    if (!cut || (cut->head.lifecycle != core::TimerLifecycle::Active &&
                 cut->head.lifecycle != core::TimerLifecycle::Finished))
        return unavailable();
    core::TimerState timer = cut->head;
    std::int64_t observed = cut->head_observed_utc_ms;
    if (cut->heartbeat) {
        try {
            timer = core::advance_timer(cut->head, cut->config, *cut->heartbeat).state;
        } catch (const std::exception &) {
            return unavailable();
        }
        observed = cut->heartbeat->utc_now_ms;
    }
    const bool finished = timer.lifecycle == core::TimerLifecycle::Finished;
    const bool grace = timer.phase == core::CountdownPhase::Grace;
    return json_reply(200, std::string(R"({"lifecycle":")") + (finished ? "finished" : "active") +
                               R"(","phase":")" + (grace ? "grace" : "main") + R"(","main_ms":)" +
                               quoted(timer.main_remaining_ms) + R"(,"grace_ms":)" +
                               quoted(timer.grace_remaining_ms) + R"(,"awaiting_confirmation":)" +
                               (timer.awaiting_confirmation ? "true" : "false") +
                               R"(,"pause_reasons":)" + reasons_json(cut->pause_reasons) +
                               R"(,"observed_utc_ms":)" + quoted(observed) + "}");
}

namespace {
// ---- POST bodies (TL §3, §4, §5; reference-http-v1 phase 4, l.269-275) ----

// Both bodies name the same two members; Start refuses `paused` as an extra member. The
// bounds are the reference row's (1024 quoted, 512 decoded): 256 bytes = 512 hex characters.
enum Member : std::size_t { kOperationId, kPaused, kMembers };
constexpr std::array<ab::MemberRule, kMembers> kRules{{
    {"operation_id", 1024, 512},
    {"paused", 1024, 512},
}};

Reply body_failure(ab::BodyCause cause) {
    switch (cause) {
    case ab::BodyCause::resource_limit:
        return failure(413, "resource_limit");
    case ab::BodyCause::invalid_encoding:
        return failure(400, "invalid_encoding");
    case ab::BodyCause::invalid_json:
        return failure(400, "invalid_json");
    case ab::BodyCause::invalid_primitive:
        break;
    }
    return failure(400, "invalid_primitive");
}

struct Decoded {
    std::string operation_ref; // the decoded operation_id bytes
    bool paused = false;
};

// The scan, then the closed schema: an object with exactly `operation_id` (nonempty lowercase
// hex of even length) and, for the pause, the boolean `paused`.
std::variant<Reply, Decoded> decode(std::span<const std::byte> body, bool with_paused) {
    std::array<ab::MemberSlot, kMembers> found{};
    ab::RootShape root;
    if (const auto cause = ab::scan_body(body, kRules, found, root))
        return body_failure(*cause);
    const auto &id = found[kOperationId];
    const auto &paused = found[kPaused];
    const std::size_t expected = with_paused ? 2 : 1;
    if (!root.object || root.unknown_member || root.members != expected || !id.present ||
        id.kind != ab::ValueKind::string || paused.present != with_paused ||
        (with_paused && paused.kind != ab::ValueKind::boolean))
        return body_failure(ab::BodyCause::invalid_primitive);
    std::string hex(id.decoded_size, '\0');
    if (!ab::decode_string(body.subspan(id.token_at, id.token_size),
                           std::as_writable_bytes(std::span(hex))))
        return body_failure(ab::BodyCause::invalid_primitive);
    if (hex.empty() || hex.size() % 2 != 0)
        return body_failure(ab::BodyCause::invalid_primitive);
    const auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        return -1;
    };
    Decoded out;
    out.paused = with_paused && paused.truth;
    out.operation_ref.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int high = nibble(hex[i]), low = nibble(hex[i + 1]);
        if (high < 0 || low < 0)
            return body_failure(ab::BodyCause::invalid_primitive);
        out.operation_ref.push_back(static_cast<char>(high * 16 + low));
    }
    return out;
}

// ---- Producer results ----

// TL §3 table; every value it does not list as 200 or 403 answers 503 (`staged` without its
// COMMIT included).
Reply start_reply(const StartResult &result) {
    if (std::holds_alternative<StartCommitted>(result))
        return disposition("started");
    if (std::holds_alternative<OutcomeUnknown>(result))
        return failure(503, "outcome_unknown");
    if (const auto *refusal = std::get_if<TimerStartRefusal>(&result)) {
        switch (*refusal) {
        case TimerStartRefusal::already_started:
            return disposition("already_started");
        case TimerStartRefusal::deadline_reached:
            return disposition("deadline_reached");
        case TimerStartRefusal::denied:
        case TimerStartRefusal::access_unknown:
            return failure(403, "not_authorized");
        default:
            return unavailable();
        }
    }
    if (const auto *stage = std::get_if<detail::TimerStartStageResult>(&result);
        stage && *stage == detail::TimerStartStageResult::already_started)
        return disposition("already_started");
    return unavailable();
}

// TL §4 table. A failed outcome after which the clock is not_started (the prerequisite resync
// found no head or a Ready head) answers not_started (G2).
Reply pause_reply(const detail::LiveOutcome &o, const Ports &ports) {
    if (o.transaction == TransactionOutcome::outcome_unknown ||
        o.error == WorkError::uncertain_outcome)
        return failure(503, "outcome_unknown");
    if (o.transaction == TransactionOutcome::committed && o.write == detail::LiveWrite::semantic)
        return disposition("applied");
    if (o.refused == detail::LiveRefusal::unchanged)
        return disposition("unchanged");
    if (o.refused == detail::LiveRefusal::finished)
        return disposition("finished");
    if (ports.clock_unavailable() == detail::LiveUnavailable::not_started)
        return disposition("not_started");
    return unavailable();
}

} // namespace

Dispatcher::Dispatcher(bool enabled, Ports &ports) : enabled_(enabled), ports_(ports) {}

void Dispatcher::execute(std::uint32_t route, std::span<const std::byte> body, Done done) {
    if (route > static_cast<std::uint32_t>(Route::manual_pause)) {
        done(std::nullopt);
        return;
    }
    if (!enabled_) {
        done(unavailable());
        return;
    }
    Ports *ports = &ports_; // the ports outlive the dispatcher and every callback
    switch (static_cast<Route>(route)) {
    case Route::state:
        ports->read_state([done](StateRead read) { done(state_reply(read)); });
        return;
    case Route::start: {
        auto decoded = decode(body, false);
        if (auto *reply = std::get_if<Reply>(&decoded)) {
            done(std::move(*reply));
            return;
        }
        ApplicationOperationKey key{std::string(start_scope),
                                    std::move(std::get<Decoded>(decoded).operation_ref)};
        ports->start(std::move(key), [done](StartResult result) { done(start_reply(result)); });
        return;
    }
    case Route::manual_pause: {
        auto decoded = decode(body, true);
        if (auto *reply = std::get_if<Reply>(&decoded)) {
            done(std::move(*reply));
            return;
        }
        if (ports->clock_unavailable() == detail::LiveUnavailable::not_started) {
            done(disposition("not_started"));
            return;
        }
        ports->set_manual_pause(
            std::get<Decoded>(decoded).paused,
            [done, ports](detail::LiveOutcome o) { done(pause_reply(o, *ports)); });
        return;
    }
    }
}

StartObservationClock::StartObservationClock(const detail::LiveStartObservation &observation)
    : utc_ms_(observation.utc_ms) {}

SessionClockResolution StartObservationClock::sample_current() {
    return SessionClockSample{utc_ms_};
}

std::variant<AdmittedTimerStart, TimerStartRefusal>
admit_observed_start(const SqliteWorkSession &session, const TimerStartCommand &command,
                     const detail::LiveStartObservation &observation,
                     const ServerFileResolution &resolution, CurrentSessionClock &session_clock,
                     TimerCommandPermission &permission, const TimerCommandLimits &limits) {
    StartObservationClock clock(observation);
    ServerFileTimerStartSource source(resolution, clock); // the only clock of the facts
    TimerCommandPorts ports{session_clock, permission, source};
    return admit_timer_start(session, command, ports, limits);
}

} // namespace subathon::server::timer_lifecycle
