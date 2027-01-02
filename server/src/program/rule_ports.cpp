// SPDX-License-Identifier: GPL-3.0-or-later
#include "clock_head_move_p.hpp"
#include "intake.hpp"
#include "keyed_recovery_store.hpp"
#include "milestone_read.hpp"
#include "reviewed_credit_p.hpp"
#include "rule_chain_codec.hpp"
#include "rule_chain_store.hpp"
#include "sqlite_connector_intake_holds.hpp"
#include <QCryptographicHash>
#include <QDate>
#include <QTimer>
#include <subathon/server/arrival_rule_configuration.hpp>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/rule_action_authority.hpp>
#include <subathon/server/sqlite_application_holds.hpp>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_financial_refunds.hpp>
#include <subathon/server/sqlite_rate_overrides.hpp>
#include <subathon/server/sqlite_receipts.hpp>
#include <subathon/server/streamelements_intake_profile.hpp>
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::program {
namespace rs = chain_state;
rule_intake::Arrivals make_rule_arrivals(Program &program, std::string installation,
                                         std::string author) {
    const auto current = [&program, author = std::move(author)]() -> rs::RootCapture {
        const auto *live = program.live_rules();
        const auto &rules = (live ? live->file : *program.configuration()).rules;
        return {rules, std::vector<std::string>(rules.data().rules.size(), author)};
    };
    return {std::move(installation), current, 1};
}
struct RulePorts::State : QObject {
    Program &program;
    SqliteWriter &writer;
    ServerFileResolution resolution;
    const ServerFileConfiguration &file;
    rule_intake::Arrivals arrivals;
    PermissionGraphRuleAuthority authority;
    detail::LiveRuleCreditClock clock;
    ServerFileRuleActions actions;
    ProgramMilestones milestones;
    rs::RuleChainHost host;
    // A decision, attempt or Resume ended uncertain or abnormally after a COMMIT, or this attempt
    // stayed open. Only a restart clears it.
    bool stopped{};
    std::function<void()> credit_resumed{};

    State(Program &p, std::string installation, std::string author, ProgramMilestones m,
          rs::ChainStoreLimits limits)
        : program(p), writer(Intake::writer(p)), resolution(*p.configuration()),
          file(std::get<ServerFileConfiguration>(resolution)),
          arrivals(make_rule_arrivals(p, installation, std::move(author))),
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

    // The writer's report of a work whose outcome is unknown, or that ended abnormally after its
    // COMMIT. Both stop. Empty for a known rollback and for a normal COMMIT.
    template <class Status> std::optional<Status> broken(const SqliteWorkResult &work) {
        const bool committed = work.transaction == TransactionOutcome::committed;
        if (work.transaction != TransactionOutcome::outcome_unknown &&
            !(committed && work.error != WorkError::none))
            return {};
        stopped = true;
        return committed ? Status::committed_unavailable : Status::uncertain;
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
        if (cut && !cut->paused)
            state_->host.release_paused();
        done(cut ? state_->host.step() : rs::Turn{rs::TurnOutcome::stopped, {}, {}});
    });
}
bool RulePorts::has_paused() const { return state_->host.has_paused(); }
std::variant<Inert, RuleReview> RulePorts::review(std::optional<rs::chain::ChainKey> key) const {
    auto &host = state_->host;
    return RuleReview{host.review(), host.audits(), host.notices(),
                      key ? host.rows(*key) : std::nullopt};
}
RuleReview RulePorts::held() const { return {state_->host.review(), {}, {}, {}}; }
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

// The choices that the Accept of this original needs (#1847). A tip without a usable rate at its
// receipt needs one for a rate: `rate` stands for the recorded one (#1576) and for one entered by
// hand (#1967).
rc::Settle needed(const Paused &source) {
    using Why = rule_intake::Arrivals::TipReason;
    if (source.reasons.empty())
        return {};
    const auto has = [&](Why why) {
        return std::ranges::find(source.reasons, why) != source.reasons.end();
    };
    const auto &state = source.inputs.current_contribution->contribution.state;
    const auto &gate = state.conditions.settlement_admission;
    return {has(Why::paused),
            state.payment_evidence == core::PaymentEvidence::confirmed &&
                state.conditions.settlement == core::SettlementGate::unresolved &&
                gate.policy == core::SettlementPolicy::require_settlement_review &&
                !gate.policy_ref.empty() && !gate.review_decision &&
                gate.reason == core::UnresolvedSettlementReason::refund_coverage_unverified,
            has(Why::missing_rate) || has(Why::valuation_unresolved)};
}

// Whether these are exactly the choices that it needs, with either kind of rate.
bool fitting(rc::Settle asked, const rc::Settle &choices) {
    if (std::exchange(asked.manual, {}))
        asked.rate = true;
    return asked == choices;
}

// #1576: the sources of a pair for display, each kind, provider and day once. A shortest path over
// the active constraints in either direction, from the tip to the file currency. The stored order
// of the constraints breaks ties.
std::vector<rc::RateSource> sources(const core::EffectiveRateSnapshotData &rates,
                                    const std::string &from, const std::string &to) {
    struct Edge {
        const std::string *ends[2];
        rc::RateSource source;
    };
    std::vector<Edge> edges;
    for (const auto &constraint : rates.constraints) {
        if (const auto *manual = std::get_if<core::ManualRateConstraint>(&constraint)) {
            const auto at = std::ranges::find(rates.overrides, manual->override_ref,
                                              &core::ManualRateOverrideData::override_ref);
            review_detail::require(at != rates.overrides.end());
            using enum rc::RateSource::Kind;
            edges.push_back(
                {{&at->from_currency, &at->to_currency},
                 {at->kind == core::RateOverrideKind::pinned ? pinned : temporary, {}, {}}});
            continue;
        }
        const auto &fetched = std::get<core::FetchedRateConstraint>(constraint);
        const auto at =
            std::ranges::find(rates.sources, fetched.observation_ref, [](const auto &source) {
                return source.data().context.observation_ref;
            });
        review_detail::require(at != rates.sources.end() && fetched.quote_ordinal);
        const auto &quote = at->data().quotes.at(fetched.quote_ordinal - 1);
        const auto &context = at->data().context;
        // Only a whole date of the source. A time of the fetch or of the publication is none.
        const auto day = context.source_rate_time.original_text.value_or("");
        const auto text = QString::fromStdString(day);
        const bool known =
            QDate::fromString(text, u"yyyy-MM-dd").toString(u"yyyy-MM-dd") == text && !day.empty();
        edges.push_back(
            {{&quote.from_currency, &quote.to_currency},
             {rc::RateSource::Kind::fetched, context.provider_ref, known ? day : std::string()}});
    }
    // The steps from every currency to the file currency, breadth first.
    std::map<std::string, std::size_t> steps{{to, 0}};
    std::vector<std::string> open{to};
    for (std::size_t i = 0; i < open.size(); ++i)
        for (const auto &edge : edges)
            for (const int side : {0, 1})
                if (*edge.ends[side] == open[i] &&
                    steps.emplace(*edge.ends[1 - side], steps.at(open[i]) + 1).second)
                    open.push_back(*edge.ends[1 - side]);
    std::vector<rc::RateSource> out;
    for (auto at = from; at != to;) {
        const auto left = steps.at(at);
        std::string next;
        for (const auto &edge : edges) {
            const int side = *edge.ends[1] == at;
            if (*edge.ends[side] != at || steps.at(*edge.ends[1 - side]) + 1 != left)
                continue;
            next = *edge.ends[1 - side];
            if (std::ranges::find(out, edge.source) == out.end())
                out.push_back(edge.source);
            break;
        }
        at = next;
    }
    review_detail::require(!out.empty() && out.size() <= 18);
    return out;
}
// The exact product of this money and this reduced rate, still without the origin of the rate.
rc::Conversion conversion(const core::ReceiptMoney &money, const std::string &currency,
                          const std::string &numerator, const std::string &denominator) {
    const auto exact = core::parse_decimal(money.original_decimal).value() *
                       core::Exact(boost::multiprecision::cpp_int(numerator),
                                   boost::multiprecision::cpp_int(denominator));
    return {currency,
            {numerator, denominator},
            {boost::multiprecision::numerator(exact).str(),
             boost::multiprecision::denominator(exact).str()}};
}
rc::Conversion conversion(const core::ExactRetainedValuationData &value) {
    auto shown = conversion(value.original_money, value.comparison_currency,
                            value.effective_numerator, value.effective_denominator);
    const auto &rates = std::get<core::SnapshotValuationBasis>(value.basis).snapshot.data();
    shown.sources = sources(rates, value.original_money.currency, value.comparison_currency);
    return shown;
}
// The money of a tip that waits for a rate. Its receipt gave it no value.
const core::ReceiptMoney &waiting(const Paused &source, const std::string &currency) {
    const auto &first = source.inputs.selected_plan.captured;
    const auto &held = source.inputs.current_contribution->contribution.state.conditions.valuation;
    review_detail::require(first.valuation == core::PlanValuation{} && held.monetary &&
                           held.original_money && held.original_money->currency != currency &&
                           !held.resolution_ref);
    return *held.original_money;
}
// #1576: values a tip that waits for a rate with the verified rates in force, read once. Empty if
// they are damaged or unreadable. Anything but a value leaves the tip blocked.
std::optional<RecordedValue> recorded(const SqliteWorkSession &s, const Paused &source,
                                      const std::string &currency) {
    const auto &money = waiting(source, currency);
    const auto head = SqliteRateOverrideUnit(s).head();
    const auto *rates = std::get_if<core::EffectiveRateSnapshot>(&head);
    if (!rates)
        return {};
    return value_at(*rates, money, currency);
}
// #1967: what a rate entered by hand says about this tip: its own amount in the file currency and
// nothing else. No table is read. The inverse gives the exact reciprocal.
core::RuleExplicitValuation entered_value(const Paused &source, const rc::Entered &entered,
                                          const std::string &currency) {
    const auto &money = waiting(source, currency);
    const auto rate = core::parse_positive_rate(entered.decimal).value();
    auto numerator = boost::multiprecision::numerator(rate).str(),
         denominator = boost::multiprecision::denominator(rate).str();
    if (entered.inverse)
        std::swap(numerator, denominator);
    return {rule_intake::manual(source.arrival.receipt),
            source.arrival.root_ref,
            {core::RuleMoneyField::source_amount, money},
            currency,
            std::move(numerator),
            std::move(denominator)};
}
// The two currencies in the direction in which the owner entered the rate.
std::pair<std::string, std::string> direction(const rc::Entered &entered,
                                              const core::RuleExplicitValuation &value) {
    std::pair out{value.original.value.currency, value.comparison_currency};
    if (entered.inverse)
        std::swap(out.first, out.second);
    return out;
}
// The same for the plan of this decision, with the evidence of the owner. Empty if that evidence
// is over a bound of what is stored.
std::optional<core::PlanValuation> evidenced(const core::RuleExplicitValuation &value,
                                             const rc::Entered &entered,
                                             const rc::DecisionRequest &asked) {
    const auto [from, to] = direction(entered, value);
    try {
        return core::PlanValuation{
            core::PlanValuationState::resolved,
            {},
            core::make_exact_retained_valuation(
                {value.resolution_ref, value.original.value, value.comparison_currency,
                 value.numerator, value.denominator,
                 core::ManualValuationBasis{from,
                                            to,
                                            entered.decimal,
                                            asked.decision_ref,
                                            asked.account.principal_ref,
                                            asked.reason,
                                            {}}})};
    } catch (const core::ExactValuationFailure &failure) {
        if (failure.code() == core::ExactValuationError::allocation_failure)
            throw;
        return {};
    }
}

// Only the ordinary review changes in this projection, and the settlement if its completion is
// accepted.
void eligibility(Details &d, core::ContributionState state, bool completion) {
    state.conditions.review = core::ContributionReview::accepted;
    if (completion)
        state.conditions.settlement_admission.review_decision = {
            core::SettlementReviewChoice::accept_labelled_completion, {}, {}};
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

// `observed` gets the observation that stored them.
core::PauseReasons pause_reasons(const SqliteWorkSession &s, const ApplicationStateSnapshot &head,
                                 bool paused, std::string *observed = nullptr) {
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
    if (observed)
        *observed = slot->observation;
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

// `goals` is read from the store if it is empty. `next` gets it with the milestones of this award,
// but what is derived from the score stays so. False for an award that cannot be calculated, and
// nothing for a stored history that is damaged or contradicts the state before.
std::optional<bool> project_award(const SqliteWorkSession &s, Details &d,
                                  const ServerFileConfiguration &file, rs::UnitEffects &unit,
                                  std::optional<milestone::Source> &goals,
                                  milestone::Source &next) {
    if (!goals)
        goals = milestone::stored(s, file);
    const auto before = milestone::progression(file, unit.advanced_before, *goals);
    if (!before && !std::holds_alternative<milestone::Derive>(*goals))
        return {};
    const auto after = milestone::progression(file, unit.after, *goals, true);
    if (!before || !after || before->completed_prefix.size() > after->completed_prefix.size())
        return false;
    next = *goals;
    if (std::holds_alternative<std::vector<core::MilestoneCompletion>>(next))
        next = after->completed_prefix;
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
// the clock envelope, elapsed segments, head token or absolute Main balance, nor
// what time alone moves (#2123): Main or Grace, the added time and the cap loss.
// The reasons of a tip follow from the bound state, holds and arrival facts, and the rates of its
// receipt are in the valuation of the plan. The bound state and arrival facts also fix the choices
// of an Accept, and every other list is refused before this comparison. An Accept at the recorded
// rate (#1576) appends its whole exact value and what the owner sees of it. One at a rate entered
// by hand (#1967) appends that rate and its exact conversion, without the operation and the reason,
// which a preview does not have. No other request changes.
rc::Basis basis(const rc::Request &request, const std::string &revision, const Paused &source,
                const ServerFileConfiguration &file, const rs::FirstTrial &trial, const Details &d,
                const ApplicationHoldActiveSet &holds, const std::optional<std::string> &ordinary,
                const core::PauseReasons &pause, const rs::UnitEffects &unit,
                const core::PlanValuation *value,
                const std::optional<core::RuleExplicitValuation> &by_hand,
                const std::optional<rc::Conversion> &shown) {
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
    w.u8(unsigned(unit.advanced_before.timer.lifecycle));
    w.u8(unsigned(unit.after.timer.lifecycle));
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
                using enum ApplicationComponentKind;
                w.u8(unsigned(c.kind));
                w.i64(c.kind == main_delta || c.kind == cap_limited_time ? std::int64_t{0}
                                                                         : c.units);
                w.opt(c.target_ref, [&](const auto &target) { w.b(target); });
            });
        });
        w.vec(award.crossings, [&](const auto &c) {
            w.b(c.milestone_ref);
            w.i64(c.target_micro_points);
        });
    });
    auto fractions = [&] {
        for (const auto *fraction : {&shown->rate, &shown->value}) {
            w.b(fraction->numerator);
            w.b(fraction->denominator);
        }
    };
    if (by_hand) {
        const auto [from, to] = direction(*shown->manual, *by_hand);
        w.raw("SRM1");
        w.b(by_hand->resolution_ref);
        w.b(from);
        w.b(to);
        w.b(shown->manual->decimal);
        w.b(by_hand->comparison_currency);
        fractions();
    }
    if (value) {
        w.raw("SRV1");
        w.b(review_detail::exact_document(*value->exact));
        w.b(shown->currency);
        fractions();
        w.vec(shown->sources, [&](const auto &from) {
            w.u8(unsigned(from.kind));
            w.b(from.provider_ref);
            w.b(from.day);
        });
    }
    const auto digest = QCryptographicHash::hash(w.data, QCryptographicHash::Sha256);
    rc::Basis answer{};
    review_detail::require(std::size_t(digest.size()) == answer.size());
    std::copy(digest.begin(), digest.end(), answer.begin());
    return answer;
}
// Only an Accept reads as finished. inert and ready are no refusals.
rc::DecisionStatus refusal(PreviewStatus status) {
    using enum rc::DecisionStatus;
    switch (status) {
    case PreviewStatus::stale:
        return stale;
    case PreviewStatus::held:
        return held;
    case PreviewStatus::finished:
        return finished;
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
bool addressed(const ApplicationPrincipalBinding &who, const SessionLookupRequest &proof) {
    return who.kind == ApplicationPrincipalKind::account && !who.installation_ref.empty() &&
           who.installation_ref.size() <= 4096 && who.installation_ref == proof.installation_ref &&
           !who.principal_ref.empty() && who.principal_ref.size() <= 4096;
}
// Ends a read. A store that met bad data has already rolled back, and a second rollback would
// replace its normal report. An unknown rollback still reaches the writer's report.
void settle(const SqliteWorkSession &s) { (void)s.cleanup(); }
std::string unit_ref(std::uint32_t number) { return "U" + std::to_string(number); }

// The INSERT just before stored its row. Nothing skipped it.
void one_row(const SqliteWorkSession &s) {
    review_detail::require(s.execute({"SELECT changes()", {}}) == SqlRows{{1}});
}
std::uint32_t close_first(const SqliteWorkSession &s, const rs::chain::ChainKey &key,
                          const std::string &unit, rs::ClosureKind kind,
                          const std::optional<std::string> &decision = {}) {
    rs::store::insert_closure(s, key, unit, int(kind), decision);
    one_row(s);
    return rs::store::closure_count(s, key);
}
} // namespace

struct RulePorts::Deciding {
    const rc::DecisionRequest &asked;
    QByteArray request{};
    rc::DecisionReply known{}; // Of a used key, inert for a free one.
    QByteArray outcome{};      // Of the Ready projection, written before any row changes.
    // Of an Accept: the arrival and the number of its attempt when Ready, and for the second
    // check the attempt that this call committed, with the unit, the actions and the effects that
    // this check prepared.
    std::optional<rs::Arrival> arrival{};
    std::uint32_t attempt{}, own{};
    bool rivals{}; // For a free key, whether another key has decided the pair.
    std::shared_ptr<rs::FirstCredit> credit{};
    std::shared_ptr<ServerFileRuleActions> actions{};
    std::vector<ApplicationEffect> effects{};
    // The review that the check has verified: open for Twitch and for a tip that was paused, not
    // required for a tip that only another reason holds (#1847).
    core::ContributionReview prior{core::ContributionReview::pending};
    std::string policy{}; // The settlement policy that the check has verified.
    // Of an Accept with a rate choice (#1576, #1967): the plan revision that it stores, and whether
    // the tip was held for a missing rate or for one that could not be used.
    std::optional<core::CapturedPlanRevision> child{};
    bool missing{};

    // Reauthorize a stored decision under its own facts. The rule host replays the chain of an
    // Applied first. Without the permission `known` has the refusal.
    bool visible(const SqliteWorkSession &s, const rs::RuleChainHost &host,
                 const SessionLookupRequest &proof, rc::Reviewer &reviewer,
                 const std::string &revision, const rc::StoredDecision &first) {
        review_detail::require(first.intent == rc::Intent::reject ||
                               host.stored_answer(s, {asked.account.installation_ref,
                                                      rule_intake::root(first.subject.receipt)}) ==
                                   rs::ChainRefusal::none);
        known.status = rc::DecisionStatus::unavailable;
        for (auto check : {rc::Check::authorize, rc::Check::disclose}) {
            const auto decision = reviewer.check_stored(s, check, asked.account, proof, first);
            if (decision.access == rc::Access::denied)
                known.status = rc::DecisionStatus::denied;
            if (decision.access != rc::Access::permit || decision.revision != revision)
                return false;
        }
        return true;
    }
    // A used key: compare the request and its choices with the stored ones.
    bool find(const SqliteWorkSession &s, const rs::RuleChainHost &host,
              const SessionLookupRequest &proof, rc::Reviewer &reviewer,
              const std::string &revision) {
        const auto record = rc::find_record(s, asked);
        if (!record)
            return rivals && taken(s, host, proof, reviewer, revision);
        if (!visible(s, host, proof, reviewer, revision, record->decision))
            return true;
        if (record->request == request && record->settle == asked.settle)
            known = {rc::DecisionStatus::repeated, record->decision};
        else
            known.status = rc::DecisionStatus::conflict;
        return true;
    }
    // A free key: the final decision of exactly this pair under another key. Any doubt about its
    // record stays unavailable.
    bool taken(const SqliteWorkSession &s, const rs::RuleChainHost &host,
               const SessionLookupRequest &proof, rc::Reviewer &reviewer,
               const std::string &revision) {
        const auto rows = s.execute(
            {"SELECT CASE WHEN length(work_ref)<=242 THEN work_ref END "
             "FROM main.subathon_review_entries WHERE contribution_id=? AND receipt_id=? AND "
             "installation_ref=? AND work_scope=? AND decision_kind IS NOT NULL LIMIT 2",
             {review_detail::id(asked.subject.cid.value),
              review_detail::id(asked.subject.receipt.value),
              review_detail::bytes(asked.account.installation_ref),
              review_detail::bytes(rc::record_key(asked).operation_scope)}});
        if (rows.empty())
            return false;
        known.status = rc::DecisionStatus::unavailable;
        const std::string_view prefix = "reviewed-credit:";
        const auto key = rows[0][0].toByteArray().toStdString();
        review_detail::require(rows.size() == 1 && key.starts_with(prefix));
        auto other = asked;
        other.work_ref = key.substr(prefix.size());
        const auto winner = rc::find_record(s, other);
        review_detail::require(winner && winner->decision.subject.cid == asked.subject.cid &&
                               winner->decision.subject.receipt == asked.subject.receipt);
        if (visible(s, host, proof, reviewer, revision, winner->decision))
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

    // The writes of a decision, each of exactly one row. `after` runs directly after each.
    template <class After> void patch(const SqliteWorkSession &s, After after) const {
        const bool accept = asked.intent == rc::Intent::accept;
        const auto cid = review_detail::id(asked.subject.cid.value),
                   receipt = review_detail::id(asked.subject.receipt.value);
        if (child) {
            review_detail::require(SqliteApplicationPlanStore(s).append(
                                       rule_intake::plan(asked.subject.receipt), 1, *child) ==
                                   SqlitePlanAppendDisposition::appended);
            const auto &value = child->captured.contribution_state.conditions.valuation;
            review_detail::one_change(
                s, {"UPDATE main.subathon_contributions SET review=2,missing_rate=0,"
                    "resolution_ref=? WHERE contribution_id=? AND original_receipt_id=? AND "
                    "review=? AND application=0 AND missing_rate=? AND resolution_ref IS NULL "
                    "RETURNING 1",
                    {review_detail::bytes(*value.resolution_ref), cid, receipt, int(prior),
                     int(missing)}});
        } else {
            review_detail::one_change(
                s, {"UPDATE main.subathon_contributions SET review=? WHERE contribution_id=? AND "
                    "original_receipt_id=? AND review=? AND application=0 RETURNING 1",
                    {int(accept ? core::ContributionReview::accepted
                                : core::ContributionReview::rejected),
                     cid, receipt, int(prior)}});
        }
        if (asked.settle.completion)
            review_detail::one_change(
                s, {"UPDATE main.subathon_contribution_settlements SET decision_choice=1,"
                    "decision_ref=?,decision_actor_ref=? WHERE contribution_id=? AND policy=0 "
                    "AND policy_ref=? AND reason=1 AND decision_choice IS NULL AND decision_ref "
                    "IS NULL AND decision_actor_ref IS NULL RETURNING 1",
                    {review_detail::bytes(asked.decision_ref),
                     review_detail::bytes(asked.account.principal_ref),
                     review_detail::id(asked.subject.cid.value), review_detail::bytes(policy)}});
        after(TrialInputs::Step::patch);
    }
    // Work, entry and cursor. Status and kind are 1/1 with the link of an Accept, else 2/2.
    template <class After> void record(const SqliteWorkSession &s, After after) const {
        using enum TrialInputs::Step;
        const auto key = rc::record_args(asked);
        review_detail::one_change(
            s, {"INSERT INTO main.subathon_review_work VALUES(?,?,?,?,1,1) RETURNING 1",
                key + QList<QVariant>{request}});
        after(work);
        const bool accept = asked.intent == rc::Intent::accept;
        const QVariant absent(QMetaType::fromType<QByteArray>());
        QList<QVariant> link{absent, absent};
        if (accept) {
            const auto operation = rc::credit_key(asked, unit_ref(own));
            link = {review_detail::bytes(operation.operation_scope),
                    review_detail::bytes(operation.operation_ref)};
        }
        const int code = accept ? 1 : 2;
        review_detail::one_change(
            s, {"INSERT INTO main.subathon_review_entries VALUES(?,?,?,1,?,?,?,?,?,?,?) "
                "RETURNING 1",
                key +
                    QList<QVariant>{code, review_detail::id(asked.subject.cid.value),
                                    review_detail::id(asked.subject.receipt.value), code, outcome} +
                    link});
        after(entry);
        review_detail::one_change(
            s, {QString("UPDATE main.subathon_review_work SET next_ordinal=2 WHERE ") +
                    review_detail::key_where + " AND next_ordinal=1 RETURNING 1",
                key});
        after(cursor);
    }
};

// The state that one evaluation starts from: one cut of the stored head and its pause reasons, and
// after a ready Accept of the same read what that would leave (#1677). Never stored.
struct RulePorts::Projected {
    std::string token{}; // of the stored head
    std::optional<RuleCreditCut> cut{};
    core::PauseReasons pause{};
    std::optional<milestone::Source> goals{}; // once an award needs them
};

RulePorts::Evaluation RulePorts::evaluation(const rc::Request &request,
                                            const SessionLookupRequest &proof,
                                            rc::Reviewer *reviewer, Deciding *deciding,
                                            Projected *projected) {
    using enum PreviewStatus;
    const auto &who = request.account;
    if (!reviewer || !addressed(who, proof) ||
        (request.intent != rc::Intent::accept &&
         (request.intent != rc::Intent::reject || request.settle != rc::Settle{})) ||
        (request.settle.rate && request.settle.manual))
        return {};
    return [this, &request, &proof, &who, reviewer, deciding,
            projected](const SqliteWorkSession &s) -> Preview {
        auto admission = reviewer->check(s, rc::Check::admission, who, proof, nullptr);
        if (admission.access == rc::Access::denied)
            return {denied};
        if (admission.access != rc::Access::permit || admission.revision.empty() ||
            admission.revision.size() > 4096)
            return {unavailable};
        if (deciding && deciding->find(s, state_->host, proof, *reviewer, admission.revision))
            return {};
        const auto [cid, id] = request.subject;
        const auto source = state_->arrivals.reviewed(s, who.installation_ref, cid, id);
        auto state = source.inputs.current_contribution->contribution.state;
        if (deciding) {
            deciding->prior = state.conditions.review;
            deciding->policy = state.conditions.settlement_admission.policy_ref;
            deciding->missing = state.conditions.valuation.missing_rate;
        }
        const auto choices = needed(source);
        const bool fits = request.intent == rc::Intent::reject || fitting(request.settle, choices);
        const auto &head = source.inputs.current_state;
        Projected stored;
        auto &from = projected ? *projected : stored;
        auto &cut = from.cut;
        if (!cut) {
            cut = state_->cut(s, head);
            if (!cut || head.token.empty() ||
                cut->advanced.timer.lifecycle == core::TimerLifecycle::Ready)
                return {unavailable};
            from.pause = pause_reasons(s, head, cut->paused);
            from.token = head.token;
        } else if (head.token != from.token) {
            return {unavailable};
        }
        const auto &pause = from.pause;
        auto arrival = source.arrival;
        std::optional<core::PlanValuation> rate;
        std::optional<core::RuleExplicitValuation> by_hand; // #1967. A decision also has `rate`.
        const auto &manual = request.settle.manual;
        // An attempt that was cut off is closed first. It asks for no rate.
        const auto attempts = (request.settle.rate || manual) && choices.rate
                                  ? state_->host.first_attempts(s, source.arrival)
                                  : std::nullopt;
        const bool quoted = attempts && (!attempts->open || (deciding && deciding->own));
        if (quoted && manual) {
            by_hand = entered_value(source, *manual, state_->file.currency);
            if (deciding)
                rate = evidenced(*by_hand, *manual, deciding->asked);
            // Without room for its evidence the tip stays blocked, already in the preview.
            if (who.principal_ref.size() > 256 || (deciding && !rate))
                by_hand.reset();
            else
                review_detail::require(
                    rule_intake::resolve(state, by_hand->original.value, by_hand->resolution_ref));
        } else if (quoted) {
            auto found = recorded(s, source, state_->file.currency);
            if (!found)
                return {unavailable};
            if (found->state == RecordedValue::State::valued) {
                rate = std::move(found->valuation);
                review_detail::require(rule_intake::resolve(state, *rate));
                arrival.arrival_rates =
                    std::get<core::SnapshotValuationBasis>(rate->exact->data().basis).snapshot;
            }
        }
        Details d{request.subject, request.intent, {}, {}, {}};
        eligibility(d, state, request.settle.completion && choices.completion);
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

        const auto actions =
            std::make_shared<ServerFileRuleActions>(state_->resolution, state_->clock);
        actions->begin_review(head, *cut);
        const auto trial =
            state_->host.trial(s, arrival, source.capture, *actions, deciding ? deciding->own : 0,
                               by_hand ? &*by_hand : nullptr);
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
        auto unit = actions->unit_effects(s);
        if (unit.hold || unit.base_token != head.token)
            return {unavailable};
        milestone::Source reached;
        if (supported && fits && d.blockers.empty() && trial.result == Result::prepared) {
            const auto awarded = project_award(s, d, state_->file, unit, from.goals, reached);
            if (!awarded)
                return {unavailable};
            supported = *awarded;
        }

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
        if (!fits)
            return {unsupported};
        std::optional<rc::Conversion> shown;
        if (by_hand) {
            shown = conversion(by_hand->original.value, by_hand->comparison_currency,
                               by_hand->numerator, by_hand->denominator);
            shown->manual = manual;
        } else if (rate) {
            shown = conversion(rate->exact->data());
        }
        const auto value = basis(request, admission.revision, source, state_->file, trial, d, holds,
                                 extra_.ordinary_version, pause, unit,
                                 rate && !by_hand ? &*rate : nullptr, by_hand, shown);
        if (request.previous && *request.previous != value)
            return {stale, std::move(d)};
        if (deciding && request.intent == rc::Intent::reject)
            deciding->project(source, holds);
        else if (deciding) {
            deciding->arrival = source.arrival;
            deciding->attempt = trial.attempt;
            const auto &asked = deciding->asked;
            if (rate) {
                deciding->child =
                    rule_intake::valued(source.inputs.selected_plan, *rate,
                                        {core::OverrideAuthority::authorized, who.principal_ref,
                                         asked.reason, asked.decision_ref});
                review_detail::require(deciding->child.has_value());
            }
            deciding->outcome =
                rc::applied_document(asked, head.token, unit_ref(trial.attempt), rate.has_value());
            deciding->credit = trial.credit;
            deciding->actions = actions;
            deciding->effects = d.award->actuals;
        } else if (projected && request.intent == rc::Intent::accept) {
            cut->advanced = std::move(unit.after);
            from.goals = std::move(reached);
        }
        return {ready, std::move(d), value, std::move(shown)};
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

std::vector<Preview> RulePorts::preview_reviews(const SqliteWorkSession &s,
                                                std::span<const rc::Request> requests,
                                                const SessionLookupRequest &proof,
                                                rc::Reviewer *reviewer) {
    using enum PreviewStatus;
    Projected projected;
    std::vector<Preview> out;
    for (const auto &request : requests) {
        const auto read = evaluation(request, proof, reviewer, nullptr, &projected);
        review_detail::require(read && !state_->stopped);
        const auto status = out.emplace_back(read(s)).status;
        review_detail::require(status != inert && status != denied && status != unavailable);
    }
    return out;
}

rc::DecisionReply RulePorts::decide_review(const rc::DecisionRequest &request,
                                           const SessionLookupRequest &proof,
                                           rc::Reviewer *reviewer, bool *credited) {
    using enum rc::DecisionStatus;
    using Step = TrialInputs::Step;
    rc::DecisionReply reply{unavailable};
    if (request.intent == rc::Intent::accept) {
        auto a = attempt_review(request, proof, reviewer, &reply.stored, credited != nullptr);
        if (credited)
            *credited = a.work.transaction == TransactionOutcome::committed;
        reply.status = a.status;
        if (a.status != applied && a.status != repeated)
            reply.stored.reset();
        reply.details = std::move(a.details);
        const Attempted::Stage normal{TransactionOutcome::committed, WorkError::none};
        const auto &decided = a.attempt != normal                                      ? a.attempt
                              : a.closure == Attempted::Stage{} || a.closure == normal ? a.work
                                                                                       : a.closure;
        reply.transaction = decided.transaction;
        reply.error = decided.error;
        return reply;
    }
    if (!rc::complete(request))
        return reply;
    Deciding deciding{request};
    try {
        deciding.request = rc::request_document(request);
    } catch (...) {
        return reply; // Malformed or oversize.
    }
    deciding.rivals = credited != nullptr;
    const rc::Request consent{request.account, request.subject, request.intent, request.basis,
                              request.settle};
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
            settle(session);
            return {};
        }
        // No handler from here on. Every failure leaves this work, the writer rolls back all of
        // it, and only the writer's own report below decides the answer.
        reached(Step::consent);
        deciding.patch(session, reached);
        deciding.record(session, reached);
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

void RulePorts::reached(TrialInputs::Step step, const SqliteWorkSession *session) const {
    if (extra_.at)
        extra_.at(step, session);
}

// One turn with up to three transactions. Each one is judged by the writer's report alone.
RulePorts::Attempted RulePorts::attempt_review(const rc::DecisionRequest &request,
                                               const SessionLookupRequest &proof,
                                               rc::Reviewer *reviewer,
                                               std::optional<rc::StoredDecision> *decision,
                                               bool rivals) {
    using enum rc::DecisionStatus;
    using Step = TrialInputs::Step;
    Attempted out{unavailable};
    if (request.intent != rc::Intent::accept || !rc::complete(request))
        return out;
    Deciding deciding{request};
    try {
        deciding.request = rc::request_document(request);
    } catch (...) {
        return out; // Oversize as a whole.
    }
    deciding.rivals = rivals;
    rc::Request consent{request.account, request.subject, request.intent, request.basis,
                        request.settle};
    const auto read = evaluation(consent, proof, reviewer, &deciding);
    if (!read || state_->stopped)
        return out;

    bool matched = false;
    const auto check = [&](const SqliteWorkSession &s) {
        matched = false;
        out.details.reset();
        try {
            auto view = read(s);
            matched = view.status == PreviewStatus::ready;
            if (view.status == PreviewStatus::inert) {
                out.status = deciding.known.status;
                if (decision)
                    *decision = deciding.known.stored;
            } else if (!matched) {
                out.status = refusal(view.status);
                out.details = std::move(view.details);
            }
        } catch (...) {
            out.status = unavailable;
        }
        return matched;
    };
    const auto run = [&](auto body) {
        return state_->writer.run_idle_owner_work([&](const auto &context) -> QVariant {
            body(context.begin());
            return {};
        });
    };
    const auto end = [&](rc::DecisionStatus status) {
        out.status = status;
        out.details.reset();
        return out;
    };
    // The attempt is stored and its closure is not. Nothing may run on this state.
    const auto unresolved = [&] {
        state_->stopped = true;
        return end(needs_resume);
    };
    // A process that ends while the writer is idle leaves the attempt open.
    const auto alive = [&](Step step) {
        try {
            reached(step);
            return true;
        } catch (...) {
            return false;
        }
    };

    rs::chain::ChainKey key;
    const auto attempt = run([&](const SqliteWorkSession &s) {
        if (!check(s))
            return settle(s);
        const auto &arrival = *deciding.arrival;
        key = {request.account.installation_ref, arrival.root_ref};
        rs::store::insert_attempt(s, key, unit_ref(deciding.attempt),
                                  rs::chain::UnitPurpose::event_pass, key.root, arrival.receipt,
                                  arrival.normalized_occurrence);
        one_row(s);
        reached(Step::attempt, &s);
        s.commit();
        reached(Step::attempted);
    });
    out.attempt = {attempt.transaction, attempt.error};
    if (const auto status = state_->broken<rc::DecisionStatus>(attempt))
        return end(*status);
    if (attempt.transaction != TransactionOutcome::committed) {
        if (matched)
            return end(write_failed);
        return attempt.error == WorkError::not_committed ? out : end(unavailable);
    }

    const auto unit = unit_ref(deciding.attempt);
    out.unit = unit;
    deciding.own = deciding.attempt;
    if (!alive(Step::between))
        return unresolved();
    if (extra_.recheck)
        consent.previous = extra_.recheck;
    matched = false;
    const auto work = run([&](const SqliteWorkSession &s) {
        if (check(s))
            reached(Step::prepared, &s);
        if (!matched || !decision)
            return settle(s);
        // No handler from here on, as in decide_review.
        const auto next = [](Step) {};
        deciding.patch(s, next);
        if (deciding.child)
            state_->host.publish_valued(s, *deciding.credit, *deciding.actions, *deciding.child);
        else
            state_->host.publish_first(s, *deciding.credit, *deciding.actions);
        deciding.record(s, next);
        reached(Step::credited, &s);
        s.commit();
        reached(Step::published);
    });
    bool ended = false; // As the committed unit of the rule host.
    if (matched) {
        const bool normal =
            work.transaction == TransactionOutcome::committed && work.error == WorkError::none;
        const bool reported = !normal || alive(Step::finishing);
        ended = state_->host.first_finished(*deciding.credit, work.transaction) && reported;
    }
    out.work = {work.transaction, work.error};
    // Refused like a Resume: no facts, although the attempt is stored and gets its closure.
    if (!matched && (out.status == denied || out.status == unavailable))
        out.unit.clear();
    if (const auto status = state_->broken<rc::DecisionStatus>(work))
        return end(*status);
    if (work.transaction == TransactionOutcome::committed) {
        if (!ended) { // Credited, but the rule host cannot go on.
            state_->stopped = true;
            return end(committed_unavailable);
        }
        *decision = {request.subject,      request.intent, request.account.principal_ref,
                     request.decision_ref, request.reason, std::move(deciding.effects)};
        out.prepared = true;
        return end(applied);
    }
    if (work.transaction != TransactionOutcome::rolled_back)
        return unresolved();
    out.prepared = matched;
    if (matched) {
        end(write_failed);
    } else if (work.error != WorkError::not_committed) {
        end(unavailable);
        out.unit.clear();
    }

    if (!alive(Step::closing))
        return unresolved();
    std::uint32_t closures{};
    const auto closure = run([&](const SqliteWorkSession &s) {
        const auto history = state_->host.first_attempts(s, *deciding.arrival);
        review_detail::require(history && history->open && history->count == deciding.own);
        closures = close_first(s, key, unit, rs::ClosureKind::rolled_back);
        reached(Step::closure, &s);
        s.commit();
        reached(Step::closed);
    });
    out.closure = {closure.transaction, closure.error};
    if (const auto status = state_->broken<rc::DecisionStatus>(closure))
        return end(*status);
    if (closure.transaction != TransactionOutcome::committed)
        return unresolved();
    state_->host.first_closed(key, closures);
    return out;
}

RulePorts::Held RulePorts::held_original(const SqliteWorkSession &s, std::string_view installation,
                                         rc::Selector subject) const {
    auto source = state_->arrivals.reviewed(s, installation, subject.cid, subject.receipt);
    auto attempts = state_->host.first_attempts(s, source.arrival);
    review_detail::require(!state_->stopped && attempts);
    return {std::move(source), std::move(*attempts)};
}
RulePorts::Held RulePorts::owned_original(const SqliteWorkSession &s, std::string_view installation,
                                          rc::Selector subject) const {
    const auto phase = s.execute(
        {"SELECT phase FROM main.subathon_rule_intake WHERE receipt_id=? AND installation=? AND "
         "contribution_id=?",
         {encode_receipt_uint64(subject.receipt.value), review_detail::bytes(installation),
          encode_contribution_id(subject.cid)}});
    if (phase != SqlRows{{2}})
        return held_original(s, installation, subject);
    auto source = state_->arrivals.automatic(s, installation, subject.cid, subject.receipt);
    auto attempts = state_->host.first_attempts(s, source.arrival);
    review_detail::require(!state_->stopped && attempts);
    // Nothing could follow a Resume of the last number (#1992).
    review_detail::require(!attempts->open || attempts->count != UINT32_MAX);
    return {std::move(source), std::move(*attempts), true};
}
std::vector<RulePorts::Stopped>
RulePorts::known_stops(const SqliteWorkSession &s, std::string_view installation,
                       std::span<const rc::Selector> subjects) const {
    using review_detail::require;
    using Kind = ApplicationSubjectKind;
    require(!state_->stopped && state_->host.running());
    const SqliteApplicationBundleStore bundles(s);
    std::vector<Stopped> out;
    for (const auto &subject : subjects) {
        const auto id = subject.receipt;
        require(id.value != 0);
        // It needs no review, and its intake entry agrees with the receipt, as in the lookup of an
        // automatic original. The arrival below verifies the capture and the stored input.
        const auto original = s.execute(
            {"SELECT o.provider FROM main.subathon_rule_intake r "
             "JOIN main.subathon_contributions c ON c.contribution_id=r.contribution_id "
             "AND c.original_receipt_id=r.receipt_id AND c.application=0 AND c.review=? "
             "JOIN main.subathon_receipts o ON o.receipt_id=r.receipt_id "
             "JOIN main.subathon_intake_entries e ON e.receipt_id=r.receipt_id "
             "AND e.attempt_ordinal=r.attempt_ordinal AND e.installation=r.installation "
             "AND e.contribution_id=r.contribution_id AND e.phase=3 AND e.disposition=0 "
             "AND e.provider=o.provider AND e.account=o.source_account "
             "AND e.configuration_ref=o.configuration_ref "
             "AND e.modifier_context_ref=o.modifier_context_ref "
             "AND e.arrival_ms=o.server_timestamp_utc_ms "
             "AND ((e.provider=? AND e.stream=?) OR (e.provider=? AND e.stream=?)) "
             "WHERE r.receipt_id=? AND r.installation=? AND r.contribution_id=? AND r.phase=2 "
             "AND r.attempt_ordinal=1 AND NOT EXISTS(SELECT 1 FROM main.subathon_review_entries d "
             "WHERE d.contribution_id=r.contribution_id AND d.decision_kind IS NOT NULL)",
             {qint64(core::ContributionReview::not_required),
              review_detail::bytes(twitch_intake::provider),
              review_detail::bytes(twitch_intake::stream),
              review_detail::bytes(streamelements_intake::provider),
              review_detail::bytes(streamelements_intake::stream), encode_receipt_uint64(id.value),
              review_detail::bytes(installation), encode_contribution_id(subject.cid)}});
        require(original.size() == 1);
        auto provider = original.front()[0].toByteArray().toStdString();
        require(!bundles.lookup_original_claim({Kind::contribution, id, subject.cid}) &&
                !bundles.lookup_original_claim({Kind::receipt, id, {}}));
        const auto arrival = state_->arrivals.page_after(s, {id.value - 1});
        require(arrival.size() == 1 && arrival.front().receipt == id);
        if (const auto stop = state_->host.first_stop(s, arrival.front()))
            out.push_back({subject, std::move(provider), *stop});
    }
    return out;
}
bool RulePorts::stopped() const { return state_->stopped; }
std::optional<RulePorts::RefundCut> RulePorts::refund_cut(const SqliteWorkSession &s,
                                                          const ApplicationStateSnapshot &head,
                                                          const std::string &installation) const {
    const auto cut = state_->cut(s, head);
    if (!cut)
        return {};
    auto known = detail::clock_head::decode_sas1(cut->advanced.envelope.document);
    review_detail::require(known && known->basis == head.token);
    auto &clock = known->clock;
    clock.configuration_ref = known->configuration;
    clock.policy_revision_ref = known->policy;
    clock.checked_head_token = head.token;
    // The clock gives a finished head no step, and the application asks for one.
    if (clock.segments.empty() && head.timer.lifecycle == core::TimerLifecycle::Finished)
        clock.segments.push_back({0, clock.observed_utc_ms, cut->paused});
    std::string evidence;
    auto pause = pause_reasons(s, head, cut->paused, &evidence);
    if (pause.contains(core::PauseReason::RecoveryReview))
        return {};
    const auto &file = state_->file;
    return RefundCut{{std::move(clock),
                      file.timer.config,
                      std::move(evidence),
                      cut->paused,
                      false,
                      file.timer.maximum_main_ms,
                      {},
                      {installation, file.milestones.track_ref},
                      MilestoneRefundPolicy::review},
                     cut->advanced.timer,
                     std::move(pause)};
}
std::optional<rc::DecisionStatus> RulePorts::broken(const SqliteWorkResult &work) {
    return state_->broken<rc::DecisionStatus>(work);
}
void RulePorts::on_credit_resumed(std::function<void()> wake) {
    state_->credit_resumed = std::move(wake);
}
bool RulePorts::reread(SqliteReader &reader) const {
    const bool clock = Intake::clock(state_->program).reread();
    return milestone::observe(reader, &state_->file, milestone::Stored{}).status == 200 && clock;
}

rc::ResumeReply RulePorts::review_attempt(const ApplicationPrincipalBinding &who,
                                          rc::Selector subject, const SessionLookupRequest &proof,
                                          rc::Reviewer *reviewer) {
    return recover(who, subject, proof, reviewer);
}
rc::ResumeReply RulePorts::resume_review(const rc::ResumeRequest &request,
                                         const SessionLookupRequest &proof,
                                         rc::Reviewer *reviewer) {
    if (!rc::complete(request.unit) || !rc::complete(request.decision_ref))
        return {rc::ResumeStatus::unavailable};
    return recover(request.account, request.subject, proof, reviewer, &request);
}
rc::ResumeReply RulePorts::resume_owned(const rc::ResumeRequest &request,
                                        const SessionLookupRequest &proof, rc::Reviewer *reviewer) {
    if (!rc::complete(request.unit) || !rc::complete(request.decision_ref))
        return {rc::ResumeStatus::unavailable};
    return recover(request.account, request.subject, proof, reviewer, &request,
                   &RulePorts::owned_original);
}
rc::ResumeReply RulePorts::recover(const ApplicationPrincipalBinding &who, rc::Selector subject,
                                   const SessionLookupRequest &proof, rc::Reviewer *reviewer,
                                   const rc::ResumeRequest *asked,
                                   decltype(&RulePorts::held_original) find) {
    using enum rc::ResumeStatus;
    using Step = TrialInputs::Step;
    rc::ResumeReply reply{unavailable};
    if (!reviewer || state_->stopped || !addressed(who, proof) || !rc::complete(who))
        return reply;
    rs::chain::ChainKey key;
    bool automatic = false;
    const auto read = [&](const SqliteWorkSession &s) -> rc::ResumeReply {
        std::string revision;
        auto refused = unavailable;
        const auto permitted = [&](rc::Check check, const rc::AttemptFacts *facts) {
            const auto decision = reviewer->check_resume(s, check, who, proof, facts);
            if (!facts)
                revision = decision.revision;
            refused = decision.access == rc::Access::denied ? denied : unavailable;
            return decision.access == rc::Access::permit && !revision.empty() &&
                   revision.size() <= 4096 && decision.revision == revision;
        };
        if (!permitted(rc::Check::admission, nullptr))
            return {refused};
        const auto held = (this->*find)(s, who.installation_ref, subject);
        const auto &[source, history, unreviewed] = held;
        automatic = unreviewed;
        key = {who.installation_ref, source.arrival.root_ref};
        const auto last = history.count ? unit_ref(history.count) : std::string{};
        const auto unit = asked ? asked->unit : last;
        const auto decision = asked ? asked->decision_ref : std::string{};
        // The history is verified, so a stored unit has a closure unless it is the open last one.
        const auto rows =
            s.execute({"SELECT c.kind,c.decision_ref FROM main.subathon_rule_chain_attempts a "
                       "LEFT JOIN main.subathon_rule_chain_closures c "
                       "USING(installation_ref,root_ref,unit_ref) "
                       "WHERE a.installation_ref=? AND a.root_ref=? AND a.unit_ref=?",
                       {review_detail::bytes(key.installation), review_detail::bytes(key.root),
                        review_detail::bytes(unit)}});
        const rc::AttemptFacts facts{subject, rows.empty() ? last : unit, decision};
        for (auto check : {rc::Check::authorize, rc::Check::disclose})
            if (!permitted(check, &facts))
                return {refused};
        if (rows.empty())
            return {automatic && !history.open ? unavailable : wrong_target};
        if (rows[0][0].isNull())
            return {open, facts};
        const bool answered = rows[0][0].toInt() == int(rs::ClosureKind::resumed);
        if (asked && answered && rows[0][1].toByteArray() == review_detail::bytes(decision))
            return {repeated, facts};
        // An automatic credit without an open or a resumed unit has nothing to resume.
        return {automatic && !history.open && !answered ? unavailable : wrong_target};
    };
    bool closing = false;
    std::uint32_t closures{};
    const auto work = state_->writer.run_idle_owner_work([&](const auto &context) -> QVariant {
        const auto s = context.begin();
        try {
            reply = read(s);
            closing = asked && reply.status == open;
        } catch (...) {
            reply = {unavailable};
        }
        if (!closing) {
            settle(s);
            return {};
        }
        reached(Step::resuming, &s);
        closures = close_first(s, key, asked->unit, rs::ClosureKind::resumed, asked->decision_ref);
        reached(Step::resume, &s);
        s.commit();
        reached(Step::resumed);
        return {};
    });
    if (const auto status = state_->broken<rc::ResumeStatus>(work))
        reply = {*status};
    else if (work.transaction == TransactionOutcome::committed) {
        const rs::Decision decision{asked->decision_ref, who.principal_ref};
        state_->host.first_closed(key, closures, &decision);
        reply.status = resumed;
        if (automatic && state_->credit_resumed)
            state_->credit_resumed();
    } else if (closing)
        reply = {write_failed};
    else if (work.error != WorkError::not_committed)
        reply = {unavailable};
    reply.transaction = work.transaction;
    reply.error = work.error;
    return reply;
}
} // namespace subathon::server::program
