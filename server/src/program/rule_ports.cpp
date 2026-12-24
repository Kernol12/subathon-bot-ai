// SPDX-License-Identifier: GPL-3.0-or-later
#include "intake.hpp"
#include "keyed_recovery_store.hpp"
#include "milestone_read.hpp"
#include "reviewed_credit_p.hpp"
#include "rule_chain_codec.hpp"
#include "sqlite_connector_intake_holds.hpp"
#include <QCryptographicHash>
#include <QTimer>
#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/rule_action_authority.hpp>
#include <subathon/server/sqlite_application_holds.hpp>
#include <subathon/server/sqlite_financial_refunds.hpp>

namespace subathon::server::program {
namespace rs = chain_state;
struct RulePorts::State : QObject {
    Program &program;
    SqliteWriter &writer;
    ServerFileResolution resolution;
    const ServerFileConfiguration &file;
    rs::RootCapture root;
    rule_intake::Arrivals arrivals;
    PermissionGraphRuleAuthority authority;
    detail::LiveRuleCreditClock clock;
    ServerFileRuleActions actions;
    ProgramMilestones milestones;
    rs::RuleChainHost host;
    // A decision ended uncertain or abnormally after its COMMIT. Only a restart clears it.
    bool stopped{};

    State(Program &p, std::string installation, std::string author, ProgramMilestones m,
          rs::ChainStoreLimits limits)
        : program(p), writer(Intake::writer(p)), resolution(*p.configuration()),
          file(std::get<ServerFileConfiguration>(resolution)),
          root{file.rules, std::vector<std::string>(file.rules.data().rules.size(), author)},
          arrivals(installation, root, 1),
          authority(installation, combined_permission_graph_trust()), clock(Intake::clock(p)),
          actions(resolution, clock), milestones(std::move(m)),
          host(writer, installation, {arrivals, actions, milestones, &authority}, limits) {}

    std::optional<RuleCreditCut> cut(const SqliteWorkSession &s,
                                     const ApplicationStateSnapshot &head) {
        if (program.unavailable() || server_file_policy_check(file, head.configuration_ref))
            return {};
        SqliteRetainedContextStore store(s);
        auto r = store.find({RetainedKind::configuration, file.configuration_ref});
        auto r2 = store.find({RetainedKind::configuration, file.file_ref});
        if (!r || !r2 || r->document != file.rules_document || r2->document != file.file_document ||
            r->configuration || r2->configuration)
            return {};
        return clock.advance(s, head);
    }

    // Host methods use idle owner work themselves. Always return to the loop
    // before probing, including from the previous transaction's completion.
    using Ready = std::function<void(std::optional<RuleCreditCut>)>;
    void defer(Ready ready, int delay = 0) {
        QTimer::singleShot(delay, this, [this, ready = std::move(ready)] {
            if (stopped)
                return ready({});
            if (program.unavailable() == detail::LiveUnavailable::entering)
                return defer(ready, 1);
            if (program.unavailable())
                return ready({});
            std::optional<RuleCreditCut> projected;
            auto result = writer.run_idle_owner_work([&](auto ctx) -> QVariant {
                auto session = ctx.begin();
                if (auto head = SqliteApplicationBundleStore(session).read_state())
                    projected = cut(session, *head);
                session.rollback();
                return {};
            });
            if (result.error == WorkError::busy)
                return defer(ready, 1);
            if (result.transaction != TransactionOutcome::rolled_back ||
                result.error != WorkError::not_committed)
                projected.reset();
            ready(std::move(projected));
        });
    }
};
RulePorts::RulePorts(Program &p, std::string i, std::string a, ProgramMilestones m,
                     rs::ChainStoreLimits limits)
    : state_(std::make_unique<State>(p, std::move(i), std::move(a), std::move(m), limits)) {}
RulePorts::~RulePorts() = default;
void RulePorts::start(std::function<void(RuleEntry)> done) {
    state_->defer([this, done = std::move(done)](auto cut) {
        auto result = cut ? state_->host.start() : rs::ChainRefusal::unavailable;
        done({result, std::move(cut), state_->file.file_ref});
    });
}
void RulePorts::drive_one(std::function<void(RuleTurn)> done) {
    state_->defer([this, done = std::move(done)](auto cut) {
        done(cut ? state_->host.step() : rs::Turn{rs::TurnOutcome::stopped, {}, {}});
    });
}
std::variant<Inert, RuleReview> RulePorts::review(std::optional<rs::chain::ChainKey> key) const {
    auto &host = state_->host;
    return RuleReview{host.review(), host.audits(), host.notices(),
                      key ? host.rows(*key) : std::nullopt};
}
Answer<RuleCreditCut> RulePorts::credit_cut(const SqliteWorkSession &s,
                                            const ApplicationStateSnapshot &head) {
    return state_->cut(s, head);
}

namespace {
namespace rc = reviewed_credit;
using rc::Details;
using rc::Preview;
using rc::Reason;
using PreviewStatus = rc::Status;
using Paused = rule_intake::Arrivals::Paused;

void block(Details &d, Reason reason) {
    if (std::ranges::find(d.blockers, reason) == d.blockers.end())
        d.blockers.push_back(reason);
}

// Only the ordinary review dimension changes in this projection.
void eligibility(Details &d, core::ContributionState state) {
    state.conditions.review = core::ContributionReview::accepted;
    for (auto reason : core::assess_contribution_eligibility(state).blockers) {
        using enum core::ContributionBlocker;
        switch (reason) {
        case payment_evidence_required:
        case evidence_review_required:
        case record_only_policy:
            block(d, Reason::evidence);
            break;
        case missing_source_amount:
        case missing_rate:
        case valuation_unresolved:
            block(d, Reason::valuation);
            break;
        case settlement_review_required:
        case settlement_record_only:
            block(d, Reason::settlement);
            break;
        default:
            throw review_detail::Invalid{};
        }
    }
}

core::PauseReasons pause_reasons(const SqliteWorkSession &s, const ApplicationStateSnapshot &head,
                                 bool paused) {
    const auto rows = s.execute(
        {R"(SELECT document,pending_revision IS NOT NULL FROM main.subathon_clock_checkpoint
 WHERE singleton=1 AND base_token=? AND configuration_ref=? AND typeof(document)='blob'
 AND length(document) BETWEEN 1 AND 262144
 AND (pending_revision IS NULL)=(pending_ordinal IS NULL) LIMIT 2)",
         {QByteArray::fromStdString(head.token),
          QByteArray::fromStdString(head.configuration_ref)}});
    review_detail::require(rows.size() == 1);
    auto slot = detail::decode_keyed_slot(rows.front()[0].toByteArray());
    review_detail::require(slot && paused == !slot->pause.reasons.empty() &&
                           slot->pause.reasons.contains(core::PauseReason::RecoveryReview) ==
                               rows.front()[1].toBool());
    return slot->pause.reasons;
}

bool read_stops(Details &d, const rs::FirstTrial &trial, const rs::RootCapture &capture) {
    for (const auto &rule : trial.pass.rules) {
        if (!rule.stop)
            continue;
        const auto &stop = *rule.stop;
        auto channel = stop.detail ? stop.detail->channel : std::nullopt;
        d.stops.push_back({capture.configuration.data().rules.at(rule.captured_index).rule_ref,
                           stop.position, stop.refusal, channel});
        using enum core::RuleActionRefusal;
        if (stop.refusal == authority_unavailable)
            block(d, Reason::authority_unavailable);
        else if (stop.refusal == authorization_hold && channel == core::RuleAuthorityChannel::use)
            block(d, Reason::author_use);
        else if (stop.refusal == authorization_hold && channel == core::RuleAuthorityChannel::grant)
            block(d, Reason::author_grant);
        else if (stop.refusal != handler_refusal || !stop.detail ||
                 stop.detail->opaque_reason != "timer_finished")
            return false;
    }
    return true;
}

bool project_award(Details &d, const ServerFileConfiguration &file, rs::UnitEffects &unit) {
    const auto before = milestone::progression(file, unit.advanced_before, milestone::Derive{});
    const auto after = milestone::progression(file, unit.after, milestone::Derive{});
    if (!before || !after || before->completed_prefix.size() > after->completed_prefix.size())
        return false;
    rc::Award award;
    award.track_ref = file.milestones.track_ref;
    for (auto i = before->completed_prefix.size(); i < after->completed_prefix.size(); ++i) {
        const auto &target = file.milestones.targets.at(i);
        award.crossings.push_back({target.milestone_ref, target.target_micro_points});
    }
    auto add = [](std::int64_t &total, std::int64_t amount) {
        return !__builtin_add_overflow(total, amount, &total);
    };
    for (const auto &effect : unit.effects) {
        for (const auto &c : effect.components) {
            using enum ApplicationComponentKind;
            bool valid = false;
            switch (c.kind) {
            case main_delta:
                valid = add(award.main_added_ms, c.units);
                break;
            case debt_delta:
                valid =
                    !__builtin_sub_overflow(award.debt_repaid_ms, c.units, &award.debt_repaid_ms);
                break;
            case cap_limited_time:
                valid = add(award.cap_loss_ms, c.units);
                break;
            case score:
                valid = add(award.micro_points, c.units);
                break;
            default:
                return false;
            }
            if (!valid) {
                block(d, Reason::numeric);
                return true;
            }
        }
    }
    award.requests = std::move(unit.requests);
    award.actuals = std::move(unit.effects);
    d.award = std::move(award);
    return true;
}

// SRP1 uses the plan's lossless framing plus settlement admission. File and
// capture fix every action payload. Record ordered outcomes and deltas, never
// the clock envelope, elapsed segments, head token or absolute Main balance.
rc::Basis basis(const rc::Request &request, const std::string &revision, const Paused &source,
                const ServerFileConfiguration &file, const rs::FirstTrial &trial, const Details &d,
                const ApplicationHoldActiveSet &holds, const std::optional<std::string> &ordinary,
                const core::PauseReasons &pause, const rs::UnitEffects &unit) {
    review_detail::Encode w(32 * 1024 * 1024);
    w.raw("SRP1");
    w.b(request.account.installation_ref);
    w.b(request.account.principal_ref);
    w.u8(unsigned(d.intent));
    w.number(d.subject.cid.value);
    w.number(d.subject.receipt.value);
    w.b(revision);
    w.b(source.author);
    w.b(source.inputs.plan.plan_ref);
    review_detail::plan_fields(w, source.inputs.selected_plan);
    auto settlement = [&](const core::SettlementAdmission &a) {
        w.u8(unsigned(a.policy));
        w.b(a.policy_ref);
        w.u8(unsigned(a.reason));
        w.opt(a.review_decision, [&](const auto &r) {
            w.u8(unsigned(r.choice));
            w.b(r.decision_ref);
            w.b(r.actor_ref);
        });
    };
    settlement(
        source.inputs.selected_plan.captured.contribution_state.conditions.settlement_admission);
    const auto &record = source.inputs.current_contribution->contribution;
    review_detail::state_fields(w, record.state);
    settlement(record.state.conditions.settlement_admission);
    w.opt(record.activity_identity, [&](const auto &a) {
        w.b(a.origin.provider);
        w.b(a.origin.source_account);
        w.b(a.identifier_namespace);
        w.b(a.opaque_id);
    });
    w.b(encode_rule_configuration(source.capture.configuration));
    w.b(rs::codec::encode_capture({source.arrival.kind, source.arrival.facts,
                                   source.capture.authors, source.arrival.context_modifiers}));
    w.b(file.file_document);
    w.b(file.rules_document);
    w.b(trial.last_resume);
    w.vec(holds.holds, [&](const auto &h) {
        w.b(h.current_version.locator.hold_ref);
        w.b(h.current_version.locator.version_ref);
    });
    w.opt(ordinary, [&](const auto &v) { w.b(v); });
    w.vec(d.blockers, [&](auto reason) { w.u8(unsigned(reason)); });
    w.u32(pause.size());
    for (auto reason : pause)
        w.u8(unsigned(reason));
    auto branch = [&](const core::TimerState &timer) {
        w.u8(unsigned(timer.lifecycle));
        w.u8(unsigned(timer.phase));
        w.flag(timer.awaiting_confirmation);
    };
    branch(unit.advanced_before.timer);
    branch(unit.after.timer);
    w.i64(unit.advanced_before.time_debt_ms);
    w.vec(unit.advanced_before.balances, [&](const auto &b) {
        w.u8(unsigned(b.kind));
        w.b(b.target_ref);
        w.i64(b.units);
    });
    w.u8(unsigned(trial.result));
    w.vec(trial.snapshots, [&](const auto &snapshot) { w.b(snapshot); });
    w.vec(trial.pass.rules, [&](const auto &r) {
        w.u32(r.captured_index);
        w.vec(r.accepted, [&](const auto &a) { w.u32(a.key.position); });
    });
    w.vec(d.stops, [&](const auto &stop) {
        w.b(stop.rule_ref);
        w.u32(stop.position);
        w.u8(unsigned(stop.refusal));
        w.opt(stop.channel, [&](auto channel) { w.u8(unsigned(channel)); });
    });
    w.opt(d.award, [&](const auto &award) {
        w.b(award.track_ref);
        w.vec(award.requests, [&](const auto &r) {
            w.b(r.rule_ref);
            w.b(r.action_ref);
            w.b(r.action_version_ref);
            w.b(r.target_ref);
            w.u8(unsigned(r.unit));
            w.exact(r.exact_requested_units);
            w.i64(r.requested_units);
        });
        w.vec(award.actuals, [&](const auto &effect) {
            w.i64(effect.request_ordinal);
            w.vec(effect.components, [&](const auto &c) {
                w.u8(unsigned(c.kind));
                w.i64(c.units);
                w.opt(c.target_ref, [&](const auto &target) { w.b(target); });
            });
        });
        w.vec(award.crossings, [&](const auto &c) {
            w.b(c.milestone_ref);
            w.i64(c.target_micro_points);
        });
    });
    const auto digest = QCryptographicHash::hash(w.data, QCryptographicHash::Sha256);
    rc::Basis answer{};
    review_detail::require(std::size_t(digest.size()) == answer.size());
    std::copy(digest.begin(), digest.end(), answer.begin());
    return answer;
}
// A Reject never reads as finished, and inert and ready are no refusals.
rc::DecisionStatus refusal(PreviewStatus status) {
    using enum rc::DecisionStatus;
    switch (status) {
    case PreviewStatus::stale:
        return stale;
    case PreviewStatus::held:
        return held;
    case PreviewStatus::needs_resume:
        return needs_resume;
    case PreviewStatus::unsupported:
        return unsupported;
    case PreviewStatus::denied:
        return denied;
    default:
        return unavailable;
    }
}
} // namespace

struct RulePorts::Deciding {
    const rc::DecisionRequest &asked;
    QByteArray request{};
    rc::DecisionReply known{}; // Of a used key, inert for a free one.
    QByteArray outcome{};      // Of the Ready projection, written before any row changes.

    // Reauthorize a stored decision under its own facts, then compare the request.
    bool find(const SqliteWorkSession &s, const SessionLookupRequest &proof, rc::Reviewer &reviewer,
              const std::string &revision) {
        const auto record = rc::find_record(s, asked);
        if (!record)
            return false;
        known.status = rc::DecisionStatus::unavailable;
        for (auto check : {rc::Check::authorize, rc::Check::disclose}) {
            const auto decision =
                reviewer.check_stored(s, check, asked.account, proof, record->decision);
            if (decision.access == rc::Access::denied)
                known.status = rc::DecisionStatus::denied;
            if (decision.access != rc::Access::permit || decision.revision != revision)
                return true;
        }
        if (record->request == request)
            known = {rc::DecisionStatus::repeated, record->decision};
        else
            known.status = rc::DecisionStatus::conflict;
        return true;
    }
    void project(const Paused &source, const ApplicationHoldActiveSet &active) {
        auto state = source.inputs.current_contribution->contribution.state;
        state.conditions.review = core::ContributionReview::accepted;
        const auto blockers = core::assess_contribution_eligibility(state).blockers;
        std::vector<ApplicationHoldVersionLocator> holds;
        for (const auto &hold : active.holds)
            holds.push_back(hold.current_version.locator);
        outcome = rc::rejected_document(asked, source.inputs.current_state.token,
                                        {blockers.begin(), blockers.end()}, std::move(holds));
    }
};

RulePorts::Evaluation RulePorts::evaluation(const rc::Request &request,
                                            const SessionLookupRequest &proof,
                                            rc::Reviewer *reviewer, Deciding *deciding) {
    using enum PreviewStatus;
    const auto &who = request.account;
    if (!reviewer || who.kind != ApplicationPrincipalKind::account ||
        who.installation_ref.empty() || who.installation_ref.size() > 4096 ||
        who.installation_ref != proof.installation_ref || who.principal_ref.empty() ||
        who.principal_ref.size() > 4096 ||
        (request.intent != rc::Intent::accept && request.intent != rc::Intent::reject))
        return {};
    return [this, &request, &proof, &who, reviewer,
            deciding](const SqliteWorkSession &s) -> Preview {
        auto admission = reviewer->check(s, rc::Check::admission, who, proof, nullptr);
        if (admission.access == rc::Access::denied)
            return {denied};
        if (admission.access != rc::Access::permit || admission.revision.empty() ||
            admission.revision.size() > 4096)
            return {unavailable};
        if (deciding && deciding->find(s, proof, *reviewer, admission.revision))
            return {};
        const auto [cid, id] = request.subject;
        const auto source = state_->arrivals.reviewed(s, who.installation_ref, cid, id);
        const auto &head = source.inputs.current_state;
        const auto cut = state_->cut(s, head);
        if (!cut || head.token.empty() ||
            cut->advanced.timer.lifecycle == core::TimerLifecycle::Ready)
            return {unavailable};
        const auto pause = pause_reasons(s, head, cut->paused);
        Details d{request.subject, request.intent, {}, {}, {}};
        eligibility(d, source.inputs.current_contribution->contribution.state);
        const auto holds = SqliteApplicationHoldStore(s).active({cid});
        if (!holds.holds.empty() || extra_.ordinary_version)
            block(d, Reason::ordinary);
        const bool financial =
            !SqliteFinancialRefundStore(s).active({cid}).empty() || extra_.financial;
        const bool repeated = connector_intake::holds::repeated(s, id) || extra_.repeated;
        if (financial)
            block(d, Reason::financial);
        if (repeated)
            block(d, Reason::repeated_payment);
        const bool ended = cut->advanced.timer.lifecycle == core::TimerLifecycle::Finished;
        if (ended)
            block(d, Reason::finished);

        ServerFileRuleActions actions(state_->resolution, state_->clock);
        actions.begin_review(head, *cut);
        const auto trial = state_->host.trial(s, source.arrival, source.capture, actions);
        using Result = rs::FirstTrial::Result;
        if (trial.result == Result::unavailable)
            return {unavailable};
        if (trial.recovery || extra_.recovery || pause.contains(core::PauseReason::RecoveryReview))
            block(d, Reason::recovery);
        if (trial.result == Result::capacity)
            block(d, Reason::capacity);
        if (trial.result == Result::numeric)
            block(d, Reason::numeric);
        const auto groups = state_->milestones.planned();
        bool supported =
            groups && groups->empty() && extra_.proposal == TrialInputs::Proposal::none &&
            trial.result != Result::unsupported && read_stops(d, trial, source.capture);
        auto unit = actions.unit_effects(s);
        if (unit.hold || unit.base_token != head.token)
            return {unavailable};
        if (supported && d.blockers.empty() && trial.result == Result::prepared)
            supported = project_award(d, state_->file, unit);

        for (auto check : {rc::Check::authorize, rc::Check::disclose}) {
            const auto decision = reviewer->check(s, check, who, proof, &d);
            if (decision.access == rc::Access::denied)
                return {denied};
            if (decision.access != rc::Access::permit || decision.revision != admission.revision)
                return {unavailable};
        }
        if (trial.result == Result::needs_resume)
            return {needs_resume};
        if (!supported)
            return {unsupported};
        if (ended && request.intent == rc::Intent::accept)
            return {finished, std::move(d)};
        if (financial || repeated || (request.intent == rc::Intent::accept && !d.blockers.empty()))
            return {held, std::move(d)};
        const auto value = basis(request, admission.revision, source, state_->file, trial, d, holds,
                                 extra_.ordinary_version, pause, unit);
        if (request.previous && *request.previous != value)
            return {stale, std::move(d)};
        if (deciding)
            deciding->project(source, holds);
        return {ready, std::move(d), value};
    };
}

Preview RulePorts::preview_review(const rc::Request &request, const SessionLookupRequest &proof,
                                  rc::Reviewer *reviewer) {
    using enum PreviewStatus;
    Preview answer{unavailable};
    const auto read = evaluation(request, proof, reviewer);
    if (!read || state_->stopped)
        return answer;
    const auto work =
        state_->writer.run_idle_owner_work([&](const SqliteWorkContext &context) -> QVariant {
            const auto session = context.begin();
            try {
                answer = read(session);
            } catch (...) {
                answer = {unavailable};
            }
            session.rollback();
            return {};
        });
    if (work.transaction != TransactionOutcome::rolled_back ||
        work.error != WorkError::not_committed)
        return {unavailable};
    return answer;
}

rc::DecisionReply RulePorts::decide_review(const rc::DecisionRequest &request,
                                           const SessionLookupRequest &proof,
                                           rc::Reviewer *reviewer) {
    using enum rc::DecisionStatus;
    using Step = TrialInputs::Step;
    rc::DecisionReply reply{unavailable};
    Deciding deciding{request};
    try {
        deciding.request = rc::request_document(request);
    } catch (...) {
        return reply; // Malformed, oversize or not a Reject.
    }
    const rc::Request consent{request.account, request.subject, request.intent, request.basis};
    const auto read = evaluation(consent, proof, reviewer, &deciding);
    if (!read || state_->stopped)
        return reply;
    // Synthetic interruptions only. Each one fires once.
    auto reached = [&](Step step) {
        if (extra_.interrupt == step) {
            extra_.interrupt = Step::none;
            throw review_detail::Invalid{};
        }
    };
    auto change = [&](const SqliteWorkSession &s, Step step, const QString &sql,
                      const QList<QVariant> &args) {
        review_detail::one_change(s, {sql + " RETURNING 1", args});
        reached(step);
    };
    rc::StoredDecision first{request.subject,      request.intent, request.account.principal_ref,
                             request.decision_ref, request.reason, {}};
    bool consented = false;
    const auto work = state_->writer.run_idle_owner_work([&](const auto &context) -> QVariant {
        const auto session = context.begin();
        try {
            auto view = read(session);
            using enum PreviewStatus;
            consented = view.status == ready;
            if (view.status == inert)
                reply = deciding.known;
            else if (!consented)
                reply = {refusal(view.status), {}, std::move(view.details)};
        } catch (...) {
            consented = false;
            reply = {unavailable};
        }
        if (!consented) {
            session.rollback();
            return {};
        }
        // No handler from here on. Every failure leaves this work, the writer rolls back all of
        // it, and only the writer's own report below decides the answer.
        reached(Step::consent);
        const auto cid = review_detail::id(request.subject.cid.value),
                   receipt = review_detail::id(request.subject.receipt.value);
        const auto key = rc::record_args(request);
        change(session, Step::patch,
               "UPDATE main.subathon_contributions SET review=? WHERE contribution_id=? AND "
               "original_receipt_id=? AND review=? AND application=0",
               {int(core::ContributionReview::rejected), cid, receipt,
                int(core::ContributionReview::pending)});
        change(session, Step::work, "INSERT INTO main.subathon_review_work VALUES(?,?,?,?,1,1)",
               key + QList<QVariant>{deciding.request});
        change(session, Step::entry,
               "INSERT INTO main.subathon_review_entries VALUES(?,?,?,1,2,?,?,2,?,NULL,NULL)",
               key + QList<QVariant>{cid, receipt, deciding.outcome});
        change(session, Step::cursor,
               QString("UPDATE main.subathon_review_work SET next_ordinal=2 WHERE ") +
                   review_detail::key_where + " AND next_ordinal=1",
               key);
        session.commit();
        reached(Step::commit);
        return {};
    });
    if (work.transaction == TransactionOutcome::outcome_unknown)
        reply = {uncertain};
    else if (work.transaction == TransactionOutcome::committed && work.error != WorkError::none)
        reply = {committed_unavailable};
    else if (work.transaction == TransactionOutcome::committed)
        reply = {rejected, std::move(first)};
    else if (consented)
        reply = {write_failed};
    else if (work.error != WorkError::not_committed)
        reply = {unavailable};
    state_->stopped = reply.status == uncertain || reply.status == committed_unavailable;
    reply.transaction = work.transaction;
    reply.error = work.error;
    return reply;
}

// #1611. Inert until the implementation.
RulePorts::Attempted RulePorts::attempt_review(const rc::DecisionRequest &,
                                               const SessionLookupRequest &, rc::Reviewer *) {
    return {};
}
rc::ResumeReply RulePorts::review_attempt(const ApplicationPrincipalBinding &, rc::Selector,
                                          const SessionLookupRequest &, rc::Reviewer *) {
    return {};
}
rc::ResumeReply RulePorts::resume_review(const rc::ResumeRequest &, const SessionLookupRequest &,
                                         rc::Reviewer *) {
    return {};
}
} // namespace subathon::server::program
