// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// SESSION-018 (#1297): command-service producers of an admitted timer Start and of the keyed
// recovery review authority echo. Contract: this header plus the examples table of the #1297 PR.
// Both run inside a caller-owned writer work, on its session; both only read and commit
// nothing. The caller decides what its work writes (C1 G1: the #318 Start stage stages the
// initial checkpoint). No HTTP surface (#988, #975); core is unchanged.

#include <subathon/core/downtime_recovery_keyed.hpp>
#include <subathon/core/timer_lifecycle.hpp>
#include <subathon/server/application_service.hpp>
#include <subathon/server/session_resolution.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_retained_context.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace subathon::server {

enum class TimerCommandOperation : std::uint8_t {
    start = 0,
    recovery_review = 1,
    recovery_correction = 2
};

// Trusted permission port. It receives the actor that session resolution established, never a
// caller-supplied account. Only Allowed with a nonempty permission revision is a grant.
class TimerCommandPermission {
  public:
    virtual ~TimerCommandPermission() = default;
    [[nodiscard]] virtual AccessDecision check(const ApplicationReferenceReadView &view,
                                               const ResolvedAccountSession &actor,
                                               TimerCommandOperation operation,
                                               std::string_view timer_ref) = 0;
};

// The configured facts a first Start binds. Absent means unavailable, never a default.
struct TimerStartFacts {
    RetainedDocument configuration; // kind configuration; its reference is the snapshot's
    std::string timer_ref;          // the configured timer; the permission resource
    core::TimerConfig config;
    std::int64_t main_ms{0};         // absolute Main at the first Start; must be positive
    std::int64_t observed_utc_ms{0}; // the authoritative observation of this Start
};
class TimerStartSource {
  public:
    virtual ~TimerStartSource() = default;
    [[nodiscard]] virtual std::optional<TimerStartFacts>
    facts(const ApplicationReferenceReadView &view) = 0;
    // A fresh clock lineage; called once, only after every other check passed.
    [[nodiscard]] virtual std::optional<std::string> issue_lineage() = 0;
};

struct TimerCommandPorts {
    CurrentSessionClock &session_clock;
    TimerCommandPermission &permission;
    TimerStartSource &start;
};
struct TimerCommandLimits {
    std::uint64_t reference_bytes{4096};
    SessionLimits sessions{};
    AccountSessionStoreLimits accounts{};
};

struct TimerStartCommand {
    ApplicationOperationKey operation; // becomes the initial checkpoint's operation key
    SessionLookupRequest session;
};
// Exactly what the initial stage takes from a Start (sqlite_clock_checkpoint.hpp:37-46).
struct AdmittedTimerStart {
    std::string installation; // the resolved session's installation
    std::string timer;        // TimerStartFacts::timer_ref
    std::string lineage;      // issued once by TimerStartSource::issue_lineage
    ApplicationOperationKey operation;
    std::string configuration_ref; // TimerStartFacts::configuration.key.reference
    core::TimerState timer_state;  // Active, Main, main_ms, config grace, not awaiting
    std::int64_t observed_utc_ms{0};
};
// First failing check wins, in this order.
enum class TimerStartRefusal : std::uint8_t {
    invalid_input = 0,             // empty or oversize command ref; before any read
    denied = 1,                    // session missing/revoked/expired, or permission Denied
    access_unknown = 2,            // session source failure, Unknown, or empty revision
    configuration_unavailable = 3, // facts absent, invalid, or main_ms <= 0
    already_started = 4,           // an application head exists
    deadline_reached = 5,          // enabled hard end <= observed_utc_ms (spec l.171)
    lineage_unavailable = 6        // no, empty or oversize lineage issued
};
// Order: input; session; facts; permission (start, timer_ref); head; deadline through core's
// first-Start check (TimerFirstStartDeadlineCheck); then the lineage. A refusal issues no
// lineage, writes nothing and discloses nothing past its own step.
[[nodiscard]] std::variant<AdmittedTimerStart, TimerStartRefusal>
admit_timer_start(const SqliteWorkSession &session, const TimerStartCommand &command,
                  TimerCommandPorts &ports, const TimerCommandLimits &limits = {});

struct KeyedReviewAuthorityRequest {
    SessionLookupRequest session;
    std::string timer_ref; // the slot's timer (C1 G2)
    core::RecoveryKeyedReviewCommand command;
    std::string current_revision; // the checked cut, as C1b K5 encodes it
    std::string observation_ref;  // the decision observation
};
// The only server producer of the echo. Denied: session missing/revoked/expired or review
// permission Denied. Unknown: any other session failure, review Unknown, an empty revision,
// or an empty request ref. Otherwise the echo copies command.command, current_revision,
// observation_ref, the actor's account and the permission revision; record =
// command.expected_record; correction_access is absent without a correction, else the
// recovery_correction decision (allowed with its revision, denied, unknown).
[[nodiscard]] core::RecoveryKeyedReviewAccess
establish_keyed_review_authority(const SqliteWorkSession &session,
                                 const KeyedReviewAuthorityRequest &request,
                                 TimerCommandPorts &ports, const TimerCommandLimits &limits = {});

} // namespace subathon::server
