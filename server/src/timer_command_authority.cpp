// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-018 (#1297): the admitted timer Start producer and the keyed recovery review authority
// echo. Contract: server/include/subathon/server/timer_command_authority.hpp. Both functions
// only read inside the caller's work: the session through the account-session unit, the head
// through the bundle store, and everything else through the trusted ports.
#include "application_reference_read_state.hpp"

#include <QThread>
#include <exception>
#include <memory>
#include <stdexcept>
#include <subathon/core/timer_editorial_commands.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/timer_command_authority.hpp>
#include <utility>

namespace subathon::server {
namespace detail {
// Builds the finite read view that a port receives, as ContributionReviewAccess does. The only
// strong reference to its state expires when the call returns, even when the port throws.
class TimerCommandAccess {
  public:
    template <class F> static auto call(const SqliteWorkSession &session, F fn) {
        auto state = std::make_shared<ApplicationReferenceReadState>();
        state->session = session;
        state->owner = QThread::currentThread();
        ApplicationReferenceReadView view;
        view.state_ = state;
        view.limits_ = state->limits;
        return fn(view);
    }
};
} // namespace detail

namespace {
bool fits(std::string_view ref, std::uint64_t limit) { return !ref.empty() && ref.size() <= limit; }

// Missing, revoked or expired sessions deny; every other session failure is unknown.
bool denies(SessionFailure failure) {
    return failure == SessionFailure::missing || failure == SessionFailure::revoked ||
           failure == SessionFailure::expired ||
           failure == SessionFailure::fresh_authentication_required;
}

// The current-session source over the caller's work, as ReferenceIntake's bridge
// (reference_intake.cpp:5). Typed read failures map to lookup alternatives; a thrown writer or
// input failure is kept and rethrown after resolution, so inability is never a refusal.
class SessionReader final : public CurrentSessionSource {
  public:
    SessionReader(const SqliteWorkSession &session, const AccountSessionStoreLimits &limits)
        : accounts_(session, {{}}, limits) {}
    SessionLookup load_current(const SessionLookupRequest &request,
                               const SessionLimits &limits) override {
        try {
            auto read = accounts_.read_lifecycle_actor(request, limits);
            if (auto *current = std::get_if<LifecycleCurrentSession>(&read))
                return std::move(current->current);
            switch (std::get<AccountSessionReadFailure>(read)) {
            case AccountSessionReadFailure::missing:
                return SessionMissing{};
            case AccountSessionReadFailure::invalid_data:
                return SessionSourceInvalidData{};
            case AccountSessionReadFailure::resource_limit:
                return SessionSourceResourceLimit{};
            case AccountSessionReadFailure::unavailable:
                break;
            }
            return SessionSourceUnavailable{};
        } catch (...) {
            failure_ = std::current_exception();
            return SessionSourceUnavailable{};
        }
    }
    void rethrow() const {
        if (failure_)
            std::rethrow_exception(failure_);
    }

  private:
    SqliteAccountSessionUnit accounts_;
    std::exception_ptr failure_;
};

// Fresh authentication is not required: timer commands are not account changes (1297.1, 5).
AccountSessionResolution resolve(const SqliteWorkSession &session,
                                 const SessionLookupRequest &request, TimerCommandPorts &ports,
                                 const TimerCommandLimits &limits) {
    SessionReader reader(session, limits.accounts);
    auto resolved = resolve_current_account_session(request, false, reader, ports.session_clock,
                                                    limits.sessions);
    reader.rethrow();
    return resolved;
}

AccessDecision check(const SqliteWorkSession &session, TimerCommandPorts &ports,
                     const ResolvedAccountSession &actor, TimerCommandOperation operation,
                     std::string_view timer_ref) {
    return detail::TimerCommandAccess::call(session, [&](const ApplicationReferenceReadView &view) {
        return ports.permission.check(view, actor, operation, timer_ref);
    });
}

// Only Allowed with a nonempty permission revision is a grant.
std::optional<std::string> granted(const AccessDecision &decision) {
    const auto *allowed = std::get_if<ApplicationAccessAllowed>(&decision);
    if (!allowed || allowed->permission_revision_ref.empty())
        return std::nullopt;
    return allowed->permission_revision_ref;
}

bool usable(const TimerStartFacts &facts, std::uint64_t limit) {
    const auto &config = facts.config;
    return facts.configuration.key.kind == RetainedKind::configuration &&
           fits(facts.configuration.key.reference, limit) &&
           !facts.configuration.document.isNull() && fits(facts.timer_ref, limit) &&
           facts.main_ms > 0 &&
           (config.end_mode == core::TimerEndMode::Immediate ||
            config.end_mode == core::TimerEndMode::Grace ||
            config.end_mode == core::TimerEndMode::Confirmation) &&
           (config.grace_reuse == core::GraceReuse::Fresh ||
            config.grace_reuse == core::GraceReuse::Shared) &&
           config.grace_duration_ms >= 0;
}

// Core's first-Start check on the Ready timer this Start would leave (spec l.171): an enabled
// hard end at or before the observation blocks. The snapshot revision is the configuration
// being started; no other value of the result is used.
bool deadline_reached(const TimerStartFacts &facts, const TimerStartCommand &command,
                      const ResolvedAccountSession &actor, const std::string &permission,
                      std::uint64_t limit) {
    const auto &revision = facts.configuration.key.reference;
    core::TimerEditorialInput input;
    input.current = {revision,
                     {{core::TimerLifecycle::Ready, core::CountdownPhase::Main, facts.main_ms,
                       facts.config.grace_duration_ms, false},
                      0,
                      std::nullopt,
                      facts.config}};
    input.command = {command.operation.operation_ref, revision, actor.account_ref, std::nullopt,
                     core::TimerFirstStartDeadlineCheck{}};
    input.access = {core::TimerEditorialAccessState::allowed, permission};
    input.observations = {{0, facts.observed_utc_ms, false}};
    input.final_utc_ms = facts.observed_utc_ms;
    core::TimerEditorialLimits limits;
    limits.reference_bytes = limit;
    const auto disposition =
        core::project_timer_editorial_command(input, limits).data().disposition;
    if (disposition == core::TimerEditorialDisposition::start_deadline_blocked)
        return true;
    if (disposition == core::TimerEditorialDisposition::start_deadline_clear)
        return false;
    throw std::logic_error("The first-Start check returned no deadline result");
}
} // namespace

std::variant<AdmittedTimerStart, TimerStartRefusal>
admit_timer_start(const SqliteWorkSession &session, const TimerStartCommand &command,
                  TimerCommandPorts &ports, const TimerCommandLimits &limits) {
    using Refusal = TimerStartRefusal;
    const auto limit = limits.reference_bytes;
    if (!fits(command.operation.operation_scope, limit) ||
        !fits(command.operation.operation_ref, limit) ||
        !fits(command.session.installation_ref, limit))
        return Refusal::invalid_input;

    const auto resolution = resolve(session, command.session, ports, limits);
    if (const auto *failure = std::get_if<SessionFailure>(&resolution))
        return denies(*failure) ? Refusal::denied : Refusal::access_unknown;
    const auto &actor = std::get<ResolvedAccountSession>(resolution);

    const auto facts = detail::TimerCommandAccess::call(
        session, [&](const ApplicationReferenceReadView &view) { return ports.start.facts(view); });
    if (!facts || !usable(*facts, limit))
        return Refusal::configuration_unavailable;

    const auto decision =
        check(session, ports, actor, TimerCommandOperation::start, facts->timer_ref);
    if (std::holds_alternative<ApplicationAccessDenied>(decision))
        return Refusal::denied;
    const auto permission = granted(decision);
    if (!permission)
        return Refusal::access_unknown;

    if (SqliteApplicationBundleStore(session).read_state())
        return Refusal::already_started;
    if (deadline_reached(*facts, command, actor, *permission, limit))
        return Refusal::deadline_reached;

    auto lineage = ports.start.issue_lineage();
    if (!lineage || !fits(*lineage, limit))
        return Refusal::lineage_unavailable;
    return AdmittedTimerStart{actor.installation_ref,
                              facts->timer_ref,
                              std::move(*lineage),
                              command.operation,
                              facts->configuration.key.reference,
                              {core::TimerLifecycle::Active, core::CountdownPhase::Main,
                               facts->main_ms, facts->config.grace_duration_ms, false},
                              facts->observed_utc_ms};
}

core::RecoveryKeyedReviewAccess
establish_keyed_review_authority(const SqliteWorkSession &session,
                                 const KeyedReviewAuthorityRequest &request,
                                 TimerCommandPorts &ports, const TimerCommandLimits &limits) {
    using Refusal = core::RecoveryReviewAccessRefusal;
    if (request.session.installation_ref.empty() || request.timer_ref.empty() ||
        request.current_revision.empty() || request.observation_ref.empty())
        return Refusal::Unknown;

    const auto resolution = resolve(session, request.session, ports, limits);
    if (const auto *failure = std::get_if<SessionFailure>(&resolution))
        return denies(*failure) ? Refusal::Denied : Refusal::Unknown;
    const auto &actor = std::get<ResolvedAccountSession>(resolution);

    const auto review =
        check(session, ports, actor, TimerCommandOperation::recovery_review, request.timer_ref);
    if (std::holds_alternative<ApplicationAccessDenied>(review))
        return Refusal::Denied;
    const auto permission = granted(review);
    if (!permission)
        return Refusal::Unknown;

    std::optional<core::TimerEditorialAccess> correction_access;
    if (request.command.command.correction) {
        const auto decision = check(session, ports, actor,
                                    TimerCommandOperation::recovery_correction, request.timer_ref);
        if (auto revision = granted(decision))
            correction_access = {core::TimerEditorialAccessState::allowed, std::move(*revision)};
        else if (std::holds_alternative<ApplicationAccessDenied>(decision))
            correction_access = {core::TimerEditorialAccessState::denied, std::nullopt};
        else
            correction_access = {core::TimerEditorialAccessState::unknown, std::nullopt};
    }
    return core::RecoveryKeyedReviewAuthorization{
        {request.command.command, request.current_revision, request.observation_ref,
         actor.account_ref, *permission, std::move(correction_access)},
        request.command.expected_record};
}

} // namespace subathon::server
