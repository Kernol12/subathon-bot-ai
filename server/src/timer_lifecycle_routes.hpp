// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-002 (#280): the wire binding of the timer lifecycle family
// (docs/contracts/http-api-timer-lifecycle-v1.md, "TL"): GET /api/v1/timer, POST
// /api/v1/timer/start and POST /api/v1/timer/manual-pause. TL l.25-26: a wire binding only; no
// domain type, refusal, rule or default changes here.
//
// The Dispatcher runs on the Qt owner after the host's access step (TL §1, http-api-v1 §4.1):
// route, method, representation, query, correlation, credentials, Origin/CSRF and permission are
// the host's, and #1306 composes the three route indexes into it. The Dispatcher owns the closed
// request bodies (TL §3, §4, §5), the reply of every producer result and the GET values
// (TL §2 step 4). Its ports are trusted and outlive it; #1306 composes the production ones.
#include "clock_start_checkpoint.hpp"
#include "live_clock.hpp"

#include <subathon/core/pause_policy.hpp>
#include <subathon/core/timer_lifecycle.hpp>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/timer_command_authority.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace subathon::server::timer_lifecycle {

// The family's capability (TL §1, gate G3) and the operation scope of a Start (TL §3).
inline constexpr std::string_view capability = "api.timer-lifecycle.v1";
inline constexpr std::string_view start_scope = "api.timer-lifecycle.v1.start";

// The command route indexes (protected_route::Command::route) of the family, in TL §1 order.
enum class Route : std::uint32_t {
    state = 0,        // GET  /api/v1/timer
    start = 1,        // POST /api/v1/timer/start
    manual_pause = 2, // POST /api/v1/timer/manual-pause
};

// The JSON array of the reasons in TL §2 order. The restore review shows it too (#1877).
std::string reasons_json(const core::PauseReasons &reasons);

// ---- Ports ----

// TL §2 steps 1-3: one coherent committed observation of the live clock and its store.
struct StateCut {
    core::TimerState head;                         // the head's timer (Active or Finished)
    std::optional<core::TimerClockStep> heartbeat; // the cut's heartbeat step, when one exists
    core::TimerConfig config;                      // the head's LiveConfig
    core::PauseReasons pause_reasons;              // the cut's pause.reasons
    std::int64_t head_observed_utc_ms{0};          // the head's SAS1 observation UTC
};
struct NoCut {};            // an empty store: the timer is Ready (TL §2 step 2)
struct StateUnavailable {}; // the clock is latched or entering, a pending cut, another head or
                            // no LiveConfig (TL §2 steps 1-3)
using StateRead = std::variant<NoCut, StateCut, StateUnavailable>;
// TL §2 step 4, the reply of the GET. The overlay read and the read of a correction use it too.
api_negotiation::Reply state_reply(const StateRead &read);

// One Start work's result, as the TL §3 table lists the producers: LiveClock::issue_start() ->
// admit_timer_start -> stage_timer_start -> retain the server file -> COMMIT -> started().
struct StartCommitted {}; // COMMIT acknowledged after `staged`
struct OutcomeUnknown {}; // the COMMIT outcome is not known
using StartResult = std::variant<StartCommitted, TimerStartRefusal, detail::TimerStartStageResult,
                                 WorkError, detail::LiveUnavailable, OutcomeUnknown>;

// The trusted ports of the three routes. Qt owner; each callback runs once.
class Ports {
  public:
    virtual ~Ports() = default;
    // GET: one observation (TL §2 steps 1-3).
    virtual void read_state(std::function<void(StateRead)> done) = 0;
    // Start: one Start work with this operation key (TL §3); the composition (#1468) admits it by
    // admit_timer_start over the 318.1 in-memory source (no prior R); admit_observed_start below
    // is #280's form over a retained R.
    virtual void start(ApplicationOperationKey operation,
                       std::function<void(StartResult)> done) = 0;
    // Manual pause: LiveClock::unavailable() and LiveClock::set_manual_pause (live_clock.hpp:114,
    // :117). After `done`, not_started means the prerequisite resync found no head or a Ready head
    // (TL G2).
    [[nodiscard]] virtual std::optional<detail::LiveUnavailable> clock_unavailable() const = 0;
    virtual void set_manual_pause(bool on, detail::LiveClockStore::Done done) = 0;
};

// ---- Dispatcher ----

// One request of a family route after the host's access step.
// - Capability disabled: 503 unavailable, no port called (TL §1, §5).
// - GET: NoCut -> the Ready body; StateCut -> lifecycle, phase, Main, Grace and awaiting of
//   advance_timer(head, config, heartbeat) when a heartbeat exists, else of the head;
//   observed_utc_ms the heartbeat's UTC, else the head's; pause_reasons in TL §2 order.
//   StateUnavailable, a head that is not Active or Finished, or a core exception -> 503.
// - POST: the reference phase-4 body scan, then the closed schema (TL §3, §4, §5); a refusal
//   calls no port. Start: key {start_scope, the decoded operation_id bytes}; the result as the
//   TL §3 table. Manual pause: clock_unavailable() == not_started -> 200 not_started with no
//   call; otherwise set_manual_pause(paused) and the outcome as the TL §4 table, where a failed
//   outcome after which clock_unavailable() is not_started answers 200 not_started (G2).
// - Replies carry the http-api-v1 §4 headers (Cache-Control, Content-Type, nosniff); 200 bodies
//   are closed; failures are CommonFailure with a null correlation (the host echoes it).
// `done` runs exactly once; nullopt means no reply (a route index outside Route).
class Dispatcher final {
  public:
    Dispatcher(bool enabled, Ports &ports);
    void execute(std::uint32_t route, std::span<const std::byte> body,
                 std::function<void(std::optional<api_negotiation::Reply>)> done);

  private:
    bool enabled_;
    Ports &ports_;
};

// ---- Start admission with the work's own observation (TL §3, gate G5) ----

// Answers the Start observation of one Start work: SessionClockSample{observation.utc_ms}, every
// call, with no other clock read. One per Start work.
class StartObservationClock final : public CurrentSessionClock {
  public:
    explicit StartObservationClock(const detail::LiveStartObservation &observation);
    SessionClockResolution sample_current() override;

  private:
    std::int64_t utc_ms_;
};

// Inside the Start work, after issue_start() gave `observation`: admit_timer_start with a
// ServerFileTimerStartSource on `resolution` built for this work over a StartObservationClock, so
// the admitted facts' observed_utc_ms is observation.utc_ms (no second sample). `session_clock`
// serves only admit_timer_start's session step; `permission` its start check.
[[nodiscard]] std::variant<AdmittedTimerStart, TimerStartRefusal>
admit_observed_start(const SqliteWorkSession &session, const TimerStartCommand &command,
                     const detail::LiveStartObservation &observation,
                     const ServerFileResolution &resolution, CurrentSessionClock &session_clock,
                     TimerCommandPermission &permission, const TimerCommandLimits &limits = {});

} // namespace subathon::server::timer_lifecycle
