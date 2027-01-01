// SPDX-License-Identifier: GPL-3.0-or-later
#include "financial_refund_live_p.hpp"
#include "sqlite_application_bundle_access_p.hpp"
#include "sqlite_clock_follow_p.hpp"
#include "sqlite_financial_catalog.hpp"
#include "sqlite_financial_hold_access.hpp"
#include "sqlite_financial_values.hpp"
#include "sqlite_milestone_edit_detail.hpp"
#include "sqlite_receipt_read.hpp"

#include <QCryptographicHash>
#include <subathon/core/refund_entitlement.hpp>
#include <subathon/server/sqlite_modifier_activations.hpp>

namespace subathon::server {
using namespace bundle_access;
MigrationManifest financial_refunds_repository_manifest() {
    auto manifest = modifier_activations_repository_manifest();
    MigrationStep step{15, "financial-refunds-v1", {}, manifest.steps.back().expected_schema};
    step.sql =
        {
            R"sql(CREATE TABLE subathon_financial_refunds(operation_scope BLOB NOT NULL, operation_ref BLOB NOT NULL, payment BLOB NOT NULL, position INTEGER NOT NULL CHECK(typeof(position)='integer' AND position>0), receipt_id BLOB NOT NULL UNIQUE, economic BLOB NOT NULL UNIQUE, subject BLOB NOT NULL CHECK(typeof(subject)='blob' AND length(subject)=8), time_ordinal INTEGER CHECK(time_ordinal IS NULL OR (typeof(time_ordinal)='integer' AND time_ordinal>0)), restored INTEGER NOT NULL CHECK(typeof(restored)='integer' AND restored>=0), hold_ref BLOB UNIQUE, document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document) BETWEEN 1 AND 262144), PRIMARY KEY(operation_scope,operation_ref), UNIQUE(payment,position), FOREIGN KEY(operation_scope,operation_ref) REFERENCES subathon_app_operations(operation_scope,operation_ref), FOREIGN KEY(receipt_id) REFERENCES subathon_receipts(receipt_id)))sql",
            R"sql(CREATE TABLE subathon_financial_payment_heads(payment BLOB NOT NULL PRIMARY KEY, support_receipt BLOB NOT NULL UNIQUE, position INTEGER NOT NULL, FOREIGN KEY(support_receipt) REFERENCES subathon_receipts(receipt_id), FOREIGN KEY(payment,position) REFERENCES subathon_financial_refunds(payment,position)))sql",
            R"sql(CREATE TABLE subathon_financial_bases(original_scope BLOB NOT NULL, original_operation BLOB NOT NULL, original_ordinal INTEGER NOT NULL, kind INTEGER NOT NULL CHECK(kind IN(0,2,3)), position INTEGER NOT NULL CHECK(typeof(position)='integer' AND position>0), operation_scope BLOB NOT NULL, operation_ref BLOB NOT NULL, PRIMARY KEY(original_scope,original_operation,original_ordinal,kind), FOREIGN KEY(original_scope,original_operation,original_ordinal) REFERENCES subathon_app_effects(operation_scope,operation_ref,request_ordinal), FOREIGN KEY(operation_scope,operation_ref) REFERENCES subathon_financial_refunds(operation_scope,operation_ref)))sql",
            R"sql(CREATE TABLE subathon_financial_resolutions(operation_scope BLOB NOT NULL, operation_ref BLOB NOT NULL, hold_ref BLOB NOT NULL UNIQUE, before_token BLOB NOT NULL, advanced_token BLOB NOT NULL, after_token BLOB NOT NULL UNIQUE, document BLOB NOT NULL CHECK(typeof(document)='blob' AND length(document) BETWEEN 1 AND 262144), PRIMARY KEY(operation_scope,operation_ref), FOREIGN KEY(hold_ref) REFERENCES subathon_financial_refunds(hold_ref), FOREIGN KEY(before_token) REFERENCES subathon_app_states(token), FOREIGN KEY(advanced_token) REFERENCES subathon_app_states(token), FOREIGN KEY(after_token) REFERENCES subathon_app_states(token)))sql",
            R"sql(CREATE INDEX subathon_financial_holds_by_subject ON subathon_financial_refunds(subject,hold_ref) WHERE hold_ref IS NOT NULL)sql",
    };
    const std::array tables{
        std::pair{"subathon_financial_refunds", 5},
        std::pair{"subathon_financial_payment_heads", 2},
        std::pair{"subathon_financial_bases", 1},
        std::pair{"subathon_financial_resolutions", 3},
    };
    for (qsizetype i = 0; i < qsizetype(tables.size()); ++i) {
        const QString table = QString::fromLatin1(tables[size_t(i)].first);
        step.expected_schema.append({"table", table, table, step.sql[i]});
        for (int index = 1; index <= tables[size_t(i)].second; ++index)
            step.expected_schema.append(
                {"index", "sqlite_autoindex_" + table + "_" + QString::number(index), table, {}});
    }
    step.expected_schema.append({"index", "subathon_financial_holds_by_subject",
                                 "subathon_financial_refunds", step.sql[4]});
    std::ranges::sort(step.expected_schema, [](const auto &a, const auto &b) {
        return std::tie(a.type, a.name) < std::tie(b.type, b.name);
    });
    manifest.steps.append(std::move(step));
    manifest.supported_starting_versions.append(15);
    return manifest;
}

namespace {
namespace fs = financial_sql;
using fs::blob;
using fs::corrupt;
using fs::integer;
using fs::reference;
using milestone_sql::absent;
using D = FinancialDisposition;
using Life = core::TimerLifecycle;
using TD = RefundTimerDisposition;
using Policy = core::RefundDeficitPolicy;
using Number = std::int64_t;
constexpr Number maximum = std::numeric_limits<Number>::max();
constexpr auto refund_format = "financial-refund-v1";
constexpr auto key_filter = "operation_scope=? AND operation_ref=?";
constexpr auto basis_filter =
    "original_scope=? AND original_operation=? AND original_ordinal=? AND kind=?";

FinancialWorkReply refused(D disposition) { return {disposition, std::monostate{}}; }

} // namespace
// Eligibility Correction 1 refund acceptance (advisor 1046.4): a clear gate, or an unresolved
// gate admitted under its captured policy or scoped decision (refund_coverage_unverified with
// accept_provider_settlement or accept_labelled_completion), meets the settlement precondition.
bool settlement_met(const core::ContributionConditions &c) {
    if (c.settlement == core::SettlementGate::clear)
        return true;
    const auto &a = c.settlement_admission;
    if (a.reason != core::UnresolvedSettlementReason::refund_coverage_unverified)
        return false;
    return a.policy == core::SettlementPolicy::accept_provider_settlement ||
           (a.policy == core::SettlementPolicy::require_settlement_review && a.review_decision &&
            a.review_decision->choice ==
                core::SettlementReviewChoice::accept_labelled_completion);
}
namespace {
bool same(const ApplicationOperationKey &a, const ApplicationOperationKey &b) {
    return a.operation_scope == b.operation_scope && a.operation_ref == b.operation_ref;
}
bool same(const ApplicationHoldVersionLocator &a, const ApplicationHoldVersionLocator &b) {
    return a.hold_ref == b.hold_ref && a.version_ref == b.version_ref;
}
bool same(const std::vector<ApplicationHoldVersionLocator> &a,
          const std::vector<ApplicationHoldVersionLocator> &b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(),
                      [](const auto &x, const auto &y) { return same(x, y); });
}
bool same_plan(const ApplicationPlanKey &a, const ApplicationPlanKey &b) {
    return a.plan_ref == b.plan_ref && a.revision == b.revision;
}
bool same_timer(const core::TimerState &a, const core::TimerState &b) {
    return std::tie(a.lifecycle, a.phase, a.main_remaining_ms, a.grace_remaining_ms,
                    a.awaiting_confirmation) == std::tie(b.lifecycle, b.phase, b.main_remaining_ms,
                                                         b.grace_remaining_ms,
                                                         b.awaiting_confirmation);
}
bool valid_ref(const std::string &s) { return milestone_sql::bounded_ref(s); }

std::optional<SqlRow> one(const SqliteWorkSession &s, const QString &query,
                          QList<QVariant> values) {
    auto rows = s.execute({query, std::move(values)});
    if (rows.size() > 1)
        corrupt();
    if (rows.empty())
        return {};
    return std::move(rows.front());
}

QByteArray document(const QVariant &cell) {
    if (cell.metaType().id() != QMetaType::QByteArray || cell.toByteArray().isEmpty() ||
        cell.toByteArray().size() > fs::document_limit)
        corrupt();
    return cell.toByteArray();
}

// STORAGE-025 (C1): every financial read of a stored value is a bare guarded
// projection of main's own column list; decoders take the entry that emitted the
// cell. A withheld value is a NULL value cell, which each decoder refuses exactly
// as it refused main's fetched value (invalid_stored_data, or a key mismatch).
guarded_sql::Projection projection(qsizetype main_cells) {
    guarded_sql::Bounds bounds;
    bounds.reference = guarded_sql::reference_bytes;
    bounds.document = fs::document_limit;
    return guarded_sql::Projection::bare(bounds, main_cells);
}
std::optional<SqlRow> one(const SqliteWorkSession &s, const guarded_sql::Projection &p,
                          const QString &tail, QList<QVariant> values) {
    auto rows = s.execute(p.select(tail, std::move(values)));
    if (rows.size() > 1)
        corrupt();
    if (rows.empty())
        return {};
    return std::move(rows.front());
}
// Type, then length (1..fs::document_limit), then the value (C4); every refusal is
// document()'s for main's fetched value (invalid_stored_data, Refusals table).
QByteArray document(const SqlRow &row, guarded_sql::Document e) {
    if (!milestone_sql::stored_type(row, e, "blob"))
        corrupt();
    const auto size = milestone_sql::stored_length(row, e);
    if (size < 1 || size > e.bound)
        corrupt();
    return document(row[e.value]);
}
// A `bytes` cell compared or decoded as bytes, as main's toByteArray() did. A
// fixed-width cell is never withheld and converts as on main (C3). A TEXT or BLOB
// whose length companion exceeds N was withheld: it is no key, so the comparison
// fails or the codec refuses, as for main's fetched N+1-byte value.
QByteArray bytes_of(const SqlRow &row, guarded_sql::Bytes e) {
    if ((milestone_sql::stored_type(row, e, "text") ||
         milestone_sql::stored_type(row, e, "blob")) &&
        milestone_sql::stored_length(row, e) > e.bound)
        return {};
    return row[e.value].toByteArray();
}
struct KeyEntries {
    guarded_sql::Ref scope, ref;
};
KeyEntries key_entries(guarded_sql::Projection &p, const QString &prefix = {}) {
    return {p.ref(prefix + "operation_scope"), p.ref(prefix + "operation_ref")};
}

std::string generated_ref(const ApplicationOperationKey &key, const std::string &purpose) {
    fs::Document doc;
    doc.operation(key);
    return purpose + "-" +
           QCryptographicHash::hash(doc.finish(), QCryptographicHash::Sha256).toHex().toStdString();
}
QList<QVariant> basis_values(const ApplicationOriginalComponent &basis) {
    auto values = fs::operation_values(basis.operation);
    values.append(qint64(basis.request_ordinal));
    values.append(int(basis.component_kind));
    return values;
}
ApplicationOperationKey row_key(const SqlRow &row, const KeyEntries &e) {
    return {reference(row, e.scope), reference(row, e.ref)};
}

void require_catalog(const SqliteWorkSession &session) {
    if (!fs::selected(session))
        corrupt();
}
void write_correlation(fs::Document &doc, const VerifiedRefundCorrelation &c) {
    doc.payment(c.payment);
    doc.link(c.refund);
    doc.string(c.evidence_ref);
    doc.unsigned_number(c.contribution.value);
    doc.operation(c.original);
    doc.plan(c.original_plan);
}
VerifiedRefundCorrelation read_correlation(fs::Document &doc) {
    return {doc.payment(),   doc.link(), doc.string(), {doc.unsigned_number(0)},
            doc.operation(), doc.plan()};
}
QByteArray refund_identity(const FinancialRefundCommand &command) {
    fs::Document doc;
    write_correlation(doc, *command.correlation);
    doc.number(command.expected_payment_position);
    doc.principal(command.principal);
    return doc.finish();
}
QByteArray time_identity(const FinancialTimerCommand &c) {
    fs::Document doc;
    doc.payment(c.payment);
    doc.locator(c.origin);
    doc.range(qint64(c.expected_active.size()), fs::collection_limit);
    for (const auto &locator : c.expected_active)
        doc.locator(locator);
    doc.string(c.expected_state_token);
    doc.number(c.override_policy ? int(*c.override_policy) : -1);
    doc.principal(c.principal);
    doc.audit(c.audit);
    return doc.finish();
}
FinancialTimerCommand read_timer_command(const ApplicationOperationKey &key,
                                         const QByteArray &data) {
    fs::Document doc(data);
    FinancialTimerCommand c{};
    c.operation = key;
    c.payment = doc.payment();
    c.origin = doc.locator();
    auto count = doc.range(0, fs::collection_limit);
    for (qint64 i = 0; i < count; ++i)
        c.expected_active.push_back(doc.locator());
    c.expected_state_token = doc.string();
    const auto policy = doc.number();
    if (policy != -1) {
        if (policy < 0 || policy > int(Policy::CarryTimeDebt))
            corrupt();
        c.override_policy = Policy(policy);
    }
    c.principal = doc.principal();
    c.audit = doc.audit();
    doc.finish();
    return c;
}

QByteArray refund_facts(const FinancialEntitlement &p,
                        const std::optional<RefundTimerOutcome> &timer,
                        const std::optional<FinancialTimerHoldReason> &hold,
                        const std::vector<MilestoneRefundObservation> &observations,
                        const financial_live::Evidence *live = nullptr) {
    fs::Document doc(live ? 2 : 1);
    doc.exact(p.previous_money);
    doc.exact(p.accepted_money);
    doc.exact(p.fraction);
    doc.range(p.full, 1);
    doc.range(p.time.has_value(), 1);
    if (p.time) {
        doc.time(*p.time);
        doc.timer(timer.value());
    }
    doc.number(hold ? int(*hold) : -1);
    doc.range(qint64(observations.size()), fs::collection_limit);
    for (const auto &m : observations) {
        doc.string(m.occurrence.ref);
        doc.string(m.refund_ref);
        doc.number(m.score_before_micro_points);
        doc.number(m.score_after_micro_points);
        doc.number(m.current_target_micro_points);
        doc.range(int(m.policy), 2);
    }
    if (live)
        financial_live::write_evidence(doc, *live);
    return doc.finish();
}
bool same_entitlement(const FinancialEntitlement &a, const FinancialEntitlement &b) {
    // The journal codec does not contain the later time additions.
    if (a.time && b.time && a.time->additional_ordinals != b.time->additional_ordinals)
        return false;
    fs::Document x, y;
    const auto encode = [](fs::Document &doc, const FinancialEntitlement &p) {
        doc.bytes(refund_facts(p, RefundTimerOutcome{}, {}, {}));
        doc.range(qint64(p.components.size()), fs::collection_limit);
        for (const auto &c : p.components) {
            doc.number(c.request_ordinal);
            doc.operation(c.original.operation);
            doc.number(c.original.request_ordinal);
            doc.number(int(c.original.component_kind));
            doc.number(c.expected_prior_position);
            doc.number(c.expected_prior_cumulative);
            doc.number(c.cumulative);
            doc.number(c.requested_increment);
            doc.exact(c.cumulative_fraction);
            doc.exact(c.exact_entitlement);
            doc.exact(c.rounding_residual);
            doc.range(c.full_refund, 1);
        }
        return doc.finish();
    };
    return encode(x, a) == encode(y, b);
}

bool match_refund(const FinancialRefundRecord &old, const FinancialRefundCommand &candidate,
                  const FinancialEntitlement &entitlement) {
    const auto &c = old.command;
    return c.receipt == candidate.receipt &&
           same_plan(c.financial_plan, candidate.financial_plan) &&
           c.expected_state_token == candidate.expected_state_token &&
           c.expected_contribution == candidate.expected_contribution &&
           bundle_detail::same_envelope(c.audit.envelope, candidate.audit.envelope) &&
           c.audit.actor_ref == candidate.audit.actor_ref &&
           c.audit.decision_ref == candidate.audit.decision_ref &&
           c.audit.reason == candidate.audit.reason &&
           refund_identity(c) == refund_identity(candidate) &&
           same_entitlement(old.entitlement, entitlement);
}

RefundTimerActual unapplied(const GroupedRefundEntitlement &time) {
    return {0, 0, 0, -time.main_request, time.restoration_request};
}

bool validate_timer_effect(const GroupedRefundEntitlement &time, const RefundTimerOutcome &outcome,
                           const core::TimerState &observed, Policy policy) {
    if (time.main_request > 0 || time.main_request == std::numeric_limits<Number>::min() ||
        time.restoration_request < 0)
        return false;
    if (outcome.disposition != TD::applied)
        return outcome.actual == unapplied(time) &&
               (outcome.disposition == TD::finished) == (observed.lifecycle == Life::Finished);
    if (observed.lifecycle != Life::Active)
        return false;
    const auto removed = std::min(observed.main_remaining_ms, -time.main_request);
    const auto deficit = -time.main_request - removed;
    if (deficit && policy == Policy::RequireReview)
        return false;
    return outcome.actual == RefundTimerActual{removed, time.restoration_request,
                                               policy == Policy::CarryTimeDebt ? deficit : 0,
                                               policy == Policy::StopAtZero ? deficit : 0, 0};
}

std::optional<FinancialEffectObservation> observe(const SqliteWorkSession &s,
                                                  FinancialRefundEffectPort &port,
                                                  const ApplicationStateSnapshot &head) {
    auto o = port.observe(s, head);
    const auto &clock = o.clock;
    if (!valid_ref(clock.clock_lineage_ref) || !valid_ref(clock.observation_ref) ||
        !valid_ref(clock.policy_revision_ref) ||
        clock.configuration_ref != head.configuration_ref ||
        clock.checked_head_token != head.token || clock.segments.empty() ||
        clock.segments.size() > size_t(fs::collection_limit) ||
        clock.observed_utc_ms != clock.segments.back().utc_now_ms ||
        !bundle_detail::enum_in(o.deficit_policy, 2) ||
        !bundle_detail::enum_in(o.config.end_mode, 2) ||
        !bundle_detail::enum_in(o.config.grace_reuse, 1) || o.config.grace_duration_ms < 0)
        return {};
    auto timer = head.timer;
    std::vector<core::TimerTransition> transitions;
    for (const auto &step : clock.segments) {
        const bool hard_end =
            o.config.hard_end_utc_ms && step.utc_now_ms >= *o.config.hard_end_utc_ms;
        // A zero-elapsed observation is stationary unless hard end is due.
        // Validate the reported transitions only after replaying the inputs.
        if (step.elapsed_ms == 0 && !hard_end)
            continue;
        auto advance = core::advance_timer(timer, o.config, step);
        timer = advance.state;
        transitions.insert(transitions.end(), advance.transitions.begin(),
                           advance.transitions.end());
    }
    if (!same_timer(timer, o.observed_timer) || transitions != o.transitions)
        return {};
    return o;
}

std::optional<Number> checked_units(const core::Exact &value) {
    if (value < 0 || value > maximum)
        return {};
    return value.convert_to<Number>();
}
void apply_timer(ApplicationStateSnapshot &state, const RefundTimerActual &actual) {
    const auto debt =
        checked_units(core::Exact(state.time_debt_ms) + actual.restored + actual.deficit_debt);
    if (!debt)
        throw std::overflow_error("Refund time debt exceeds signed 64-bit range");
    state.timer.main_remaining_ms -= actual.main_removed;
    state.time_debt_ms = *debt;
}
ApplicationStateSnapshot observed_state(const ApplicationStateSnapshot &head,
                                        const core::TimerState &timer, bool transitioned,
                                        const ApplicationOperationKey &key) {
    auto advanced = head;
    advanced.timer = timer;
    if (!same_timer(head.timer, advanced.timer) || transitioned)
        advanced.token = generated_ref(key, "financial-observation");
    return advanced;
}

using EffectSource = std::variant<FinancialRefundEffectPort *, LiveFinancialRefundInputs *>;

struct Observation {
    ApplicationStateSnapshot advanced;
    Policy policy;
    std::vector<core::TimerTransition> transitions;
    std::optional<FinancialEffectObservation> legacy;
    std::optional<financial_live::Observation> live;
};

std::optional<Observation> select_observation(const SqliteWorkSession &session,
                                              const ApplicationStateSnapshot &head,
                                              const ApplicationOperationKey &key,
                                              EffectSource source) {
    if (const auto *inputs = std::get_if<LiveFinancialRefundInputs *>(&source)) {
        auto live = financial_live::observe(session, head, **inputs);
        if (!live)
            return {};
        auto state = observed_state(head, live->timer, !live->transitions.empty(), key);
        if (state.token != head.token)
            financial_live::bind_envelope(state, live->evidence);
        return Observation{std::move(state), live->evidence.policy,
                           std::move(live->transitions), {}, std::move(live)};
    }
    auto legacy = observe(session, *std::get<FinancialRefundEffectPort *>(source), head);
    if (!legacy)
        return {};
    auto state = observed_state(head, legacy->observed_timer, !legacy->transitions.empty(), key);
    return Observation{std::move(state), legacy->deficit_policy, legacy->transitions,
                       std::move(legacy), {}};
}

RefundTimerActual propose_timer_effect(const SqliteWorkSession &session,
                                       const GroupedRefundEntitlement &time,
                                       const Observation &observation, Policy policy,
                                       EffectSource source) {
    if (observation.live)
        return financial_live::timer_effect(time, observation.advanced.timer,
                                            observation.advanced.time_debt_ms, policy);
    return std::get<FinancialRefundEffectPort *>(source)->timer_effect(
        session, time, *observation.legacy, policy);
}

void finish_live_state(ApplicationStateSnapshot &after, const RefundTimerActual &actual,
                       Observation &observation) {
    if (!observation.live)
        return;
    financial_live::append_effect_transitions(after, actual, observation.live->evidence,
                                               observation.transitions);
    financial_live::bind_envelope(after, observation.live->evidence);
}

const financial_live::Evidence *evidence(const Observation &observation) {
    return observation.live ? &observation.live->evidence : nullptr;
}

FinancialEntitlement decode_facts(const QByteArray &data, const RecordedApplicationBundle &app,
                                  std::optional<RefundTimerOutcome> &timer,
                                  std::optional<FinancialTimerHoldReason> &hold,
                                  std::vector<MilestoneRefundObservation> &milestones,
                                  std::optional<financial_live::Evidence> &live) {
    fs::Document doc(data, true);
    FinancialEntitlement p{};
    p.previous_money = doc.exact();
    p.accepted_money = doc.exact();
    p.fraction = doc.exact();
    p.full = doc.range(0, 1) != 0;
    if (doc.range(0, 1)) {
        p.time = doc.time();
        timer = doc.timer();
    }
    const auto reason = doc.number();
    if (reason != -1) {
        if (reason < 0 || reason > int(FinancialTimerHoldReason::prior_request))
            corrupt();
        hold = FinancialTimerHoldReason(reason);
    }
    const auto count = doc.range(0, fs::collection_limit);
    for (qint64 i = 0; i < count; ++i)
        milestones.push_back({{doc.string()},
                              doc.string(),
                              doc.number(),
                              doc.number(),
                              doc.number(),
                              MilestoneRefundPolicy(doc.range(0, 2))});
    live = financial_live::read_evidence(doc);
    doc.finish();
    for (const auto &link : app.reversals)
        p.components.push_back({link.request_ordinal, link.original, link.basis_position - 1,
                                link.previous_cumulative, link.cumulative, link.requested_increment,
                                link.cumulative_fraction, link.exact_entitlement,
                                link.rounding_residual, link.full_refund});
    return p;
}

bool time_matches(const GroupedRefundEntitlement &p,
                  const core::RefundTimeEntitlement &calculated) {
    return p.cumulative == RefundTimeAllocation{calculated.cumulative.main_ms,
                                                calculated.cumulative.debt_repayment_ms} &&
           p.exact_cumulative == calculated.total.exact_entitlement &&
           p.residual == calculated.total.rounding_residual &&
           p.main_request == calculated.requested_main_adjustment_ms &&
           p.restoration_request == calculated.requested_debt_restoration_ms;
}
bool component_matches(const ApplicationReversalLink &link, const core::RefundEntitlement &calc) {
    return link.cumulative == calc.cumulative_units &&
           link.requested_increment == calc.requested_increment &&
           link.cumulative_fraction == calc.cumulative_fraction &&
           link.exact_entitlement == calc.exact_entitlement &&
           link.rounding_residual == calc.rounding_residual && link.full_refund == calc.full_refund;
}
bool money_matches(const FinancialEntitlement &p, const core::RefundAmounts &amounts) {
    const core::Exact accepted = amounts.previously_accepted + amounts.incoming;
    return p.previous_money == amounts.previously_accepted && p.accepted_money == accepted &&
           p.fraction == accepted / amounts.original && p.full == (accepted == amounts.original);
}

std::optional<core::RefundAmounts> money(const core::ReceiptRecord &support,
                                         const core::ReceiptRecord &refund,
                                         const FinancialPaymentKey &payment,
                                         const core::Exact &previous) {
    const auto &a = support.original_facts;
    const auto &b = refund.original_facts;
    if (support.id != payment.support_receipt || support.id == refund.id ||
        support.identity.origin != payment.origin || refund.identity.origin != payment.origin ||
        a.payment_reference != payment.payment ||
        (b.payment_reference && b.payment_reference != payment.payment) || !a.money || !b.money ||
        a.money->currency.empty() || a.money->currency != b.money->currency)
        return {};
    try {
        core::RefundAmounts amounts{core::parse_decimal(a.money->original_decimal).value(),
                                    previous,
                                    core::parse_decimal(b.money->original_decimal).value()};
        if (amounts.original > 0 && amounts.incoming > 0 && previous >= 0)
            return amounts;
    } catch (const std::invalid_argument &) {
    } catch (const std::length_error &) {
    }
    return {};
}

const ApplicationEffect *find_effect(const std::vector<ApplicationEffect> &effects,
                                     Number ordinal) {
    const auto effect =
        std::ranges::lower_bound(effects, ordinal, {}, &ApplicationEffect::request_ordinal);
    return effect != effects.end() && effect->request_ordinal == ordinal ? &*effect : nullptr;
}
std::optional<core::RefundTimeCredit> time_credit(const ApplicationEffect *effect) {
    if (!effect || effect->arithmetic_role != AR::time_addition || effect->components.size() != 3 ||
        effect->components[0].units < 0 || effect->components[1].units > 0 ||
        effect->components[1].units == std::numeric_limits<Number>::min())
        return {};
    return core::RefundTimeCredit{effect->components[0].units, -effect->components[1].units};
}

// Every time addition of a checked original in request order, including zero credits and fully
// capped ones, with the actual credit of all of them. Cap loss is no credit.
struct TimeAdditions {
    std::vector<Number> ordinals;
    core::Exact main{};
    core::Exact repaid{};
};
TimeAdditions time_additions(const std::vector<ApplicationEffect> &effects) {
    TimeAdditions all;
    for (const auto &effect : effects) {
        if (effect.arithmetic_role != AR::time_addition)
            continue;
        const auto credit = time_credit(&effect);
        if (!credit)
            corrupt();
        all.ordinals.push_back(effect.request_ordinal);
        all.main += credit->main_ms;
        all.repaid += credit->debt_repayment_ms;
    }
    return all;
}
// The grouped request names exactly these additions, in their order.
bool selects(const GroupedRefundEntitlement &time, const TimeAdditions &all,
             const ApplicationOperationKey &original) {
    return same(time.original.operation, original) &&
           time.original.component_kind == CK::main_delta && !all.ordinals.empty() &&
           time.original.request_ordinal == all.ordinals.front() &&
           std::equal(time.additional_ordinals.begin(), time.additional_ordinals.end(),
                      all.ordinals.begin() + 1, all.ordinals.end());
}
// Rounds the total of all additions once. Throws std::overflow_error for a total beyond 64 bits.
core::RefundTimeEntitlement time_entitlement(const core::RefundAmounts &amounts,
                                             const TimeAdditions &all,
                                             const RefundTimeAllocation &previous) {
    const auto main = checked_units(all.main), repaid = checked_units(all.repaid);
    if (!main || !repaid)
        throw std::overflow_error("Original time credit exceeds signed 64-bit range");
    return core::calculate_refund_time_entitlement(amounts, {*main, *repaid},
                                                   {previous.main, previous.restoration});
}

// Reconcile the selected occurrence through its immutable membership and the
// shipped delivery decoder. Jobs may have legitimately advanced since acceptance.
void verify_milestone_jobs(const SqliteWorkSession &s, const MilestoneOccurrenceKey &occurrence) {
    const auto key = blob(occurrence.ref);
    auto gp = projection(2);
    const auto group_key = key_entries(gp);
    auto group = one(s, gp, "FROM main.subathon_milestone_groups WHERE occurrence_ref=?", {key});
    if (!group)
        corrupt();
    const auto origin = row_key(*group, group_key);
    auto ap = projection(7);
    const auto ordinal = ap.scalar("action_ordinal");
    const auto action_kind = ap.scalar("kind");
    const auto action_ref = ap.ref("action_ref");
    const auto version_ref = ap.ref("version_ref");
    const auto job_key = key_entries(ap);
    const auto job_ref = ap.ref("job_ref");
    const auto rows = s.execute(ap.select(
        "FROM main.subathon_milestone_actions WHERE occurrence_ref=? ORDER BY action_ordinal "
        "LIMIT ?",
        {key, fs::collection_limit + 1}));
    if (rows.size() > fs::collection_limit)
        throw SqliteBundleStorageFailure(Reason::result_limit);
    qint64 position = 0;
    const SqliteDeliveryJobStore jobs(s);
    for (const auto &row : rows) {
        if (integer(row, ordinal) != ++position)
            corrupt();
        const auto kind = integer(row, action_kind);
        const auto action = reference(row, action_ref);
        const auto version = reference(row, version_ref);
        if (kind == int(MilestoneActionKind::automation)) {
            const auto operation = row_key(row, job_key);
            const auto job = jobs.lookup({operation, reference(row, job_ref)});
            if (!same(operation, origin) || !job || job->capture.action_ref != action ||
                job->capture.action_version_ref != version)
                corrupt();
        } else if (kind != int(MilestoneActionKind::bonus) || !absent(row, job_key.scope) ||
                   !absent(row, job_key.ref) || !absent(row, job_ref)) {
            corrupt();
        }
    }
}

std::optional<FinancialRefundRecord> read_refund(const SqliteWorkSession &s,
                                                 const ApplicationOperationKey &key) {
    auto rp = projection(9);
    const auto payment = rp.document("payment");
    const auto position_cell = rp.scalar("position");
    const auto receipt_id = rp.bytes("receipt_id");
    const auto economic = rp.document("economic");
    const auto subject = rp.bytes("subject");
    const auto time_ordinal = rp.scalar("time_ordinal");
    const auto restored = rp.scalar("restored");
    const auto hold_ref = rp.ref("hold_ref");
    const auto journal = rp.document("document");
    auto route = one(s, rp, "FROM main.subathon_financial_refunds WHERE " + QString(key_filter),
                     fs::operation_values(key));
    Access access(s, {});
    if (!route) {
        // A branded bundle without its journal cannot prove absence of the unit.
        auto op = projection(1);
        const auto choices_format = op.ref("choices_format_ref");
        auto operation =
            one(s, op, "FROM main.subathon_app_operations WHERE " + QString(key_filter),
                fs::operation_values(key));
        if (operation && reference(*operation, choices_format) == refund_format)
            corrupt();
        return {};
    }
    access.immutable_reads_ = true;
    auto application = access.fixed(key, false);
    if (!application)
        corrupt();
    auto *app = &application->record;
    if (app->intent.kind != ApplicationOperationKind::reversal ||
        app->intent.choices.format_ref != refund_format || !app->intent.contribution_id ||
        !app->intent.expected_contribution_state)
        corrupt();

    fs::Document intent(app->intent.choices.document);
    const auto c = read_correlation(intent);
    const auto previous_position = intent.number();
    const auto principal = intent.principal();
    intent.finish();
    const auto position = integer(*route, position_cell);
    const auto receipt = app->intent.receipt_id;
    if (previous_position < 0 || previous_position == maximum ||
        position != previous_position + 1 ||
        document(*route, payment) != fs::payment_key(c.payment) ||
        bytes_of(*route, receipt_id) != encode_receipt_uint64(receipt.value) ||
        document(*route, economic) != fs::economic_key(c) ||
        bytes_of(*route, subject) != encode_plan_revision_uint64(c.contribution.value) ||
        c.contribution != *app->intent.contribution_id ||
        app->intent.reversal_ref != generated_ref(key, "financial-refund"))
        corrupt();

    auto original = access.fixed(c.original, false);
    auto refund = read_receipt(s, receipt);
    auto support = read_receipt(s, c.payment.support_receipt);
    if (!original || original->record.intent.kind != ApplicationOperationKind::original ||
        original->record.intent.contribution_id != c.contribution ||
        original->record.intent.receipt_id != c.payment.support_receipt ||
        !same_plan(original->record.intent.plan, c.original_plan) || !refund || !support)
        corrupt();
    access.complete_record(*original);
    access.complete_record(*application, &*original);
    const auto &source = original->record;
    const auto &captured = application->source.selected;
    const auto &original_event = original->source.selected.captured.event;
    const auto &financial_event = captured.captured.event;
    if (financial_event.event_ref != generated_ref(key, "financial-event") ||
        financial_event.parent_event_ref != original_event.event_ref ||
        financial_event.root_event_ref != original_event.root_event_ref ||
        captured.rules != original->source.selected.rules ||
        captured.modifiers != original->source.selected.modifiers ||
        original_event.facts != support->original_facts ||
        financial_event.facts != refund->original_facts ||
        captured.captured.valuation.state != core::PlanValuationState::not_applicable)
        corrupt();

    std::optional<RefundTimerOutcome> timer;
    std::optional<FinancialTimerHoldReason> hold_reason;
    std::vector<MilestoneRefundObservation> milestones;
    std::optional<financial_live::Evidence> live;
    auto p = decode_facts(document(*route, journal), *app, timer, hold_reason, milestones, live);
    const auto amounts = money(*support, *refund, c.payment, p.previous_money);
    if (!amounts || p.accepted_money > amounts->original || !money_matches(p, *amounts) ||
        p.time.has_value() != !absent(*route, time_ordinal) ||
        hold_reason.has_value() != !absent(*route, hold_ref) ||
        hold_reason.has_value() != (timer && timer->disposition == TD::held) ||
        integer(*route, restored) != (timer ? timer->actual.restored : 0))
        corrupt();
    auto hp = projection(1);
    const auto head_position = hp.scalar("position");
    auto head = one(
        s, hp, "FROM main.subathon_financial_payment_heads WHERE payment=? AND support_receipt=?",
        {fs::payment_key(c.payment), encode_receipt_uint64(c.payment.support_receipt.value)});
    if (!head || integer(*head, head_position) < position)
        corrupt();
    std::optional<GroupedRefundEntitlement> previous_time;
    if (previous_position != 0) {
        auto pp = projection(1);
        const auto prior_document = pp.document("document");
        auto previous =
            one(s, pp, "FROM main.subathon_financial_refunds WHERE payment=? AND position=?",
                {fs::payment_key(c.payment), qint64(previous_position)});
        if (!previous)
            corrupt();
        fs::Document prior(document(*previous, prior_document), true);
        (void)prior.exact();
        if (prior.exact() != p.previous_money)
            corrupt();
        (void)prior.exact();
        (void)prior.range(0, 1);
        if (prior.range(0, 1))
            previous_time = prior.time();
    } else if (p.previous_money != 0) {
        corrupt();
    }
    std::optional<FinancialTimerHold> hold;
    const auto additions = time_additions(source.effects);
    if (p.time.has_value() == additions.ordinals.empty())
        corrupt();
    if (p.time) {
        auto &time = *p.time;
        // The bound original determines the only possible list, so the journal does not store it.
        time.additional_ordinals.assign(additions.ordinals.begin() + 1, additions.ordinals.end());
        const auto *effect = find_effect(app->effects, time.request_ordinal);
        if (time.expected_basis_position != previous_position ||
            (previous_time
                 ? !same(previous_time->original.operation, time.original.operation) ||
                       previous_time->original.request_ordinal != time.original.request_ordinal ||
                       time.previous != previous_time->cumulative
                 : previous_position != 0 || time.previous != RefundTimeAllocation{}) ||
            !selects(time, additions, c.original) ||
            integer(*route, time_ordinal) != time.request_ordinal || !effect ||
            !effect->deficit_policy ||
            !time_matches(time, time_entitlement(*amounts, additions, time.previous)) ||
            !validate_timer_effect(time, *timer, app->advanced_before.timer,
                                   *effect->deficit_policy) ||
            (live && live->policy != *effect->deficit_policy) ||
            effect->requested_units != time.main_request ||
            effect->components[0].units != -timer->actual.main_removed ||
            effect->components[1].units !=
                core::Exact(timer->actual.restored) + timer->actual.deficit_debt ||
            effect->components[2].units != -timer->actual.unapplied_main)
            corrupt();
        if (hold_reason) {
            const auto held_ref = reference(*route, hold_ref);
            if (held_ref != generated_ref(key, "financial-hold"))
                corrupt();
            hold = FinancialTimerHold{
                {held_ref, "v1"}, c.contribution, c.payment, position, key, time, *hold_reason};
        }
    }
    const auto actual = timer ? timer->actual : RefundTimerActual{};
    if (live) {
        if (app->after.token != generated_ref(key, "financial-state") ||
            (app->advanced_before.token != app->persisted_head.token &&
             app->advanced_before.token != generated_ref(key, "financial-observation")))
            corrupt();
        financial_live::validate(*live, app->persisted_head, app->advanced_before, app->after,
                                 actual, app->transitions);
    } else {
        auto numeric_only = app->advanced_before.timer;
        numeric_only.main_remaining_ms -= actual.main_removed;
        if (!same_timer(numeric_only, app->after.timer))
            corrupt();
    }
    for (const auto &link : p.components) {
        if (link.expected_prior_position != previous_position)
            corrupt();
        const auto *effect = find_effect(source.effects, link.original.request_ordinal);
        if (!effect || !same(link.original.operation, c.original) ||
            effect->components.size() != 1 ||
            effect->components.front().kind != link.original.component_kind ||
            !component_matches(link, core::calculate_refund_entitlement(
                                         *amounts, effect->unit, effect->components.front().units,
                                         link.expected_prior_cumulative)))
            corrupt();
    }
    const bool edits =
        !milestones.empty() && milestone_sql::catalog(s) == milestone_sql::Catalog::edits;
    const auto before_score = edits ? milestone_edit_sql::total_score(app->advanced_before) : 0;
    const auto after_score = edits ? milestone_edit_sql::total_score(app->after) : 0;
    std::set<std::string_view> seen;
    for (const auto &m : milestones) {
        const auto edit =
            edits ? milestone_edit_sql::occurrence(s, blob(m.occurrence.ref), true) : std::nullopt;
        if (edits && (m.score_before_micro_points != before_score ||
                      m.score_after_micro_points != after_score ||
                      m.refund_ref != key.operation_ref || !seen.insert(m.occurrence.ref).second ||
                      (edit && edit->edit.track.installation_ref != principal.installation_ref)))
            corrupt();
        const QString table = edit ? "main.subathon_milestone_edit_refund_decisions"
                                   : "main.subathon_milestone_refund_decisions";
        auto sp = projection(4);
        const auto score_before = sp.scalar("score_before_micro_points");
        const auto score_after = sp.scalar("score_after_micro_points");
        const auto current_target = sp.scalar("current_target_micro_points");
        const auto policy = sp.scalar("policy");
        auto saved = one(s, sp, "FROM " + table + " WHERE occurrence_ref=? AND refund_ref=?",
                         {blob(m.occurrence.ref), blob(m.refund_ref)});
        if (!saved || integer(*saved, score_before) != m.score_before_micro_points ||
            integer(*saved, score_after) != m.score_after_micro_points ||
            integer(*saved, current_target) != m.current_target_micro_points ||
            integer(*saved, policy) != int(m.policy))
            corrupt();
        const SqliteMilestoneGroupDecisions decisions(s);
        (void)decisions.pending_disposition(m.occurrence);
        if (edits && !decisions.refund_audit(m.occurrence, m.refund_ref))
            corrupt();
        if (!edit)
            verify_milestone_jobs(s, m.occurrence);
    }
    FinancialRefundCommand command{key,
                                   receipt,
                                   c,
                                   app->intent.plan,
                                   previous_position,
                                   app->intent.expected_state_token,
                                   *app->intent.expected_contribution_state,
                                   principal,
                                   app->audit};
    return FinancialRefundRecord{std::move(command),
                                 std::move(*refund),
                                 std::move(*support),
                                 std::move(original->source.selected),
                                 std::move(application->source.selected),
                                 position,
                                 std::move(p),
                                 std::move(*app),
                                 std::move(timer),
                                 std::move(hold),
                                 std::move(milestones)};
}

std::optional<FinancialTimerResolution> read_resolution(const SqliteWorkSession &s,
                                                        const ApplicationOperationKey &key) {
    auto rp = projection(5);
    const auto hold_cell = rp.ref("hold_ref");
    const auto before_token = rp.ref("before_token");
    const auto advanced_token = rp.ref("advanced_token");
    const auto after_token = rp.ref("after_token");
    const auto journal = rp.document("document");
    auto route = one(s, rp, "FROM main.subathon_financial_resolutions WHERE " + QString(key_filter),
                     fs::operation_values(key));
    if (!route)
        return {};
    const auto hold_ref = reference(*route, hold_cell);
    auto sp = projection(2);
    const auto source_key = key_entries(sp);
    auto source =
        one(s, sp, "FROM main.subathon_financial_refunds WHERE hold_ref=?", {blob(hold_ref)});
    if (!source)
        corrupt();
    auto refund = read_refund(s, row_key(*source, source_key));
    if (!refund || !refund->hold)
        corrupt();
    fs::Document data(document(*route, journal), true);
    auto command = read_timer_command(key, data.bytes());
    const auto timer = data.timer();
    const auto policy = Policy(data.range(0, 2));
    auto transitions = data.transitions();
    const auto live = financial_live::read_evidence(data);
    data.finish();
    Access access(s, {});
    auto before = access.state(reference(*route, before_token));
    auto advanced = access.state(reference(*route, advanced_token));
    auto after = access.state(reference(*route, after_token));
    if (std::ranges::count_if(command.expected_active,
                              [&](const auto &loc) { return same(loc, command.origin); }) != 1 ||
        !same(command.origin, refund->hold->locator) || command.payment != refund->hold->payment ||
        command.expected_state_token != before.token ||
        after.token != generated_ref(key, "financial-state") ||
        !access.head_relation(before, advanced, "financial timer observation") ||
        (command.override_policy && *command.override_policy != policy) ||
        timer.disposition == TD::held ||
        (timer.disposition == TD::applied && !command.override_policy &&
         refund->hold->time.main_request < -advanced.timer.main_remaining_ms) ||
        !validate_timer_effect(refund->hold->time, timer, advanced.timer, policy))
        corrupt();
    if (live) {
        if ((advanced.token != before.token &&
             advanced.token != generated_ref(key, "financial-observation")) ||
            command.override_policy.value_or(live->policy) != policy)
            corrupt();
        financial_live::validate(*live, before, advanced, after, timer.actual, transitions, false);
    } else {
        auto actual_after = advanced;
        actual_after.token = after.token;
        apply_timer(actual_after, timer.actual);
        if (!bundle_detail::same_state(actual_after, after))
            corrupt();
    }
    ApplicationHoldVersion closed{{hold_ref, "v2"},
                                  2,
                                  command.origin.version_ref,
                                  ApplicationHoldState::resolved,
                                  generated_ref(key, "financial-close"),
                                  {}};
    auto audit = command.audit;
    return FinancialTimerResolution{std::move(command),     std::move(*refund->hold),
                                    std::move(closed),      std::move(before),
                                    std::move(after),       timer,
                                    std::move(transitions), std::move(audit)};
}

std::vector<FinancialTimerHold> active_financial(const SqliteWorkSession &s,
                                                 const ApplicationHoldSubject &subject) {
    const auto *cid = std::get_if<core::ContributionId>(&subject.id);
    if (!cid)
        return {};
    auto cp = projection(4);
    const auto refund_key = key_entries(cp, "f.");
    const auto resolution_key = key_entries(cp, "r.");
    const auto rows = s.execute(
        cp.select((fs::hold_candidates_for_subject + " ORDER BY f.hold_ref LIMIT ?").trimmed(),
                  {encode_plan_revision_uint64(cid->value), fs::collection_limit + 1}));
    if (rows.size() > fs::collection_limit)
        throw SqliteBundleStorageFailure(Reason::result_limit);
    std::vector<FinancialTimerHold> result;
    for (const auto &row : rows) {
        const auto key = row_key(row, refund_key);
        if (!absent(row, resolution_key.scope) || !absent(row, resolution_key.ref)) {
            // The legacy writer carries the same envelope across a resolution.
            // A rebound envelope requires validation regardless of the tag.
            const auto closure = read_resolution(s, row_key(row, resolution_key));
            if (!closure || closure->held.subject != *cid ||
                !same(closure->held.refund_operation, key))
                corrupt();
            continue;
        }
        const auto record = read_refund(s, key);
        if (!record || !record->hold || record->hold->subject != *cid)
            corrupt();
        result.push_back(*record->hold);
    }
    return result;
}

struct PaymentHead {
    Number position{};
    core::Exact accepted{};
    std::optional<FinancialRefundRecord> latest{}; // the refund at this position, fully checked
};
std::optional<PaymentHead> payment_head(const SqliteWorkSession &s,
                                        const FinancialPaymentKey &payment) {
    const auto key = fs::payment_key(payment);
    const auto support = encode_receipt_uint64(payment.support_receipt.value);
    auto hp = projection(3);
    const auto head_payment = hp.document("payment");
    const auto head_position = hp.scalar("position");
    const auto head_support = hp.bytes("support_receipt");
    auto head = one(s, hp,
                    "FROM main.subathon_financial_payment_heads WHERE payment=? OR "
                    "support_receipt=? LIMIT 1",
                    {key, support});
    auto lp = projection(3);
    const auto last_key = key_entries(lp);
    const auto last_position = lp.scalar("position");
    auto last = one(s, lp,
                    "FROM main.subathon_financial_refunds WHERE payment=? ORDER BY position DESC "
                    "LIMIT 1",
                    {key});
    if (!head) {
        if (last)
            corrupt();
        return PaymentHead{};
    }
    if (document(*head, head_payment) != key || bytes_of(*head, head_support) != support) {
        // Another selector, unless this payment's own journal contradicts its head.
        if (last && !read_refund(s, row_key(*last, last_key)))
            corrupt();
        return {};
    }
    if (!last || integer(*last, last_position) != integer(*head, head_position))
        corrupt();
    auto latest = read_refund(s, row_key(*last, last_key));
    if (!latest || latest->command.correlation->payment != payment ||
        latest->payment_position != integer(*head, head_position))
        corrupt();
    PaymentHead result{latest->payment_position, latest->entitlement.accepted_money};
    result.latest = std::move(latest);
    return result;
}

std::vector<ApplicationHoldVersionLocator>
combined_active(const SqliteWorkSession &s, const ApplicationHoldSubject &subject,
                const std::vector<FinancialTimerHold> &financial,
                const review_detail::LinkedReviewReads *review = nullptr) {
    const auto loaded =
        review ? ApplicationHoldActiveSet{} : SqliteApplicationHoldStore(s).active(subject);
    const auto ordinary = review ? review->ordinary : std::span(loaded.holds);
    if (ordinary.size() + financial.size() > size_t(fs::collection_limit))
        throw SqliteBundleStorageFailure(Reason::result_limit);
    std::vector<ApplicationHoldVersionLocator> result;
    for (const auto &hold : ordinary)
        result.push_back(hold.current_version.locator);
    for (const auto &hold : financial)
        result.push_back(hold.locator);
    std::ranges::sort(result, [](const auto &a, const auto &b) {
        return bundle_detail::raw_less(a.hold_ref, b.hold_ref);
    });
    if (std::adjacent_find(result.begin(), result.end(), [](const auto &a, const auto &b) {
            return a.hold_ref == b.hold_ref;
        }) != result.end())
        corrupt();
    return result;
}

struct BasisHead {
    Number position{};
    std::optional<ApplicationOperationKey> last;
};
BasisHead basis_head(const SqliteWorkSession &s, const ApplicationOriginalComponent &basis) {
    auto bp = projection(3);
    const auto basis_position = bp.scalar("position");
    const auto basis_key = key_entries(bp);
    auto head = one(s, bp, "FROM main.subathon_financial_bases WHERE " + QString(basis_filter),
                    basis_values(basis));
    if (!head)
        return {};
    const auto position = integer(*head, basis_position);
    if (position < 1)
        corrupt();
    return {position, row_key(*head, basis_key)};
}

bool valid_audit(const ApplicationAudit &audit) {
    return audit.actor_ref && valid_ref(*audit.actor_ref) && audit.decision_ref &&
           valid_ref(*audit.decision_ref) && audit.reason && !audit.reason->empty() &&
           audit.reason->size() <= size_t(fs::document_limit) &&
           bundle_detail::valid_envelope(audit.envelope, {});
}
bool valid_principal(const ApplicationPrincipalBinding &principal) {
    return bundle_detail::enum_in(principal.kind, 1) && valid_ref(principal.installation_ref) &&
           valid_ref(principal.principal_ref);
}
bool valid_payment(const FinancialPaymentKey &key) {
    return key.support_receipt.value && valid_ref(key.origin.provider) &&
           valid_ref(key.origin.source_account) && valid_ref(key.payment.identifier_namespace) &&
           valid_ref(key.payment.opaque_id);
}
bool valid_key(const ApplicationOperationKey &key) {
    return valid_ref(key.operation_scope) && valid_ref(key.operation_ref);
}
bool valid_command(const FinancialRefundCommand &cmd) {
    if (!cmd.correlation)
        return false;
    const auto &c = *cmd.correlation;
    return valid_key(cmd.operation) && cmd.receipt.value && cmd.financial_plan.revision == 1 &&
           valid_ref(cmd.financial_plan.plan_ref) && cmd.expected_payment_position >= 0 &&
           valid_ref(cmd.expected_state_token) && valid_principal(cmd.principal) &&
           valid_audit(cmd.audit) && valid_payment(c.payment) && valid_key(c.original) &&
           c.original_plan.revision && valid_ref(c.original_plan.plan_ref) &&
           valid_ref(c.refund.identifier_namespace) && valid_ref(c.refund.opaque_id) &&
           valid_ref(c.evidence_ref);
}
bool valid_command(const FinancialTimerCommand &cmd) {
    return valid_key(cmd.operation) && valid_payment(cmd.payment) &&
           valid_ref(cmd.origin.hold_ref) && valid_ref(cmd.origin.version_ref) &&
           valid_ref(cmd.expected_state_token) && valid_principal(cmd.principal) &&
           valid_audit(cmd.audit) && cmd.expected_active.size() <= size_t(fs::collection_limit) &&
           std::ranges::all_of(
               cmd.expected_active,
               [](const auto &v) { return valid_ref(v.hold_ref) && valid_ref(v.version_ref); }) &&
           (!cmd.override_policy || *cmd.override_policy == Policy::StopAtZero ||
            *cmd.override_policy == Policy::CarryTimeDebt);
}

template <class Work> auto guarded(const SqliteWorkSession &s, Work work) {
    try {
        return work();
    } catch (const SqliteWorkFailure &) {
        throw;
    } catch (...) {
        if (const auto error = s.cleanup(); error != WorkError::none)
            throw SqliteWorkFailure(error);
        throw;
    }
}

struct Requests {
    std::vector<core::RequestedEffect> capture;
    std::vector<ApplicationEffect> effects;
};
void add_request(Requests &out, const core::CapturedPlanRevision &original, Number ordinal,
                 Number source_ordinal, ApplicationEffect effect) {
    auto request = original.captured.requested_effects.at(size_t(source_ordinal - 1));
    request.requires_historical_valuation = false;
    request.exact_requested_units = effect.requested_units;
    request.requested_units = effect.requested_units;
    request.calculation_explanation = "Finalized financial refund increment";
    effect.request_ordinal = ordinal;
    effect.unit = request.unit;
    effect.exact_requested_units = request.exact_requested_units;
    effect.application_explanation = request.calculation_explanation;
    out.capture.push_back(std::move(request));
    out.effects.push_back(std::move(effect));
}

D validate_bases(const SqliteWorkSession &s, Access &access, const FinancialEntitlement &p,
                 const core::RefundAmounts &amounts, const VerifiedRefundCorrelation &correlation,
                 const Access::Fixed &original, const PaymentHead &payment) {
    const auto &source = original.record;
    const auto payment_position = payment.position;
    if (p.components.size() >= size_t(fs::collection_limit))
        return D::invalid_financial_input;
    std::set<std::tuple<Number, CK>> selected;
    if (p.time) {
        const auto &t = *p.time;
        const auto additions = time_additions(source.effects);
        if (t.expected_basis_position < 0 || !selects(t, additions, correlation.original))
            return D::invalid_financial_input;
        // Every addition has its own head. Refunds advance all of them together.
        BasisHead head;
        for (const auto ordinal : additions.ordinals) {
            const ApplicationOriginalComponent basis{correlation.original, ordinal, CK::main_delta};
            auto hp = projection(1);
            hp.scalar("basis_position");
            if (one(s, hp,
                    "FROM main.subathon_app_reversal_heads WHERE "
                    "original_scope=? AND original_operation=? AND original_request_ordinal=? "
                    "AND original_component_kind=?",
                    basis_values(basis)))
                return D::basis_conflict;
            auto own = basis_head(s, basis);
            if (ordinal == additions.ordinals.front())
                head = std::move(own);
            else if (own.position != head.position || bool(own.last) != bool(head.last) ||
                     (own.last && !same(*own.last, *head.last)))
                corrupt();
            selected.emplace(ordinal, CK::main_delta);
        }
        RefundTimeAllocation previous{};
        if (head.last) {
            // Mostly the refund that the payment head has just checked. Nothing was written since.
            const bool checked =
                payment.latest && same(*head.last, payment.latest->command.operation);
            const auto other =
                checked ? std::optional<FinancialRefundRecord>{} : read_refund(s, *head.last);
            const auto &last = checked ? payment.latest : other;
            if (!last || !last->entitlement.time ||
                !same(last->entitlement.time->original.operation, t.original.operation) ||
                last->entitlement.time->original.request_ordinal != t.original.request_ordinal ||
                last->entitlement.time->expected_basis_position != head.position - 1)
                corrupt();
            if (last->command.correlation->payment != correlation.payment)
                return D::basis_conflict;
            previous = last->entitlement.time->cumulative;
        }
        if (t.expected_basis_position != head.position || t.previous != previous)
            return D::stale_basis;
        if (head.position != payment_position)
            return D::basis_conflict;
        if (!time_matches(t, time_entitlement(amounts, additions, previous)))
            return D::invalid_financial_input;
    }
    for (const auto &link : p.components) {
        const auto &o = link.original;
        if (!same(o.operation, correlation.original) || o.request_ordinal < 1 ||
            (o.component_kind != CK::score && o.component_kind != CK::whole_count) ||
            !selected.emplace(o.request_ordinal, o.component_kind).second ||
            link.expected_prior_position < 0 || link.expected_prior_cumulative < 0)
            return D::invalid_financial_input;
        const auto *effect = find_effect(source.effects, o.request_ordinal);
        if (!effect || effect->components.size() != 1 ||
            effect->components.front().kind != o.component_kind ||
            effect->components.front().units < 0)
            return D::invalid_financial_input;
        const auto selected_basis = access.basis_from(original, o, true);
        if (!selected_basis.basis || !selected_basis.basis->target ||
            selected_basis.basis->contribution_original_receipt_id !=
                correlation.payment.support_receipt)
            return D::invalid_financial_input;
        const auto &progress = selected_basis.basis->progress;
        const auto head = basis_head(s, o);
        if (head.position != progress.position ||
            (head.last && (!progress.last || !same(*head.last, progress.last->operation))))
            return D::basis_conflict;
        if (link.expected_prior_position != progress.position ||
            link.expected_prior_cumulative != progress.cumulative)
            return D::stale_basis;
        if (head.position != payment_position)
            return D::basis_conflict;
        if (!component_matches(link, core::calculate_refund_entitlement(
                                         amounts, effect->unit, effect->components.front().units,
                                         progress.cumulative)))
            return D::invalid_financial_input;
    }
    // A payment advances one fraction for every eligible actual credited occurrence.
    for (const auto &effect : source.effects) {
        if (time_credit(&effect)) {
            if (!selected.contains({effect.request_ordinal, CK::main_delta}))
                return D::invalid_financial_input;
        } else if (effect.arithmetic_role == AR::direct && effect.components.front().units >= 0 &&
                   !selected.contains({effect.request_ordinal, effect.components.front().kind})) {
            return D::invalid_financial_input;
        }
    }
    return D::applied;
}

// Moves the balance that this credit went to. False for a missing balance or one out of its range.
bool adjust_target(ApplicationStateSnapshot &state, const ApplicationComponent &component,
                   Number increment) {
    const auto balance = std::ranges::find_if(state.balances, [&](const auto &candidate) {
        return int(candidate.kind) == int(component.kind) &&
               candidate.target_ref == component.target_ref;
    });
    if (balance == state.balances.end())
        return false;
    const core::Exact value = core::Exact(balance->units) + increment;
    if (value < std::numeric_limits<Number>::min() || value > maximum ||
        (component.kind == CK::whole_count && value < 0))
        return false;
    balance->units = value.convert_to<Number>();
    return true;
}

std::optional<Requests> prepare_requests(const FinancialEntitlement &p,
                                         const std::optional<RefundTimerOutcome> &timer,
                                         Policy policy, const RecordedApplicationBundle &source,
                                         const core::CapturedPlanRevision &original,
                                         ApplicationStateSnapshot &after) {
    Requests out;
    const auto count = p.components.size() + size_t(bool(p.time));
    for (size_t i = 0; i < count; ++i) {
        const auto ordinal = static_cast<Number>(i + 1);
        if (p.time && p.time->request_ordinal == ordinal) {
            const auto &actual = timer->actual;
            apply_timer(after, actual);
            const auto debt_delta =
                checked_units(core::Exact(actual.restored) + actual.deficit_debt);
            if (!debt_delta)
                return {};
            ApplicationEffect effect{};
            effect.arithmetic_role = AR::time_reversal;
            effect.requested_units = p.time->main_request;
            effect.deficit_policy = policy;
            effect.deficit_disposition = timer->disposition == TD::held
                                             ? core::TimeReversalDisposition::RequiresReview
                                             : core::TimeReversalDisposition::Applied;
            effect.components = {{CK::main_delta, -actual.main_removed, {}},
                                 {CK::debt_delta, *debt_delta, {}},
                                 {CK::unapplied_time, -actual.unapplied_main, {}}};
            add_request(out, original, ordinal, p.time->original.request_ordinal,
                        std::move(effect));
            continue;
        }
        const auto link =
            std::ranges::find(p.components, ordinal, &ApplicationReversalLink::request_ordinal);
        if (link == p.components.end())
            return {};
        const auto *source_effect = find_effect(source.effects, link->original.request_ordinal);
        if (!source_effect || source_effect->components.size() != 1)
            return {};
        const auto &component = source_effect->components.front();
        if (!adjust_target(after, component, link->requested_increment))
            return {};
        ApplicationEffect effect{};
        effect.requested_units = link->requested_increment;
        effect.components = {{component.kind, link->requested_increment, component.target_ref}};
        add_request(out, original, ordinal, link->original.request_ordinal, std::move(effect));
    }
    return out;
}

using milestone_edit_sql::total_score;

void advance_basis(const SqliteWorkSession &s, const ApplicationOriginalComponent &basis,
                   Number previous, const ApplicationOperationKey &current) {
    auto values = basis_values(basis);
    values.append(qint64(previous + 1));
    values.append(fs::operation_values(current));
    (void)s.execute(
        {"INSERT INTO main.subathon_financial_bases VALUES(?,?,?,?,?,?,?) "
         "ON CONFLICT(original_scope,original_operation,original_ordinal,kind) DO UPDATE "
         "SET position=excluded.position,operation_scope=excluded.operation_scope,"
         "operation_ref=excluded.operation_ref WHERE "
         "subathon_financial_bases.position=excluded.position-1",
         std::move(values)});
    const auto changed = s.execute({"SELECT changes()", {}});
    if (integer(changed.front().front()) != 1)
        corrupt();
}

// The original is the applied, settled and confirmed monetary credit of this support receipt under
// its claimed plan. Acceptance and the balance read share this check.
bool eligible_original(const RecordedApplicationBundle &source,
                       const ApplicationBundleInputs &selected, const core::ReceiptRecord &support,
                       core::ContributionId cid) {
    const auto &contribution = selected.current_contribution->contribution;
    const auto &conditions = contribution.state.conditions;
    const auto &paid = support.original_facts.money;
    return source.intent.kind == ApplicationOperationKind::original &&
           source.intent.receipt_id == support.id && source.intent.contribution_id == cid &&
           same_plan(source.intent.plan, selected.plan) &&
           contribution.original_receipt_id == support.id && contribution.id == cid &&
           conditions.application == core::ContributionApplication::applied &&
           selected.selected_plan.captured.event.facts.money == paid &&
           conditions.valuation.monetary && conditions.valuation.original_money == paid &&
           settlement_met(conditions) &&
           contribution.state.payment_evidence == core::PaymentEvidence::confirmed;
}

FinancialWorkReply accept_refund(const SqliteWorkSession &s, const FinancialRefundCommand &command,
                                 const FinancialEntitlement &p, FinancialRefundAuthority &authority,
                                 EffectSource source_effects) {
    require_catalog(s);
    if (!valid_command(command))
        return refused(D::invalid_financial_input);
    const auto &c = *command.correlation;
    if (!authority.allows(s, FinancialAuthorityUse::accept, command.principal, command.operation,
                          c.payment))
        return refused(D::denied_execution);
    if (auto old = read_refund(s, command.operation)) {
        if (!match_refund(*old, command, p))
            return refused(D::identity_conflict);
        // #1139 H2 replay fence (r5 closure fence), as the H1 replay in resolve_timer: on the
        // routed heads the refund's own root, selected by its key, must echo the retained
        // application and carry the command's typed installation (#834 correction 03) before
        // disclosure.
        clock_closure_fence(s, {}, command.operation, old->application.persisted_head,
                            old->application.after, command.principal.installation_ref);
        if (!authority.allows(s, FinancialAuthorityUse::disclose, command.principal,
                              command.operation, c.payment))
            return refused(D::denied_disclosure);
        return {D::existing, std::move(*old)};
    }

    Access access(s, {});
    const auto identity = fs::operation_values(command.operation);
    auto presence = projection(1);
    presence.ref("operation_ref");
    if (one(s, presence,
            "FROM main.subathon_financial_refunds WHERE receipt_id=? OR economic=? LIMIT 1",
            {encode_receipt_uint64(command.receipt.value), fs::economic_key(c)}) ||
        one(s,
            "SELECT operation_ref FROM main.subathon_financial_resolutions WHERE " +
                QString(key_filter),
            identity) ||
        one(s, presence,
            "FROM main.subathon_app_operations WHERE (" + QString(key_filter) +
                ") OR (operation_kind=1 AND receipt_id=?) LIMIT 1",
            {identity[0], identity[1], encode_receipt_uint64(command.receipt.value)}) ||
        access.plan(command.financial_plan))
        return refused(D::identity_conflict);
    const auto head = payment_head(s, c.payment);
    if (!head)
        return refused(D::identity_conflict);
    if (command.expected_payment_position != head->position)
        return refused(D::stale_payment);
    if (head->position == maximum)
        return refused(D::refused);

    const auto support = read_receipt(s, c.payment.support_receipt);
    const auto refund = read_receipt(s, command.receipt);
    if (!support || !refund)
        return refused(D::invalid_financial_input);
    auto amounts = money(*support, *refund, c.payment, head->accepted);
    if (!amounts)
        return refused(D::invalid_financial_input);
    if (amounts->previously_accepted + amounts->incoming > amounts->original)
        return refused(D::exceeds_original);
    if (!money_matches(p, *amounts))
        return refused(D::invalid_financial_input);

    const auto input = access.inputs(c.original_plan, ApplicationSubjectKind::contribution);
    if (!input.inputs || !input.inputs->current_contribution)
        return refused(D::prerequisite);
    const auto &selected = *input.inputs;
    const auto &current = selected.current_state;
    const auto &contribution = selected.current_contribution->contribution;
    const auto &original = selected.selected_plan;
    if (current.token != command.expected_state_token ||
        contribution.state != command.expected_contribution)
        return refused(D::stale_state);
    if (current.timer.lifecycle == Life::Ready)
        return refused(D::prerequisite);
    // Read and checked once here. Every link of this refund uses it below.
    auto checked = access.fixed(c.original, false);
    if (checked)
        access.complete_record(*checked);
    const auto *source = checked ? &checked->record : nullptr;
    if (!source || !eligible_original(*source, selected, *support, c.contribution))
        return refused(D::invalid_financial_input);

    if (head->position == 0 &&
        contribution.state.conditions.reversal != core::ContributionReversal::none)
        return refused(D::basis_conflict);
    const ApplicationHoldSubject subject{c.contribution};
    const auto active = active_financial(s, subject);
    if (combined_active(s, subject, active).size() != active.size() ||
        std::ranges::any_of(active, [&](const auto &h) { return h.payment != c.payment; }))
        return refused(D::active_hold);
    try {
        const auto validation = validate_bases(s, access, p, *amounts, c, *checked, *head);
        if (validation != D::applied)
            return refused(validation);
    } catch (const std::invalid_argument &) {
        return refused(D::invalid_financial_input);
    } catch (const std::overflow_error &) {
        return refused(D::refused);
    } catch (const std::length_error &) {
        return refused(D::refused);
    }

    if (!authority.allows(s, FinancialAuthorityUse::disclose, command.principal, command.operation,
                          c.payment))
        return refused(D::denied_disclosure);
    auto observation = select_observation(s, current, command.operation, source_effects);
    if (!observation)
        return refused(std::holds_alternative<LiveFinancialRefundInputs *>(source_effects)
                           ? D::unavailable
                           : D::prerequisite);
    const auto policy = observation->policy;
    const auto &advanced = observation->advanced;
    auto after = advanced;
    after.token = generated_ref(command.operation, "financial-state");
    std::optional<RefundTimerOutcome> timer;
    std::optional<FinancialTimerHoldReason> hold;
    if (p.time) {
        const auto &time = *p.time;
        if (advanced.timer.lifecycle == Life::Finished)
            timer = RefundTimerOutcome{TD::finished, unapplied(time)};
        else if (!active.empty() && (time.main_request || time.restoration_request))
            hold = FinancialTimerHoldReason::prior_request;
        else if (-time.main_request > advanced.timer.main_remaining_ms &&
                 policy == Policy::RequireReview)
            hold = FinancialTimerHoldReason::deficit;
        else {
            try {
                timer = RefundTimerOutcome{
                    TD::applied, propose_timer_effect(s, time, *observation, policy, source_effects)};
            } catch (const std::overflow_error &) {
                if (!observation->live)
                    throw;
                return refused(D::refused);
            }
        }
        if (hold)
            timer = RefundTimerOutcome{TD::held, unapplied(time)};
        if (!validate_timer_effect(time, *timer, advanced.timer, policy))
            return refused(D::invalid_financial_input);
    }

    std::optional<Requests> requests;
    Number score_before, score_after;
    try {
        requests = prepare_requests(p, timer, policy, *source, original, after);
        if (!requests)
            return refused(D::invalid_financial_input);
        finish_live_state(after, timer ? timer->actual : RefundTimerActual{}, *observation);
        score_before = total_score(advanced);
        score_after = total_score(after);
    } catch (const std::overflow_error &) {
        return refused(D::refused);
    }
    auto event = original.captured.event;
    event.event_ref = generated_ref(command.operation, "financial-event");
    event.parent_event_ref = original.captured.event.event_ref;
    event.receipt_id = refund->id;
    event.identity = refund->identity;
    event.facts = refund->original_facts;
    event.arrival = refund->original_arrival;
    core::CapturedPlanRevision capture{
        1,
        {},
        {std::move(event),
         contribution.state,
         {core::PlanValuationState::not_applicable, {}, std::nullopt},
         std::move(requests->capture)},
        original.rules,
        original.modifiers,
        {}};

    const auto result_ref = generated_ref(command.operation, "financial-refund");
    PreparedApplicationBundle bundle{
        {command.operation,
         ApplicationOperationKind::reversal,
         ApplicationSubjectKind::contribution,
         command.receipt,
         c.contribution,
         command.financial_plan,
         command.expected_state_token,
         command.expected_contribution,
         {refund_format, refund_identity(command)},
         result_ref},
        advanced,
        after,
        advanced.token == current.token ? "" : "Financial refund clock observation",
        std::move(requests->effects),
        {},
        observation->transitions,
        p.components,
        {refund_format, QByteArrayLiteral("accepted")},
        command.audit};
    const auto grouped = p.time ? std::optional{bundle_detail::GroupedTimeEffect{
                                      p.time->request_ordinal, timer->actual.restored}}
                                : std::nullopt;
    try {
        bundle_detail::validate_bundle(bundle, {}, grouped);
    } catch (const SqliteBundleInputFailure &) {
        return refused(D::invalid_financial_input);
    }
    if (const auto *live = evidence(*observation))
        financial_live::validate(*live, current, advanced, after,
                                 timer ? timer->actual : RefundTimerActual{}, bundle.transitions);
    std::vector<FinancialMilestoneTarget> targets;
    if (observation->live) {
        auto crossings = financial_live::milestone_crossings(
            s, *observation->live, command.principal, current.configuration_ref,
            score_before, score_after);
        if (!crossings)
            return refused(D::unavailable);
        targets = std::move(*crossings);
    } else if (score_after < score_before) {
        targets = std::get<FinancialRefundEffectPort *>(source_effects)->milestones(s);
    }
    if (targets.size() > size_t(fs::collection_limit))
        return refused(D::invalid_financial_input);

    // Resolve all targets before staging so an unavailable definition can be
    // returned without retaining any part of the refund.
    std::vector<MilestoneRefundObservation> selected_milestones;
    std::set<std::string> seen;
    bool interruptions = false;
    const bool edits = !observation->live && !targets.empty() &&
                       milestone_sql::catalog(s, &interruptions) == milestone_sql::Catalog::edits;
    const SqliteMilestoneGroupDecisions decisions(s);
    for (const auto &target : targets) {
        if (!seen.insert(target.occurrence.ref).second)
            corrupt();
        if (observation->live) {
            const auto pending = decisions.pending_disposition(target.occurrence);
            if (pending == MilestonePendingDisposition::absent_or_released ||
                pending == MilestonePendingDisposition::skipped)
                continue;
        }
        const auto selected_target =
            edits ? milestone_edit_sql::current_target(s, target.occurrence,
                                                       command.principal.installation_ref,
                                                       interruptions)
                  : milestone_edit_sql::RefundTarget{target.target};
        if (std::holds_alternative<milestone_edit_sql::UnavailableRefundTarget>(selected_target))
            return refused(D::unavailable);
        if (const auto *value = std::get_if<qint64>(&selected_target))
            selected_milestones.push_back({target.occurrence, command.operation.operation_ref,
                                           score_before, score_after, *value, target.policy});
    }

    // #949 H2: on a slotted routed store the stage checks the clock slot before its writes and
    // hands the follow back after its head CAS, whose witness is taken at once. The follow
    // completes after the refund row, which its same-session readback needs (R949T2-1).
    const auto staged_capture =
        SqliteApplicationPlanStore(s).retain_initial(command.financial_plan.plan_ref, capture);
    std::optional<bundle_access::ClockFollow> follow;
    access.borrowed_original_ = &*checked; // for the stage and the follow
    if (staged_capture != SqlitePlanInitialDisposition::inserted ||
        access.stage(bundle, true, &follow).disposition != SD::staged)
        corrupt();
    std::optional<bundle_access::ClockWitness> head_changes;
    if (follow)
        head_changes = bundle_access::clock_changes(s);

    const auto position = head->position + 1;
    const auto hold_ref = hold ? generated_ref(command.operation, "financial-hold") : std::string{};
    if (hold && SqliteApplicationHoldStore(s).find(hold_ref))
        corrupt();
    std::vector<MilestoneRefundObservation> milestones;
    for (auto &milestone : selected_milestones) {
        // An unresolved review remains separate from application holds.
        if (decisions.refund_audit(milestone.occurrence, milestone.refund_ref))
            corrupt();
        decisions.observe_refund(milestone);
        if (decisions.refund_audit(milestone.occurrence, milestone.refund_ref))
            milestones.push_back(std::move(milestone));
    }

    const auto payment = fs::payment_key(c.payment);
    (void)s.execute(
        {"INSERT INTO main.subathon_financial_refunds VALUES(?,?,?,?,?,?,?,?,?,?,?)",
         {identity[0], identity[1], payment, qint64(position),
          encode_receipt_uint64(command.receipt.value), fs::economic_key(c),
          encode_plan_revision_uint64(c.contribution.value),
          grouped ? QVariant(qint64(grouped->ordinal)) : QVariant{},
          qint64(grouped ? grouped->restored : 0), hold ? QVariant(blob(hold_ref)) : QVariant{},
          refund_facts(p, timer, hold, milestones, evidence(*observation))}});
    (void)s.execute(
        {"INSERT INTO main.subathon_financial_payment_heads VALUES(?,?,?) "
         "ON CONFLICT(payment) DO UPDATE SET position=excluded.position WHERE "
         "subathon_financial_payment_heads.position=excluded.position-1",
         {payment, encode_receipt_uint64(c.payment.support_receipt.value), qint64(position)}});
    if (integer(s.execute({"SELECT changes()", {}}).front().front()) != 1)
        corrupt();
    if (p.time) {
        auto basis = p.time->original;
        advance_basis(s, basis, p.time->expected_basis_position, command.operation);
        for (const auto ordinal : p.time->additional_ordinals) {
            basis.request_ordinal = ordinal;
            advance_basis(s, basis, p.time->expected_basis_position, command.operation);
        }
    }
    for (const auto &link : p.components)
        advance_basis(s, link.original, link.expected_prior_position, command.operation);
    if (follow) {
        auto done = bundle_access::clock_follow(access, *follow, bundle, std::move(*head_changes));
        // #834 correction 03 (as application_service.cpp's fresh applied record): the new root's
        // installation is the command's typed one.
        clock_closure_fence(s, {}, done.readback.closure, command.principal.installation_ref);
#ifdef SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS
        // Acceptance-only (#949 H2-r, advisor 949.3): the readback the follow just completed.
        detail::record_clock_financial_readback({command.operation,
                                                 done.readback.joined.rows.front(),
                                                 std::move(done.readback.closure)});
#else
        (void)done;
#endif
    }

    access.borrowed_original_ = nullptr;

    // Reads the refund and its original again.
    auto saved = read_refund(s, command.operation);
    if (!saved)
        corrupt();
    return {D::applied, std::move(*saved)};
}

FinancialWorkReply resolve_timer(const SqliteWorkSession &s, const FinancialTimerCommand &c,
                                 FinancialRefundAuthority &authority,
                                 EffectSource source_effects) {
    require_catalog(s);
    if (!valid_command(c))
        return refused(D::invalid_financial_input);
    if (!authority.allows(s, FinancialAuthorityUse::continue_timer, c.principal, c.operation,
                          c.payment) ||
        (c.override_policy && !authority.allows(s, FinancialAuthorityUse::override_timer,
                                                c.principal, c.operation, c.payment)))
        return refused(D::denied_execution);
    if (auto old = read_resolution(s, c.operation)) {
        if (time_identity(c) != time_identity(old->command))
            return refused(D::identity_conflict);
        // #949 H1 replay fence (r5 closure fence): on the routed heads the resolution's own
        // root, selected by its key, must echo the retained result and carry the command's
        // typed installation (#834 correction 03) before disclosure.
        clock_closure_fence(s, {}, c.operation, old->before, old->after,
                            c.principal.installation_ref);
        if (!authority.allows(s, FinancialAuthorityUse::disclose, c.principal, c.operation,
                              c.payment))
            return refused(D::denied_disclosure);
        return {D::existing, std::move(*old)};
    }
    const auto identity = fs::operation_values(c.operation);
    if (one(s,
            "SELECT operation_ref FROM main.subathon_app_operations WHERE " + QString(key_filter),
            identity))
        return refused(D::identity_conflict);

    auto op = projection(1);
    const auto origin_subject = op.bytes("subject");
    auto origin = one(s, op, "FROM main.subathon_financial_refunds WHERE hold_ref=?",
                      {blob(c.origin.hold_ref)});
    if (!origin)
        return refused(D::stale_hold);
    const auto cid =
        core::ContributionId{decode_plan_revision_uint64(bytes_of(*origin, origin_subject))};
    const ApplicationHoldSubject subject{cid};
    const auto holds = active_financial(s, subject);
    const auto at =
        std::ranges::find_if(holds, [&](const auto &h) { return same(h.locator, c.origin); });
    if (at == holds.end() || at->payment != c.payment)
        return refused(D::stale_hold);
    const auto active = combined_active(s, subject, holds);
    if (!same(active, c.expected_active))
        return refused(D::stale_hold);
    if (active.size() != holds.size() ||
        std::ranges::any_of(holds, [&](const auto &h) { return h.payment != c.payment; }))
        return refused(D::active_hold);
    if (std::ranges::any_of(
            holds, [&](const auto &h) { return h.payment_position < at->payment_position; }))
        return refused(D::out_of_order);

    Access access(s, {});
    const auto current = access.current();
    if (!current || current->token != c.expected_state_token)
        return refused(D::stale_state);
    if (current->timer.lifecycle == Life::Ready)
        return refused(D::prerequisite);
    if (!authority.allows(s, FinancialAuthorityUse::disclose, c.principal, c.operation, c.payment))
        return refused(D::denied_disclosure);
    auto observation = select_observation(s, *current, c.operation, source_effects);
    if (!observation)
        return refused(std::holds_alternative<LiveFinancialRefundInputs *>(source_effects)
                           ? D::unavailable
                           : D::prerequisite);
    const auto policy = c.override_policy.value_or(observation->policy);
    const auto &advanced = observation->advanced;
    auto after = advanced;
    after.token = generated_ref(c.operation, "financial-state");
    const auto &time = at->time;
    const bool finished = advanced.timer.lifecycle == Life::Finished;
    if (!finished && !c.override_policy && time.main_request < -advanced.timer.main_remaining_ms)
        return refused(D::deficit);
    RefundTimerOutcome outcome{TD::finished, unapplied(time)};
    try {
        if (!finished)
            outcome = {TD::applied,
                       propose_timer_effect(s, time, *observation, policy, source_effects)};
    } catch (const std::overflow_error &) {
        if (!observation->live)
            throw;
        return refused(D::refused);
    }
    if (!validate_timer_effect(time, outcome, advanced.timer, policy))
        return refused(D::invalid_financial_input);
    try {
        apply_timer(after, outcome.actual);
        finish_live_state(after, outcome.actual, *observation);
    } catch (const std::overflow_error &) {
        return refused(D::refused);
    }

    bundle_detail::validate_state_shape(advanced, {});
    bundle_detail::validate_state_shape(after, {});
    if (const auto *live = evidence(*observation))
        financial_live::validate(*live, *current, advanced, after, outcome.actual,
                                 observation->transitions, false);
    // #949 H1: the clock slot is selected and checked before any write; drift, a missing root
    // or exhausted counters fail the unit here (r5).
    const auto follow = clock_follow_basis(access, *current, c.operation, after);
    fs::Document doc(observation->live ? 2 : 1);
    doc.bytes(time_identity(c));
    doc.timer(outcome);
    doc.range(int(policy), 2);
    doc.transitions(observation->transitions);
    if (observation->live)
        financial_live::write_evidence(doc, observation->live->evidence);
    const auto payload = doc.finish();
    std::vector<SqlStatement> writes;
    if (advanced.token != current->token)
        access.prepare_state(writes, advanced);
    access.prepare_state(writes, after);
    writes.push_back({"INSERT INTO main.subathon_financial_resolutions VALUES(?,?,?,?,?,?,?)",
                      {identity[0], identity[1], blob(c.origin.hold_ref), blob(current->token),
                       blob(advanced.token), blob(after.token), payload}});
    writes.push_back({"UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?",
                      {blob(after.token), blob(current->token)}});
    access.write(std::move(writes));
    std::optional<FinancialTimerResolution> saved;
    const auto read_back = [&] {
        saved = read_resolution(s, c.operation);
        return saved.has_value();
    };
    if (follow) {
        // The head witness, root, slot and joined readback, then this resolution read back in
        // the same session: exactly the staged one (command identity, timer outcome, the head
        // it moved from and the state it moved to). Then the new root's installation is the
        // command's typed one (#834 correction 03).
        (void)clock_follow(access, *follow, [&] {
            return read_back() && time_identity(saved->command) == time_identity(c) &&
                   saved->timer == outcome && bundle_detail::same_state(saved->before, *current) &&
                   bundle_detail::same_state(saved->after, after);
        });
        clock_closure_fence(s, {}, c.operation, *current, after, c.principal.installation_ref);
    } else {
        if (integer(s.execute({"SELECT changes()", {}}).front().front()) != 1)
            corrupt();
        (void)read_back();
    }
    if (!saved)
        corrupt();
    return {D::resolved, std::move(*saved)};
}

FinancialWorkReply ordinary_resolution(const SqliteWorkSession &s,
                                       const ApplicationHoldResolutionBatch &batch,
                                       const review_detail::LinkedReviewReads *review = nullptr) {
    require_catalog(s);
    if (!batch.application || batch.entries.empty() ||
        std::ranges::any_of(batch.entries, [](const auto &e) { return bool(e.replacement); }))
        return refused(D::refused);
    const auto financial = active_financial(s, batch.subject);
    const auto active = combined_active(s, batch.subject, financial, review);
    if (!same(active, batch.expected_active))
        return refused(D::stale_hold);

    auto ordinary = batch;
    std::erase_if(ordinary.expected_active, [&](const auto &locator) {
        return std::ranges::any_of(financial,
                                   [&](const auto &hold) { return same(hold.locator, locator); });
    });
    if (ordinary.entries.size() != ordinary.expected_active.size() ||
        !std::equal(ordinary.entries.begin(), ordinary.entries.end(),
                    ordinary.expected_active.begin(), [](const auto &entry, const auto &locator) {
                        return entry.hold_ref == locator.hold_ref &&
                               entry.expected_version_ref == locator.version_ref;
                    }))
        return refused(D::refused);
    const auto result = stage_checked_ordinary_resolution(s, ordinary, review);
    if (result.outcome)
        return {D::ordinary_resolved, *result.outcome};
    if (result.disposition == SqliteHoldMutationDisposition::stale_active_set ||
        result.disposition == SqliteHoldMutationDisposition::stale_version)
        return refused(D::stale_hold);
    return refused(D::refused);
}

// The support receipt's positive amount if the receipt is exactly this payment's.
std::optional<core::Exact> paid_amount(const core::ReceiptRecord &support,
                                       const FinancialPaymentKey &payment,
                                       const core::ReceiptMoney &money) {
    const auto &facts = support.original_facts;
    if (support.identity.origin != payment.origin || facts.payment_reference != payment.payment ||
        facts.money != money || money.currency.empty())
        return {};
    try {
        const auto amount = core::parse_decimal(money.original_decimal);
        if (amount.value() > 0)
            return amount.value();
    } catch (const std::invalid_argument &) {
    } catch (const std::length_error &) {
    }
    return {};
}

// Every original occurrence must have advanced with exactly the payment's refunds. Requests are
// cumulative, so the last refund carries them. No value means an ordinary reversal. `reached`
// becomes the number of milestones that the track has reached, for recordable().
std::optional<FinancialPaymentBalance>
checked_progress(const SqliteWorkSession &s, Access &access,
                 const RecordedApplicationBundle &source,
                 const std::vector<FinancialRefundRecord> &refunds, Number &reached) {
    const auto &original = source.intent.operation;
    const auto *last = refunds.empty() ? nullptr : &refunds.back();
    FinancialPaymentBalance result{};
    result.position = last ? last->payment_position : 0;
    const auto check_head = [&](const ApplicationOriginalComponent &basis) {
        const auto head = basis_head(s, basis);
        if (head.position != result.position || head.last.has_value() != bool(last) ||
            (last && !same(*head.last, last->command.operation)))
            corrupt();
    };
    // An ordinary Main reversal (kind 0) of any time addition has a head and links. It excludes a
    // balance.
    const QString exists = "EXISTS(SELECT 1 FROM main.%1 WHERE original_scope=? AND "
                           "original_operation=? AND original_component_kind=0)";
    auto values = fs::operation_values(original);
    values.append(fs::operation_values(original));
    // The same count as milestone_achieved_count(), whose library this one cannot link. It shares
    // this statement, because the budget of recordable() has no room for another one.
    values.append({qint64(milestone_achieved_stem.size()), blob(milestone_achieved_stem)});
    const auto rows = s.execute({"SELECT " + exists.arg("subathon_app_reversal_heads") + "+" +
                                     exists.arg("subathon_app_reversals") +
                                     ",(SELECT count(*) FROM main.subathon_milestone_groups WHERE "
                                     "substr(occurrence_ref,1,?)=?)",
                                 std::move(values)});
    reached = integer(rows.front().back());
    const auto ordinary = integer(rows.front().front());
    if (ordinary == 1 || (ordinary && last))
        corrupt();
    if (ordinary)
        return {};
    const auto additions = time_additions(source.effects);
    for (const auto ordinal : additions.ordinals)
        check_head({original, ordinal, CK::main_delta});
    if (!additions.ordinals.empty())
        result.time = last ? last->entitlement.time.value().cumulative : RefundTimeAllocation{};
    for (const auto &effect : source.effects) {
        if (effect.arithmetic_role != AR::direct || effect.components.front().units < 0)
            continue;
        const auto &credit = effect.components.front();
        const ApplicationOriginalComponent basis{original, effect.request_ordinal, credit.kind};
        check_head(basis);
        const auto progress = access.progress(basis, credit.units);
        if (!last && progress.position != 0)
            return {};
        // The progress checks its continuous links, so one link of each refund is all of them.
        const auto linked = [&](const FinancialRefundRecord &refund) {
            return std::ranges::any_of(refund.entitlement.components, [&](const auto &link) {
                return link.original.request_ordinal == effect.request_ordinal;
            });
        };
        if (progress.position != result.position || !std::ranges::all_of(refunds, linked) ||
            (last && !same(progress.last.value().operation, last->command.operation)))
            corrupt();
        result.units.push_back({effect.request_ordinal, credit.kind, progress.cumulative});
    }
    return result;
}

// Count each timer request once: the resolution of a held one, otherwise its acceptance.
void sum_timer(FinancialPaymentBalance &result, const FinancialPaymentHistory &history) {
    const auto add = [](Number &sum, Number units) {
        const auto next = checked_units(core::Exact(sum) + units);
        if (!next)
            corrupt();
        sum = *next;
    };
    auto closure = history.resolutions.begin();
    for (const auto &refund : history.refunds) {
        if (!refund.timer)
            continue;
        const bool resolved = closure != history.resolutions.end() &&
                              same(closure->held.refund_operation, refund.command.operation);
        const auto &actual = resolved ? (closure++)->timer.actual : refund.timer->actual;
        result.timer_open |= refund.hold && !resolved;
        add(result.timer.main_removed, actual.main_removed);
        add(result.timer.restored, actual.restored);
        add(result.timer.deficit_debt, actual.deficit_debt);
        add(result.timer.unapplied_main, actual.unapplied_main);
        add(result.timer.unapplied_restoration, actual.unapplied_restoration);
    }
    if (closure != history.resolutions.end())
        corrupt();
}

using Refusal = FinancialQuoteRefusal;

// This difference of receipts exactly, as a receipt can state it: its digits times a power of ten.
// Only an exponent beyond the limit moves the point or adds zeros. No value beyond a receipt.
std::optional<std::string> receipt_text(const core::Exact &amount) {
    using boost::multiprecision::cpp_int;
    constexpr int limit = core::maximum_decimal_exponent;
    // A receipt has at most this many decimals: one digit before the point, and the exponent.
    constexpr int decimals = int(core::maximum_decimal_digits) - 1 + limit;
    const core::Exact scaled =
        amount * core::Exact(boost::multiprecision::pow(cpp_int(10), decimals));
    auto text = boost::multiprecision::numerator(scaled).str();
    int exponent = -decimals;
    for (; text.size() > 1 && text.back() == '0'; ++exponent)
        text.pop_back();
    if (exponent > limit) {
        text.append(std::size_t(exponent - limit), '0');
        exponent = limit;
    } else if (exponent < -limit) {
        const auto places = std::size_t(-limit - exponent);
        if (text.size() <= places)
            text.insert(0, places + 1 - text.size(), '0');
        text.insert(text.size() - places, 1, '.');
        exponent = -limit;
    }
    if (exponent)
        text += "e" + std::to_string(exponent);
    try {
        if (core::parse_decimal(text).value() == amount)
            return text;
    } catch (const std::length_error &) {
    }
    return {};
}

// The incoming money, or why this checked balance cannot give it.
std::variant<core::Exact, Refusal> incoming_money(const FinancialPaymentBalance &balance,
                                                  const std::string &currency,
                                                  const std::optional<core::ReceiptMoney> &money) {
    if (balance.remaining_money == 0)
        return Refusal::exhausted;
    if (!money)
        return Refusal::resource_limit;
    try {
        const auto incoming = core::parse_decimal(money->original_decimal).value();
        if (incoming <= 0)
            return Refusal::invalid_amount;
        if (money->currency != currency)
            return Refusal::wrong_currency;
        if (incoming > balance.remaining_money)
            return Refusal::exceeds_remaining;
        return incoming;
    } catch (const std::invalid_argument &) {
        return Refusal::invalid_amount;
    } catch (const std::length_error &) {
        return Refusal::resource_limit;
    }
}

// The next refund of a checked balance: grouped time first if there is any, then every direct
// credit in original order. Acceptance checks the same calculation again. A finalizer beyond its
// component limit throws std::length_error.
std::variant<FinancialEntitlement, Refusal> propose_refund(const FinancialPaymentBalance &balance,
                                                           const core::RefundAmounts &amounts,
                                                           const RecordedApplicationBundle &source,
                                                           ApplicationStateSnapshot state) {
    const auto additions = time_additions(source.effects);
    if (!checked_units(additions.main + additions.repaid))
        return Refusal::original_time_overflow;
    if (balance.position == maximum || balance.units.size() >= size_t(fs::collection_limit))
        return Refusal::resource_limit;
    const core::Exact accepted = amounts.previously_accepted + amounts.incoming;
    FinancialEntitlement p{amounts.previously_accepted,  accepted, accepted / amounts.original,
                           accepted == amounts.original, {},       {}};
    const auto &original = source.intent.operation;
    Number next = 1;
    if (balance.time) {
        const auto t = time_entitlement(amounts, additions, *balance.time);
        p.time =
            GroupedRefundEntitlement{{original, additions.ordinals.front(), CK::main_delta},
                                     next++,
                                     balance.position,
                                     *balance.time,
                                     {t.cumulative.main_ms, t.cumulative.debt_repayment_ms},
                                     t.total.exact_entitlement,
                                     t.total.rounding_residual,
                                     t.requested_main_adjustment_ms,
                                     t.requested_debt_restoration_ms,
                                     {additions.ordinals.begin() + 1, additions.ordinals.end()}};
    }
    try {
        (void)total_score(state);
        for (const auto &units : balance.units) {
            const auto *effect = find_effect(source.effects, units.request_ordinal);
            if (!effect || effect->components.size() != 1 ||
                effect->components.front().kind != units.kind)
                corrupt();
            const auto &credit = effect->components.front();
            const auto e = core::calculate_refund_entitlement(amounts, effect->unit, credit.units,
                                                              units.cumulative);
            if (!adjust_target(state, credit, e.requested_increment))
                return Refusal::target_out_of_range;
            p.components.push_back({next++,
                                    {original, units.request_ordinal, units.kind},
                                    balance.position,
                                    units.cumulative,
                                    e.cumulative_units,
                                    e.requested_increment,
                                    e.cumulative_fraction,
                                    e.exact_entitlement,
                                    e.rounding_residual,
                                    e.full_refund});
        }
        (void)total_score(state);
    } catch (const std::overflow_error &) {
        return Refusal::score_overflow;
    }
    return p;
}

// Whether one work of the writer can calculate and record the next refund. The same for every
// amount. `holding` counts the refunds that ever held their time, `closed` their resolutions.
//
// The budget is that of production_profile (program/writer_profile.hpp). The numbers come from
// counting the statements and rows that one calculation and one refund take (#2066), with 512
// statements and 640 rows for the command around them (#2029, part E). They grow with n direct
// credits and x time additions after the first. Each refund before the latest one, each hold and
// each resolution costs the reads of v again. The fixed numbers also cover that effects are read in
// pages of 64: no stored credit has more than three full pages.
//
// Every refund reads each of the `reached` milestones of the track, and some more for each one that
// it takes back. The fixed numbers contain three, but not that these are taken back: that is in the
// room of the command. The definition also reads every configured target, including unreached ones.
// With 64 configured and three reached, budget the command against 593 remaining rows. These
// figures cover released targets only. Extend the rule before admitting pending actions.
//
// A first refund that takes back its three milestones or is itself held costs a little more and
// leaves at least 480 statements for the command.
bool recordable(const std::vector<ApplicationEffect> &effects, Number position, std::size_t holding,
                std::size_t closed, Number reached) {
    const auto times =
        std::ranges::count(effects, AR::time_addition, &ApplicationEffect::arithmetic_role);
    const core::Exact n =
        std::ranges::count(effects, AR::direct, &ApplicationEffect::arithmetic_role);
    const core::Exact x = std::max<std::ptrdiff_t>(0, times - 1), p = position, r = closed;
    core::Exact statements = 937 + 39 * n + 8 * x, rows = 990 + 40 * n + 18 * x;
    if (position) {
        const core::Exact v = p - 1 + holding + r;
        statements = 1138 + 58 * n + 10 * x + v * (100 + 8 * n + x) + 32 * r;
        rows = 1160 + 79 * n + 30 * x + v * (90 + 13 * n + 5 * x) + (p - 1) * n * (v + 7) + 32 * r;
    }
    const auto more = std::max<Number>(0, reached - 3);
    return statements + 11 * more <= 4096 && rows + 7 * more <= 8192;
}
} // namespace

// The balance with what it was checked against, from one guarded read.
struct SqliteFinancialRefundStore::Selection {
    FinancialPaymentBalance balance;
    core::Exact paid;
    RecordedApplicationBundle source;
    ApplicationStateSnapshot state;
    std::size_t holding, closed; // refunds that ever held their time, and their resolutions
    Number reached;              // milestones
};

std::optional<FinancialPaymentBalance>
SqliteFinancialRefundStore::balance(const FinancialPaymentKey &payment, core::ContributionId cid,
                                    const core::ReceiptMoney &money, qsizetype max_entries) const {
    auto selected = select(payment, cid, money, max_entries);
    if (!selected)
        return {};
    return std::move(selected->balance);
}

std::optional<FinancialRefundQuote>
SqliteFinancialRefundStore::calculate(const FinancialPaymentKey &payment, core::ContributionId cid,
                                      const core::ReceiptMoney &paid, qsizetype max_entries,
                                      const FinancialRefundAmount &amount,
                                      const Observer &observer) const {
    return guarded(session_, [&]() -> std::optional<FinancialRefundQuote> {
        auto selected = select(payment, cid, paid, max_entries, observer);
        if (!selected)
            return {};
        const auto debt = selected->state.time_debt_ms;
        FinancialRefundQuote quote{std::move(selected->balance), debt, Refusal::resource_limit};
        std::optional<core::ReceiptMoney> money;
        if (const auto *asked = std::get_if<core::ReceiptMoney>(&amount))
            money = *asked;
        else if (auto text = receipt_text(quote.balance.remaining_money))
            money = {std::move(*text), paid.currency};
        const auto incoming = incoming_money(quote.balance, paid.currency, money);
        if (const auto *refusal = std::get_if<Refusal>(&incoming)) {
            quote.proposal = *refusal;
            return quote;
        }
        try {
            quote.proposal = propose_refund(
                quote.balance,
                {selected->paid, quote.balance.accepted_money, std::get<core::Exact>(incoming)},
                selected->source, std::move(selected->state));
        } catch (const std::length_error &) {
            quote.proposal = Refusal::resource_limit;
        }
        // Last, so that every reason of the amount itself comes first.
        if (std::holds_alternative<FinancialEntitlement>(quote.proposal) &&
            !recordable(selected->source.effects, quote.balance.position, selected->holding,
                        selected->closed, selected->reached))
            quote.proposal = Refusal::resource_limit;
        if (std::holds_alternative<FinancialEntitlement>(quote.proposal))
            quote.money = std::move(money);
        return quote;
    });
}

FinancialRefundPreview preview_financial_refund(const FinancialRefundQuote &quote,
                                                const std::optional<core::TimerState> &observed,
                                                std::optional<Policy> choice) {
    using Status = FinancialPreviewStatus;
    using Projection = std::optional<FinancialTimerProjection>;
    const auto *proposal = std::get_if<FinancialEntitlement>(&quote.proposal);
    if (!proposal || !observed || observed->main_remaining_ms < 0 ||
        (observed->lifecycle != Life::Active && observed->lifecycle != Life::Finished))
        return {Status::unavailable};
    if (choice && *choice != Policy::StopAtZero && *choice != Policy::CarryTimeDebt)
        return {Status::unsupported_choice};
    if (!proposal->time)
        return {Status::determined};
    // The precedence of acceptance: Finished, an earlier open request, then the timer itself.
    const auto &time = *proposal->time;
    const auto untouched = [&](TD disposition) {
        return FinancialTimerProjection{{disposition, unapplied(time)}, quote.time_debt_ms};
    };
    if (observed->lifecycle == Life::Finished)
        return {Status::determined, untouched(TD::finished)};
    if (quote.balance.timer_open && (time.main_request || time.restoration_request))
        return {Status::determined, untouched(TD::held)};
    const auto applied = [&](Policy policy) -> Projection {
        try {
            const auto actual =
                financial_live::timer_effect(time, *observed, quote.time_debt_ms, policy);
            return FinancialTimerProjection{
                {TD::applied, actual}, quote.time_debt_ms + actual.restored + actual.deficit_debt};
        } catch (const std::overflow_error &) {
            return {};
        }
    };
    const bool shortfall = -time.main_request > observed->main_remaining_ms;
    if (shortfall && !choice)
        return {Status::choice_required,
                {},
                applied(Policy::StopAtZero),
                applied(Policy::CarryTimeDebt)};
    // Without a shortfall both policies have this same outcome.
    auto outcome = applied(choice.value_or(Policy::StopAtZero));
    return {outcome ? Status::determined : Status::debt_overflow, std::move(outcome)};
}

std::optional<SqliteFinancialRefundStore::Selection>
SqliteFinancialRefundStore::select(const FinancialPaymentKey &payment, core::ContributionId cid,
                                   const core::ReceiptMoney &money, qsizetype max_entries,
                                   const Observer &observer) const {
    return guarded(session_, [&]() -> std::optional<Selection> {
        require_catalog(session_);
        if (!valid_payment(payment) || max_entries < 1 ||
            max_entries == std::numeric_limits<qsizetype>::max())
            throw std::invalid_argument("Invalid financial balance selector");
        const auto support = read_receipt(session_, payment.support_receipt);
        const auto paid = support ? paid_amount(*support, payment, money) : std::nullopt;
        if (!paid)
            return {};
        Access access(session_, {});
        access.immutable_reads_ = true;
        // The claim can match the contribution or the receipt alone; the eligibility compares both.
        auto claim = access.original_claim(
            {ApplicationSubjectKind::contribution, payment.support_receipt, cid});
        if (!claim || claim->existing.intent.contribution_id != cid)
            return {};
        const auto &source = claim->existing;
        auto input = access.inputs(source.intent.plan, ApplicationSubjectKind::contribution);
        if (!input.inputs || !input.inputs->current_contribution ||
            !eligible_original(source, *input.inputs, *support, cid) ||
            input.inputs->selected_plan.captured.event.facts != support->original_facts)
            return {};
        const auto &state = input.inputs->current_contribution->contribution.state;
        auto recorded = history(payment, max_entries);
        // Without history, only a present zero head of an unreversed contribution is pristine.
        if (!recorded && (!payment_head(session_, payment) ||
                          state.conditions.reversal != core::ContributionReversal::none))
            return {};
        const auto progress = recorded ? std::move(*recorded) : FinancialPaymentHistory{};
        for (const auto &refund : progress.refunds) {
            const auto &c = *refund.command.correlation;
            if (c.contribution != cid || !same(c.original, source.intent.operation) ||
                !same_plan(c.original_plan, source.intent.plan))
                corrupt();
        }
        if (progress.accepted_money < 0 || progress.accepted_money > *paid)
            corrupt();
        Number reached = 0;
        auto result = checked_progress(session_, access, source, progress.refunds, reached);
        if (!result)
            return {};
        result->accepted_money = progress.accepted_money;
        result->remaining_money = *paid - progress.accepted_money;
        sum_timer(*result, progress);
        if (observer)
            observer(source, *input.inputs);
        const auto holding = std::ranges::count_if(
            progress.refunds, [](const auto &refund) { return refund.hold.has_value(); });
        return Selection{std::move(*result),
                         *paid,
                         std::move(claim->existing),
                         std::move(input.inputs->current_state),
                         std::size_t(holding),
                         progress.resolutions.size(),
                         reached};
    });
}

std::optional<FinancialPaymentHistory>
SqliteFinancialRefundStore::history(const FinancialPaymentKey &payment,
                                    qsizetype max_entries) const {
    return guarded(session_, [&]() -> std::optional<FinancialPaymentHistory> {
        require_catalog(session_);
        if (!valid_payment(payment) || max_entries < 1 ||
            max_entries == std::numeric_limits<qsizetype>::max())
            throw std::invalid_argument("Invalid financial history selector");
        auto head = payment_head(session_, payment);
        if (!head || head->position == 0)
            return {};
        const auto key = fs::payment_key(payment);
        const auto count = session_.execute(
            {"SELECT count(*) FROM main.subathon_financial_resolutions AS r "
             "JOIN main.subathon_financial_refunds AS f ON f.hold_ref=r.hold_ref WHERE f.payment=?",
             {key}});
        const auto resolutions = integer(count.front().front());
        if (resolutions < 0 || head->position > max_entries ||
            resolutions > max_entries - head->position)
            throw SqliteBundleStorageFailure(Reason::result_limit);
        auto rp = projection(2);
        const auto refund_key = key_entries(rp);
        const auto rows = session_.execute(rp.select(
            "FROM main.subathon_financial_refunds WHERE payment=? ORDER BY position LIMIT ?",
            {key, qint64(max_entries + 1)}));
        if (rows.size() != head->position)
            corrupt();
        FinancialPaymentHistory result{head->position, head->accepted, {}, {}};
        core::Exact prior = 0;
        Number position = 0;
        for (const auto &row : rows) {
            const auto operation = row_key(row, refund_key);
            // The payment head has just checked the last one in this read.
            auto refund = head->latest && same(operation, head->latest->command.operation)
                              ? std::exchange(head->latest, {})
                              : read_refund(session_, operation);
            if (!refund || refund->payment_position != ++position ||
                refund->command.correlation->payment != payment ||
                refund->entitlement.previous_money != prior)
                corrupt();
            prior = refund->entitlement.accepted_money;
            result.refunds.push_back(std::move(*refund));
        }
        if (prior != head->accepted)
            corrupt();
        auto cp = projection(2);
        const auto closure_key = key_entries(cp, "r.");
        const auto closures = session_.execute(
            cp.select("FROM main.subathon_financial_resolutions AS r "
                      "JOIN main.subathon_financial_refunds AS f ON f.hold_ref=r.hold_ref "
                      "WHERE f.payment=? ORDER BY f.position LIMIT ?",
                      {key, qint64(max_entries + 1)}));
        if (closures.size() != resolutions)
            corrupt();
        for (const auto &row : closures) {
            auto closure = read_resolution(session_, row_key(row, closure_key));
            if (!closure || closure->command.payment != payment)
                corrupt();
            result.resolutions.push_back(std::move(*closure));
        }
        return result;
    });
}

std::optional<FinancialRefundRecord>
SqliteFinancialRefundStore::lookup(const ApplicationOperationKey &key) const {
    return guarded(session_, [&] {
        require_catalog(session_);
        return read_refund(session_, key);
    });
}

std::optional<FinancialTimerResolution>
SqliteFinancialRefundStore::lookup_resolution(const ApplicationOperationKey &key) const {
    return guarded(session_, [&] {
        require_catalog(session_);
        return read_resolution(session_, key);
    });
}

std::vector<FinancialTimerHold>
SqliteFinancialRefundStore::active(const ApplicationHoldSubject &subject) const {
    return guarded(session_, [&] {
        require_catalog(session_);
        return active_financial(session_, subject);
    });
}

FinancialWorkReply stage_financial_refund(const SqliteWorkSession &session,
                                          const FinancialRefundCommand &command,
                                          const FinancialEntitlement &candidate,
                                          FinancialRefundAuthority &authority,
                                          FinancialRefundEffectPort &effects) {
    return guarded(session,
                   [&] { return accept_refund(session, command, candidate, authority, &effects); });
}

FinancialWorkReply stage_financial_timer_resolution(const SqliteWorkSession &session,
                                                    const FinancialTimerCommand &command,
                                                    FinancialRefundAuthority &authority,
                                                    FinancialRefundEffectPort &effects) {
    return guarded(session, [&] { return resolve_timer(session, command, authority, &effects); });
}

FinancialWorkReply stage_live_financial_refund(const SqliteWorkSession &session,
                                              const FinancialRefundCommand &command,
                                              const FinancialEntitlement &candidate,
                                              FinancialRefundAuthority &authority,
                                              LiveFinancialRefundInputs &inputs) {
    return guarded(session,
                   [&] { return accept_refund(session, command, candidate, authority, &inputs); });
}

FinancialWorkReply stage_live_financial_timer_resolution(const SqliteWorkSession &session,
                                                         const FinancialTimerCommand &command,
                                                         FinancialRefundAuthority &authority,
                                                         LiveFinancialRefundInputs &inputs) {
    return guarded(session, [&] { return resolve_timer(session, command, authority, &inputs); });
}

FinancialWorkReply
stage_financial_aware_linked_resolution(const SqliteWorkSession &session,
                                        const ApplicationHoldResolutionBatch &batch) {
    return guarded(session, [&] { return ordinary_resolution(session, batch); });
}

FinancialWorkReply
review_detail::stage_review_linked_resolution(const SqliteWorkSession &session,
                                              const ApplicationHoldResolutionBatch &batch,
                                              const LinkedReviewReads &review) {
    return guarded(session, [&] { return ordinary_resolution(session, batch, &review); });
}

FinancialWorkReply
stage_financial_aware_nonfinancial_reversal(const SqliteWorkSession &session,
                                            const PreparedApplicationBundle &bundle) {
    return guarded(session, [&] {
        require_catalog(session);
        if (bundle.intent.kind != ApplicationOperationKind::reversal)
            return refused(D::refused);
        Access access(session, {});
        for (const auto &link : bundle.reversals)
            if (access.financial_basis(link.original))
                return refused(D::basis_conflict);
        const SqliteApplicationBundleStore store(session);
        const auto result = store.stage(bundle);
        if (result.disposition == SD::already_present && result.existing)
            return FinancialWorkReply{D::existing, *result.existing};
        if (result.disposition == SD::staged) {
            auto saved = store.lookup(bundle.intent.operation);
            if (!saved)
                corrupt();
            return FinancialWorkReply{D::applied, std::move(*saved)};
        }
        return refused(result.disposition == SD::reversal_conflict ? D::basis_conflict
                                                                   : D::refused);
    });
}

std::optional<FinancialWorkReply> acknowledged_financial_reply(const SqliteWorkResult &result) {
    if (result.transaction != TransactionOutcome::committed || result.error != WorkError::none ||
        !result.value || result.value->metaType() != QMetaType::fromType<FinancialWorkReply>())
        return {};
    auto reply = result.value->value<FinancialWorkReply>();
    switch (reply.disposition) {
    case D::applied:
    case D::existing:
        if (!(std::holds_alternative<FinancialRefundRecord>(reply.record) ||
              std::holds_alternative<RecordedApplicationBundle>(reply.record) ||
              (reply.disposition == D::existing &&
               std::holds_alternative<FinancialTimerResolution>(reply.record))))
            return {};
        break;
    case D::resolved:
        if (!std::holds_alternative<FinancialTimerResolution>(reply.record))
            return {};
        break;
    case D::ordinary_resolved:
        if (!std::holds_alternative<ApplicationHoldMutationOutcome>(reply.record))
            return {};
        break;
    default:
        if (!std::holds_alternative<std::monostate>(reply.record))
            return {};
    }
    return reply;
}
} // namespace subathon::server
