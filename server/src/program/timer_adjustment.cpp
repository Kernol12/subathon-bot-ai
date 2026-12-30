// SPDX-License-Identifier: GPL-3.0-or-later
// #1588 part C: TimerPorts::adjust, one manual time correction in one work. Contract:
// docs/contracts/sqlite-timer-adjustments-v1.md, revision 2.
#include "combined_permissions_internal.hpp"
#include "milestone_read.hpp"
#include "timer_adjustment_record.hpp"
#include "timer_ports.hpp"

#include <QtEndian>
#include <algorithm>
#include <set>
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
#include <tuple>
#include <utility>

namespace subathon::server::program {
namespace {
using detail::LiveClockStore;
using detail::LiveUnavailable;
using milestone::Access;
using Failure = AdjustFailure;

// The session and the USE of timer.adjust within one work. The first question loads the one
// permission graph that every later one uses.
class Rights final {
  public:
    Rights(const SqliteWorkSession &session, const SessionLookupRequest &proof,
           CurrentSessionClock &clock, const std::string &installation, const std::string &timer)
        : session_(session), proof_(proof), clock_(clock), installation_(installation),
          timer_(timer), accounts_(session, scope()) {}

    // Absent when the session is current and one single grant covers every amount. Each question
    // reads the session again, and each later one also the revision of the graph.
    std::optional<Failure> refused(std::initializer_list<std::int64_t> amounts) {
        switch (milestone::authorize(true, proof_, accounts_, clock_,
                                     [&](const auto &actor) { return use(actor, amounts); })) {
        case Access::permit:
            return {};
        case Access::unauthorized:
            return Failure::unauthenticated;
        case Access::denied:
            return Failure::forbidden;
        case Access::unavailable:
            break;
        }
        return Failure::unavailable;
    }
    [[nodiscard]] const std::string &actor() const { return input_.actor; }
    [[nodiscard]] std::uint64_t revision() const { return revision_; }

  private:
    using Grant = std::tuple<core::PermissionSourceKind, std::string, std::optional<std::string>,
                             std::optional<std::string>>;
    static AccountSessionReadScope scope() {
        AccountSessionReadScope fresh;
        randombytes_buf(fresh.read_scope_ref.data(), fresh.read_scope_ref.size());
        return fresh;
    }
    bool load(const ResolvedAccountSession &actor) {
        const auto trust = combined_permission_graph_trust();
        auto read = SqlitePermissionGraphUnit(session_, installation_, trust).load();
        auto *graph = std::get_if<StoredPermissionGraph>(&read);
        if (!graph)
            return false;
        auto policy = server::detail::expand_permission_policy(graph->use, actor.account_ref,
                                                               PermissionGraphLimits{}.items);
        if (!policy)
            return false;
        revision_ = graph->revision;
        input_ = {actor.account_ref,  {}, std::move(graph->catalog), graph->owner,
                  std::move(*policy), {}};
        return true;
    }
    bool unchanged() const {
        const auto rows = session_.execute(
            {"SELECT 1 FROM main.subathon_permission_head WHERE installation_ref=? AND revision=?",
             {QByteArray::fromStdString(installation_), [this] {
                  QByteArray bytes(8, '\0');
                  qToBigEndian(quint64(revision_), bytes.data());
                  return bytes;
              }()}});
        return rows.size() == 1;
    }
    Access use(const ResolvedAccountSession &actor, std::initializer_list<std::int64_t> amounts) {
        if (actor.installation_ref != installation_)
            return Access::unavailable;
        if (revision_ == 0 ? !load(actor) : actor.account_ref != input_.actor || !unchanged())
            return Access::unavailable;
        input_.snapshot = actor.snapshot_ref;
        std::optional<std::set<Grant>> common;
        for (const auto amount : amounts) {
            input_.request = {"timer.adjust",
                              {{"timer", timer_}},
                              {{"adjustment", "ms", {std::to_string(amount), "1"}}}};
            std::set<Grant> fitting;
            try {
                const auto decision = core::evaluate_effective_permission(input_);
                if (decision.data().outcome != core::PermissionOutcome::permit)
                    return Access::denied;
                using enum core::PermissionSourceDisposition;
                for (const auto &row : decision.data().sources)
                    if (row.disposition == permit_witness || row.disposition == fitting_allow)
                        fitting.emplace(row.kind, row.source, row.grant, row.role);
            } catch (const core::EffectivePermissionFailure &failure) {
                return failure.code() == core::EffectivePermissionError::facts_unavailable
                           ? Access::denied
                           : Access::unavailable;
            }
            if (common)
                std::erase_if(*common, [&](const Grant &one) { return !fitting.contains(one); });
            else
                common = std::move(fitting);
        }
        return common && !common->empty() ? Access::permit : Access::denied;
    }

    const SqliteWorkSession &session_;
    const SessionLookupRequest &proof_;
    CurrentSessionClock &clock_;
    const std::string &installation_, &timer_;
    SqliteAccountSessionUnit accounts_;
    std::uint64_t revision_{0};
    core::EffectivePermissionInput input_;
};

bool valid(const adjustment::Command &command) {
    const auto reference = [](const std::string &ref) { return !ref.empty() && ref.size() <= 256; };
    const auto &policy = command.delta.negative_policy;
    return reference(command.operation) && reference(command.revision) &&
           (!command.reason || command.reason->size() <= 256) &&
           (!policy || (command.delta.requested_ms < 0 &&
                        (*policy == core::RefundDeficitPolicy::StopAtZero ||
                         *policy == core::RefundDeficitPolicy::CarryTimeDebt ||
                         *policy == core::RefundDeficitPolicy::RequireReview)));
}

// The clock answers from memory. It has to know the same head, pause and heartbeat as the store.
bool agrees(const detail::LiveCut &live, const detail::LiveStoredCut &cut) {
    const auto &beat = cut.heartbeat;
    const auto &first = live.segments;
    return live.clock_lineage == cut.clock_lineage && live.paused == !cut.pause.reasons.empty() &&
           first.size() == (beat ? 2U : 1U) &&
           (!beat || (first[0].elapsed_ms == beat->elapsed_ms &&
                      first[0].utc_now_ms == beat->utc_now_ms && !first[0].paused));
}

Adjusted answer(const core::TimerEditorialProposalData &data) {
    return {data.disposition, data.prerequisite, data.adjustment.value(), data.warning};
}

// The work without its end. `staged` says that the caller has to commit. A thrown failure ends
// the work as unavailable.
AdjustResult correct(Program &program, const std::string &installation,
                     const SqliteWorkSession &session, const SessionLookupRequest &proof,
                     CurrentSessionClock &clock, adjustment::Command command, bool &staged) {
    const auto &file = *program.configuration(); // the settings of this turn (#1716)
    const auto &timer_ref = file.timer.timer_ref;
    const auto requested = command.delta.requested_ms;
    Rights rights(session, proof, clock, installation, timer_ref);
    if (const auto why = rights.refused({requested}))
        return *why;
    if (!valid(command))
        return Failure::invalid_command;
    command.actor = rights.actor();

    const detail::LiveConfig config{file.configuration_ref, file.timer.config};
    const auto cut = LiveClockStore::editable(session, installation, timer_ref, config);
    const adjustment::Bound bound{installation, timer_ref, cut ? cut->timer_lineage : std::string(),
                                  config, file.timer.maximum_main_ms};
    // An exact repeat comes before the present revision and never samples the time.
    if (const auto stored = adjustment::find(session, bound, command.actor, command.operation)) {
        const auto &was = stored->data.input.command;
        const auto &delta = std::get<core::TimerSignedDelta>(was.payload);
        if (was.expected_revision != command.revision || was.reason != command.reason ||
            delta.requested_ms != requested ||
            delta.negative_policy != command.delta.negative_policy)
            return Failure::conflict;
        const auto actual = adjustment::actual(*stored->data.adjustment);
        if (const auto why = rights.refused({requested, actual}))
            return *why;
        return answer(stored->data);
    }
    const auto latest = adjustment::latest(session, bound);
    const auto timer = cut ? cut->head.timer : core::TimerState{};
    const auto mask = cut ? adjustment::pause_mask(cut->pause.reasons) : std::uint8_t{0};
    if (command.revision !=
        adjustment::revision(bound, timer, mask, latest ? latest->root : qint64(0)))
        return Failure::revision_conflict;
    if (timer.lifecycle != core::TimerLifecycle::Active)
        return Adjusted{core::TimerEditorialDisposition::prerequisite_not_ready,
                        timer.lifecycle == core::TimerLifecycle::Ready
                            ? core::TimerEditorialPrerequisite::first_start_absolute_main
                            : core::TimerEditorialPrerequisite::finished_policy,
                        {requested, 0, 0, 0, 0, requested},
                        {}};

    const auto projected = program.project(cut->head);
    const auto *live = std::get_if<detail::LiveCut>(&projected);
    if (!live || !agrees(*live, *cut))
        return Failure::unavailable;
    adjustment::Correction correction{0,
                                      adjustment::project(bound, command, rights.revision(), timer,
                                                          cut->head.time_debt_ms, live->segments)};
    const auto &data = correction.data;
    if (data.disposition != core::TimerEditorialDisposition::accepted)
        return answer(data);
    if (const auto why = rights.refused({requested, adjustment::actual(*data.adjustment)}))
        return *why;
    std::int64_t elapsed = 0;
    for (const auto &step : live->segments)
        elapsed += step.elapsed_ms;
    const auto &after = *data.accepted_after;
    if (!LiveClockStore::stage(session, *cut, config,
                               {live->observation_ref, live->clock_lineage, live->utc_ms, elapsed},
                               {adjustment::key(bound, command.actor, command.operation),
                                adjustment::state_purpose, after.timer, after.time_debt_ms,
                                live->segments}))
        return Failure::unavailable;
    correction.root = cut->revision + 1; // stage has checked the counters
    adjustment::insert(session, bound, correction);
    staged = true;
    return answer(data);
}
} // namespace

void TimerPorts::adjust(core::TimerSignedDelta delta, std::string operation,
                        std::string expected_revision, std::optional<std::string> reason,
                        std::function<void(AdjustResult)> done) {
    Program *p = &program_;
    // As in start: without a clock, as in a copy that waits for its review, or with a latched one
    // nothing runs.
    const auto off = p->unavailable();
    if ((off && *off != LiveUnavailable::not_started) || !p->configuration())
        return done(Failure::unavailable);
    struct Reply {
        std::optional<AdjustResult> result;
        bool staged{false}; // the result counts only after the acknowledged COMMIT
    };
    auto reply = std::make_shared<Reply>();
    const auto admitted = p->enqueue(
        [p, proof = session_, clock = &session_clock_, reply,
         command =
             adjustment::Command{
                 {}, std::move(operation), std::move(expected_revision), std::move(reason), delta}](
            auto context) -> QVariant {
            const auto session = context.begin();
            reply->result =
                correct(*p, p->installation_, session, proof, *clock, command, reply->staged);
            if (!reply->staged) {
                session.rollback();
                return {};
            }
            session.commit();
            return 1;
        },
        [p, done, reply](const SqliteWorkResult &r) {
            if (r.transaction == TransactionOutcome::outcome_unknown ||
                r.error == WorkError::uncertain_outcome)
                return done(Failure::outcome_unknown);
            const bool saved = r.transaction == TransactionOutcome::committed &&
                               r.error == WorkError::none && r.value;
            const bool read = r.transaction == TransactionOutcome::rolled_back &&
                              r.error == WorkError::not_committed;
            if (!reply->result || !(reply->staged ? saved : read))
                return done(Failure::unavailable);
            if (saved && p->clock_)
                p->clock_->started();
            done(std::move(*reply->result));
        });
    if (admitted != StorageError::none)
        done(Failure::unavailable);
}
} // namespace subathon::server::program
