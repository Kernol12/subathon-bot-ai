// SPDX-License-Identifier: GPL-3.0-or-later
// #1468: the program's first Start, timer ports and provider gate (timer_ports.hpp). The gate's
// members are defined with the program (program.cpp), which opens it at startup.
#include "timer_ports.hpp"

#include "clock_head_move_p.hpp"
#include "clock_start_checkpoint.hpp"

#include <QUuid>
#include <memory>
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_milestone_target_edits.hpp>
#include <utility>

namespace subathon::server::program {
namespace {
namespace tl = timer_lifecycle;
using detail::LiveUnavailable;

// R as a Start binds it: kind configuration, the file's RCF1, no link (318.1).
RetainedDocument configuration_of(const ServerFileConfiguration &file) {
    return {{RetainedKind::configuration, file.configuration_ref}, file.rules_document, {}};
}

bool committed(const SqliteWorkResult &r) {
    return r.transaction == TransactionOutcome::committed && r.error == WorkError::none &&
           r.value.has_value();
}
} // namespace

MemoryStartSource::MemoryStartSource(const ServerFileConfiguration &file,
                                     const detail::LiveStartObservation &observation)
    : file_(file), observation_(observation) {}

std::optional<TimerStartFacts> MemoryStartSource::facts(const ApplicationReferenceReadView &) {
    return TimerStartFacts{configuration_of(file_), file_.timer.timer_ref, file_.timer.config,
                           file_.timer.initial_main_ms, observation_.utc_ms};
}

std::optional<std::string> MemoryStartSource::issue_lineage() {
    if (std::exchange(issued_, true))
        return std::nullopt;
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

ProgramTimerPermission::ProgramTimerPermission(const SqliteWorkSession &session,
                                               SessionLookupRequest request,
                                               CurrentSessionClock &clock)
    : session_(session), request_(std::move(request)), clock_(clock) {}

AccessDecision ProgramTimerPermission::check(const ApplicationReferenceReadView &,
                                             const ResolvedAccountSession &,
                                             TimerCommandOperation operation,
                                             std::string_view timer_ref) {
    if (operation != TimerCommandOperation::start)
        return ApplicationAccessUnknown{};
    AccountSessionReadScope scope;
    randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
    const auto result = check_timer_permission(session_, request_, scope, clock_,
                                               TimerPermission::start, timer_ref);
    if (const auto *revision = std::get_if<std::uint64_t>(&result))
        return ApplicationAccessAllowed{std::to_string(*revision)};
    switch (std::get<TimerRefusal>(result)) {
    case TimerRefusal::denied:
    case TimerRefusal::unauthenticated:
        return ApplicationAccessDenied{};
    case TimerRefusal::catalog_unavailable:
    case TimerRefusal::unavailable:
        break;
    }
    return ApplicationAccessUnknown{};
}

TimerPorts::TimerPorts(Program &program, SessionLookupRequest session,
                       CurrentSessionClock &session_clock)
    : program_(program), session_(std::move(session)), session_clock_(session_clock) {}

// TL §2. The read is queued behind any resync the clock has pending (one writer FIFO), so the
// clock's state is taken when the read completes: entering or latched -> unavailable; a head
// the clock has not adopted (not_started over a stored head) -> unavailable.
void TimerPorts::read_state(std::function<void(tl::StateRead)> done) {
    read_overlay(program_, std::move(done));
}

void TimerPorts::read_overlay(Program &program, std::function<void(tl::StateRead)> done) {
    Program *p = &program;
    const auto admitted =
        detail::LiveClockStore::read(p->writer_, [p, done](detail::LiveReadOutcome o) {
            const auto off = p->unavailable();
            // A good read rolls back unchanged (live_clock_store.hpp: read writes nothing).
            const bool read = o.transaction == TransactionOutcome::rolled_back &&
                              o.error == WorkError::not_committed;
            if ((off && *off != LiveUnavailable::not_started) || !read)
                return done(tl::StateUnavailable{});
            if (!o.cut) {
                if (off) // not_started on an empty store: Ready
                    return done(tl::NoCut{});
                return done(tl::StateUnavailable{});
            }
            const auto &cut = *o.cut;
            const auto config = p->live_config(cut.head.configuration_ref);
            const auto sas1 = detail::clock_head::decode_sas1(cut.head.envelope.document);
            if (off || cut.pending || !config || !sas1)
                return done(tl::StateUnavailable{});
            done(tl::StateCut{cut.head.timer, cut.heartbeat, config->config, cut.pause.reasons,
                              sas1->clock.observed_utc_ms});
        });
    if (admitted != StorageError::none)
        done(tl::StateUnavailable{});
}

// One Start work in 318.1 order (timer_ports.hpp). `outcome` carries the refusal or stage
// result that rolled the work back; a thrown work failure reaches the completion as WorkError.
void TimerPorts::start(ApplicationOperationKey operation,
                       std::function<void(tl::StartResult)> done) {
    Program *p = &program_;
    if (!p->clock_ || !p->configuration())
        return done(LiveUnavailable::stopped);
    auto issued = p->clock_->issue_start();
    if (const auto *off = std::get_if<LiveUnavailable>(&issued))
        return done(*off);
    auto outcome = std::make_shared<std::optional<tl::StartResult>>();
    const auto admitted = p->enqueue(
        [p, observation = std::get<detail::LiveStartObservation>(std::move(issued)),
         command = TimerStartCommand{std::move(operation), session_}, clock = &session_clock_,
         outcome](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            const auto refuse = [&](tl::StartResult result) -> QVariant {
                session.rollback();
                *outcome = std::move(result);
                return {};
            };
            const auto *file = p->configuration(); // the settings of this turn (#1716)
            MemoryStartSource source(*file, observation);
            ProgramTimerPermission permission(session, command.session, *clock);
            TimerCommandPorts ports{*clock, permission, source};
            auto admission = admit_timer_start(session, command, ports);
            if (const auto *refusal = std::get_if<TimerStartRefusal>(&admission))
                return refuse(*refusal);
            const auto staged = detail::stage_timer_start(
                session, {std::get<AdmittedTimerStart>(std::move(admission)),
                          observation,
                          configuration_of(*file),
                          file->configuration_ref, // the policy binds R (1305.2 D11)
                          {{ApplicationBalanceKind::score, file->milestones.track_ref, 0}}});
            if (const auto *error = std::get_if<WorkError>(&staged))
                return refuse(*error);
            if (const auto stage = std::get<detail::TimerStartStageResult>(staged);
                stage != detail::TimerStartStageResult::staged)
                return refuse(stage);
            if (retain_server_file(session, *file)) // retention_conflict: R or R2 differs
                return refuse(WorkError::invalid_statement);
            // Only here is it certain that nothing was reached before (#1771).
            const auto &track = file->milestones.track_ref;
            const auto &targets = file->milestones.targets;
            const auto &r = file->configuration_ref;
            if (targets.size() <= 64 &&
                !initialize_milestone_track(session, {{p->installation_, track},
                                                      r,
                                                      r,
                                                      "start",
                                                      targets,
                                                      std::vector<MilestoneTrackSeed::Member>{}}))
                return refuse(WorkError::invalid_statement);
            session.commit();
            return 1;
        },
        [p, done, outcome](SqliteWorkResult r) {
            if (r.transaction == TransactionOutcome::outcome_unknown ||
                r.error == WorkError::uncertain_outcome)
                return done(tl::OutcomeUnknown{});
            if (committed(r)) {
                p->bound_ = true; // R and R2 are retained now
                if (p->clock_)
                    p->clock_->started();
                p->gate_->open(); // EQ A: after the acknowledged COMMIT, before the reply
                return done(tl::StartCommitted{});
            }
            if (*outcome)
                return done(std::move(**outcome));
            done(r.error == WorkError::none ? WorkError::not_committed : r.error);
        });
    if (admitted != StorageError::none)
        done(WorkError::writer_unavailable);
}

std::optional<LiveUnavailable> TimerPorts::clock_unavailable() const {
    return program_.unavailable();
}

void TimerPorts::set_manual_pause(bool on, detail::LiveClockStore::Done done) {
    if (!program_.clock_) {
        detail::LiveOutcome refused;
        refused.error = WorkError::writer_unavailable;
        return done(std::move(refused));
    }
    program_.clock_->set_manual_pause(on, std::move(done));
}

} // namespace subathon::server::program
