// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3, Part of #1306): the program's first Start, its timer family ports and the
// provider connection gate. Contract: this header, the PR case table and advisor rulings
// 1468.1/1468.2; TL = docs/contracts/http-api-timer-lifecycle-v1.md. Server-private; every
// member runs on the program's Qt owner thread unless stated.
#pragma once
#include "program.hpp"
#include "timer_lifecycle_routes.hpp"

#include <functional>
#include <optional>
#include <string>
#include <subathon/core/timer_editorial_commands.hpp>
#include <subathon/server/timer_command_authority.hpp>
#include <vector>

namespace subathon::server::program {

// 318.1: the in-memory TimerStartSource of one Start work. W1 refuses any retained
// configuration (ST11), so the first Start cannot read R back; the facts come from the
// validated server file and the work's own issue_start() observation:
//   configuration   = {{configuration, file.configuration_ref}, file.rules_document, no link}
//   timer_ref       = file.timer.timer_ref, config = file.timer.config
//   main_ms         = file.timer.initial_main_ms
//   observed_utc_ms = observation.utc_ms (gate G5: no clock read of its own)
// facts() reads nothing from the view. issue_lineage() answers one fresh lineage, once; later
// calls answer nullopt. Both live for one Start work only.
class MemoryStartSource final : public TimerStartSource {
  public:
    MemoryStartSource(const ServerFileConfiguration &file,
                      const detail::LiveStartObservation &observation);
    [[nodiscard]] std::optional<TimerStartFacts>
    facts(const ApplicationReferenceReadView &view) override;
    [[nodiscard]] std::optional<std::string> issue_lineage() override;

  private:
    const ServerFileConfiguration &file_;
    detail::LiveStartObservation observation_;
    bool issued_{false};
};

// The production TimerCommandPermission of one writer work (TL G1): `start` checks
// check_timer_permission(session, request, scope, clock, TimerPermission::start, timer_ref) on
// this work. A revision is Allowed with its decimal text; denied and unauthenticated are
// Denied; catalog_unavailable and unavailable are Unknown. Other operations are Unknown.
class ProgramTimerPermission final : public TimerCommandPermission {
  public:
    ProgramTimerPermission(const SqliteWorkSession &session, SessionLookupRequest request,
                           CurrentSessionClock &clock);
    [[nodiscard]] AccessDecision check(const ApplicationReferenceReadView &view,
                                       const ResolvedAccountSession &actor,
                                       TimerCommandOperation operation,
                                       std::string_view timer_ref) override;

  private:
    const SqliteWorkSession &session_;
    SessionLookupRequest request_;
    CurrentSessionClock &clock_;
};

// EQ A (owner, #1468): provider sessions connect only after Start is saved. The gate opens at
// most once per program lifetime, on the owner thread:
// - after the acknowledged COMMIT of the program's Start work (W1), before its reply; or
// - at startup, when clock entry ends running on a started head.
// It never opens on a refusal, a rollback, an unknown COMMIT outcome, a Ready store or a
// latched clock (review_pending, unqualified, reanchor_required, configuration, stopped).
// Every enrolled connector runs exactly once: when the gate opens, or at once when it is
// enrolled after the gate opened. #1469 (child 4) enrolls the provider sessions; this task
// enrolls only controlled adapters.
class ProviderGate final {
  public:
    using Connect = std::function<void()>;
    void enroll(Connect connect);
    [[nodiscard]] bool is_open() const;

  private:
    friend class Program;    // at startup (await_entry)
    friend class TimerPorts; // after W1's acknowledged COMMIT
    void open();
    bool open_{false};
    std::vector<Connect> waiting_;
};

// #1588: the answer to a manual correction, the complete result of timer-editorial-commands-api-v1
// without any timer value, and what refuses one. Only outcome_unknown leaves open whether it was
// saved; the same operation then finds out.
struct Adjusted {
    core::TimerEditorialDisposition disposition;
    core::TimerEditorialPrerequisite prerequisite;
    core::TimerEditorialAdjustment adjustment;
    std::optional<core::TimerCapWarning> warning; // never set for a correction
};
enum class AdjustFailure : std::uint8_t {
    unauthenticated,
    forbidden, // no single current grant covers the request and its actual effect
    invalid_command,
    conflict, // the operation is stored with another intent
    revision_conflict,
    unavailable,
    outcome_unknown
};
using AdjustResult = std::variant<Adjusted, AdjustFailure>;

// #1845: what a change of the maximum or the fixed end starts from. Valid in its work only.
struct TimerLimits {
    detail::LiveStoredCut cut;            // before any observation; its revision is the root
    core::TimerEditorialSnapshot current; // the same timer with the settings in force
    std::uint8_t mask{0};                 // the active pause reasons
};

// The timer family's trusted ports (timer_lifecycle::Ports) on a running program, for the
// requests of one resolved session (`session`, from the access step's command). `session_clock`
// is the current session clock (production: the Host's); it serves admit_timer_start's
// session step and the permission check, never the Start facts. The program outlives it.
// - read_state: TL §2 steps 1-3, one LiveClockStore::read on the program's writer.
// - start: one Start work in 318.1 order with key `operation`: LiveClock::issue_start() ->
//   admit_timer_start{session_clock, ProgramTimerPermission, MemoryStartSource} ->
//   stage_timer_start{admitted, observation, R, policy_revision_ref R, balances
//   {score, file.milestones.track_ref, 0}} -> retain_server_file (R already present, R2
//   inserted) -> initialize_milestone_track{R, targets, empty prefix `start`} for 0 to 64 targets
//   (#1771) -> COMMIT acknowledged -> LiveClock::started(), then the ProviderGate opens and
//   `done` gets StartCommitted. A refusal or failure writes nothing and keeps the gate closed.
// - clock_unavailable / set_manual_pause: the program's LiveClock (TL §4).
// - adjust (#1588): one work of sqlite-timer-adjustments-v1.md. An exact repeat answers the stored
//   result and writes nothing. Not a route: part D owns the HTTP side.
class TimerPorts final : public timer_lifecycle::Ports {
  public:
    TimerPorts(Program &program, SessionLookupRequest session, CurrentSessionClock &session_clock);
    // Session-free observation only, after the overlay verifier permits this read.
    static void read_overlay(Program &program,
                             std::function<void(timer_lifecycle::StateRead)> done);
    void read_state(std::function<void(timer_lifecycle::StateRead)> done) override;
    void start(ApplicationOperationKey operation,
               std::function<void(timer_lifecycle::StartResult)> done) override;
    [[nodiscard]] std::optional<detail::LiveUnavailable> clock_unavailable() const override;
    void set_manual_pause(bool on, detail::LiveClockStore::Done done) override;
    void adjust(core::TimerSignedDelta delta, std::string operation, std::string expected_revision,
                std::optional<std::string> reason, std::function<void(AdjustResult)> done);
    // #1845 part A, timer-limit-proposals-v1.md: both only read and calculate, within the caller's
    // work, and check no right. No running command calls them yet. limits() is absent before the
    // first Start and never samples the time. propose() takes the answer of Program::project() for
    // the head of `read` in the same work. It is absent for another kind of command and for a cut
    // that does not belong to `read`, and throws the TimerEditorialFailure of the core.
    [[nodiscard]] static std::optional<TimerLimits> limits(Program &program,
                                                           const SqliteWorkSession &session);
    [[nodiscard]] static std::optional<core::TimerEditorialProposalData>
    propose(const TimerLimits &read, const detail::LiveCut &live,
            const core::TimerEditorialCommand &command, const core::TimerEditorialAccess &access);

  private:
    Program &program_;
    SessionLookupRequest session_;
    CurrentSessionClock &session_clock_;
};

} // namespace subathon::server::program
