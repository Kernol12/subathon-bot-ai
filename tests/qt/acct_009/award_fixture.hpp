// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ACCT-009 suite store (contract r4 §3 "Suite store"): the shipped v19 catalog, the
// §2 head H_seed in the service's SAS1 format (937.OQ-1) and real receipt,
// contribution and plan producers. Populated and every #288 file stay untouched.
#include "../support/acct_004_award_ports.hpp"
#include "../support/contribution_review_fixture.hpp"

#include <subathon/server/reference_runtime.hpp>

namespace acct_009_fixture {
using namespace contribution_review_fixture;
using namespace acct_004_award;
using D = ApplicationServiceDisposition;

// §2 literals, kept apart from the port header so the suite owns its oracles.
inline const ApplicationPrincipalBinding p_exec{ApplicationPrincipalKind::automation, "install",
                                                "acct009.execution"};
inline const ApplicationPrincipalBinding p_other{ApplicationPrincipalKind::account, "install",
                                                 "acct009.other"};
inline const std::string h_seed{"acct009.head.seed"}, l_clk{"acct009.clock-lineage"},
    o_seed{"acct009.obs.seed"}, r_pol{"acct009.policy.r1"}, r_deny{"acct009.policy-mismatch"},
    r_noclk{"acct009.clock-unarmed"};
inline constexpr std::int64_t s0 = 1795300000000, t_award = 1795300004000;
inline constexpr std::int64_t source_ms = 1000, arrival_ms = 8000; // intake-side, never a port's
inline constexpr AwardGrants all_grants{true, true, true};
inline const QByteArray scope{"acct009.operation"};

inline AwardClockSample sample(const std::string &id, std::int64_t elapsed = 0) {
    return {"acct009.obs." + id, t_award, elapsed};
}

inline const char *name(D d) {
    static const char *const names[]{"applied",
                                     "existing_operation",
                                     "subject_claimed",
                                     "source_claimed",
                                     "op_conflict",
                                     "denied",
                                     "disclose_denied",
                                     "missing_plan",
                                     "plan_conflict",
                                     "state_conflict",
                                     "ineligible",
                                     "active_hold",
                                     "held_numeric",
                                     "held_policy",
                                     "not_ready",
                                     "stale_contribution",
                                     "stale_state",
                                     "state_token_conflict",
                                     "subject_unavailable",
                                     "stage_conflict"};
    return names[int(d)];
}
inline QString seen(const ApplicationServiceCompletion &c) {
    return QString("transaction %1, work error %2, failure %3, response %4")
        .arg(int(c.transaction))
        .arg(int(c.work_error))
        .arg(c.failure ? QString::number(int(c.failure->source)) : "none")
        .arg(c.response ? name(c.response->disposition) : "none");
}
// The actual committed completion with a normal response of disposition `d`.
inline ApplicationServiceResponse normal(const ApplicationServiceCompletion &c, D d) {
    require(c.transaction == TransactionOutcome::committed && c.work_error == WorkError::none &&
                !c.failure && c.response && c.response->disposition == d,
            QString("Expected committed response %1; observed %2").arg(name(d)).arg(seen(c)));
    return *c.response;
}
// The service's own binding refusal: one cleanup, rollback, no response (§1 clock row).
inline void refused_binding(const ApplicationServiceCompletion &c) {
    const auto *reason =
        c.failure ? std::get_if<ApplicationServiceLocalReason>(&c.failure->reason) : nullptr;
    require(c.transaction == TransactionOutcome::rolled_back &&
                c.work_error == WorkError::work_exception && reason &&
                c.failure->source == ApplicationServiceFailureSource::port_contract &&
                *reason == ApplicationServiceLocalReason::invalid_binding && !c.response,
            "Expected rolled_back/work_exception {port_contract, invalid_binding}; observed " +
                seen(c));
}

struct Seeded {
    core::ReceiptId receipt{0};
    core::ReceiptIdentity identity;
    core::ContributionId cid{0};
    ApplicationPlanKey plan;
};

struct Store {
    CatalogFile db;
    Facts facts; // Review authority for E4b only
    Trace trace;

    Store() {
        report(migrate(db.writer(),
                       request(MigrationMode::advance, contribution_review_repository_manifest())),
               CatalogState::current, 19, 19, 1);
        facts.current->cap = 100000;
        // The codec replaces the envelope but requires a named, non-null input one.
        const ReferenceCommittedState head{
            {h_seed,
             {"subathon.internal.application-state.v1", QByteArray("", 0)},
             "cfg",
             finance::timer(finance::Life::Active, 80000),
             0,
             {{ApplicationBalanceKind::score, "score", 90},
              {ApplicationBalanceKind::whole_count, "count", 3}}},
            std::nullopt,
            {l_clk, o_seed, "cfg", r_pol, h_seed, s0, {}},
            r_pol};
        db.write([&](const auto &session) {
            SqliteRetainedContextStore retained(session);
            require(
                retained.retain(
                    {{RetainedKind::configuration, "cfg"}, "synthetic review configuration", {}}) ==
                        RetainDisposition::inserted &&
                    retained.retain({{RetainedKind::arrival_context, "ctx"},
                                     "arrival",
                                     ConfigurationReference{"cfg"}}) == RetainDisposition::inserted,
                "Shipped retained storage commits configuration and arrival context");
            require(SqliteApplicationBundleStore(session).retain_initial_state(
                        encode_reference_state(head)) == SqliteBundleInitialDisposition::inserted,
                    "Shipped bundle store retains H_seed in the service's SAS1 format");
        });
    }

    // One monetary item through ReceiptIntake, ContributionEvidenceService and the
    // plan store, requesting `ms` of Main. Review-pending only for E4b's Review row.
    Seeded seed(const std::string &id, std::int64_t ms, bool review = false,
                bool missing_rate = false) {
        const core::ReceiptInput input{{{"acct009.provider", "account"}, "delivery", id},
                                       {"support",
                                        1,
                                        source_ms,
                                        {},
                                        {},
                                        core::ReceiptMoney{"12.34", "CHF"},
                                        core::ReceiptLinkReference{"payment-v1", "payment"},
                                        {}},
                                       {arrival_ms, "connection", "cfg", "ctx"}};
        Seeded out{{0}, input.identity, {0}, {"acct009.plan." + id, 1}};
        finance::normal(qt_test_support::run_work(
            db.writer(),
            [&](auto context) {
                SqliteReceiptRepository repo(context);
                const auto result = ReceiptIntake(repo).ingest(input);
                require(result.disposition == core::ReceiptDisposition::created,
                        "Real intake commits the original receipt");
                out.receipt = result.receipt_id;
                return 1;
            },
            10000));
        const ContributionReceipt receipt{out.receipt, input.identity, input.facts, input.arrival};
        core::ContributionState state;
        state.payment_evidence = core::PaymentEvidence::confirmed;
        state.conditions.valuation = {true, input.facts.money,
                                      missing_rate ? std::nullopt
                                                   : std::optional<std::string>{"arrival-quote"},
                                      missing_rate};
        state.conditions.review =
            review ? core::ContributionReview::pending : core::ContributionReview::not_required;
        state.conditions.evidence_admission = {
            core::EvidencePolicy::accept_provider_report, "evidence-policy", {}};
        state.conditions.settlement = core::SettlementGate::clear;
        finance::normal(qt_test_support::run_work(
            db.writer(),
            [&](auto context) {
                SqliteContributionRepository repo(context);
                const auto linked = ContributionEvidenceService(repo).observe(
                    {receipt, ContributionObservationKind::support, state.payment_evidence,
                     VerifiedActivityLink{{input.identity.origin, "fixture-support", id}, "proof"},
                     state.conditions});
                require(linked.disposition == ContributionLinkDisposition::created &&
                            linked.contribution_id,
                        "Real evidence creates the contribution");
                out.cid = *linked.contribution_id;
                return 1;
            },
            10000));
        core::PlanValuation valuation{core::PlanValuationState::missing_historical, {}};
        if (!missing_rate)
            valuation = {core::PlanValuationState::resolved,
                         core::HistoricalValuation{"arrival-quote",
                                                   *input.facts.money,
                                                   "CHF",
                                                   "1.00",
                                                   {},
                                                   "rate-snapshot",
                                                   "fixture-feed",
                                                   40,
                                                   41,
                                                   {}}};
        const core::CapturedPlanRevision capture{
            1,
            {},
            {{id + "-event",
              {},
              id + "-event",
              out.receipt,
              input.identity,
              input.facts,
              input.arrival,
              out.cid},
             state,
             valuation,
             {finance::request(finance::Unit::milliseconds, ms, "main")}},
            {{"historical-rule", "arrival-rule-1", true, "immutable arrival"}},
            {},
            {}};
        db.write([&](const auto &s) {
            require(SqliteApplicationPlanStore(s).retain_initial(out.plan.plan_ref, capture) ==
                        SqlitePlanInitialDisposition::inserted,
                    "Shipped plan store commits the captured request");
        });
        return out;
    }

    std::string head_token() {
        const auto rows = db.rows("SELECT token FROM subathon_app_head");
        require(rows.size() == 1, "Exactly one persisted head");
        return rows[0][0].toByteArray().toStdString();
    }
    // The case the test knows independently, armed on the live head (§3 "Live head").
    AwardCase award(const std::string &id, const Seeded &item, std::int64_t ms) {
        return {id,
                p_exec,
                item.identity,
                arrival_ms,
                {finance::request(finance::Unit::milliseconds, ms, "main")},
                head_token()};
    }
    // The caller-chosen command (937.OQ-2): key and plan are the test's own.
    static OriginalApplicationCommand command(const std::string &id, const Seeded &item,
                                              const ApplicationPrincipalBinding &who = p_exec) {
        OriginalApplicationCommand c;
        c.operation = {scope.toStdString(), id};
        c.receipt_id = item.receipt;
        c.contribution_id = item.cid;
        c.plan = item.plan;
        c.principal = who;
        return c;
    }
    // A fresh shipped service over the admitted writer, drained before it is retired.
    ApplicationServiceCompletion submit(AwardPorts &ports, const OriginalApplicationCommand &c) {
        auto lent = ports.ports();
        OriginalApplicationService service(db.writer(), lent);
        return finance::completed<ApplicationServiceCompletion>(
            [&](auto done) { return service.enqueue(c, std::move(done)).error; });
    }

    // "No rows": head, states, operations, claims, effects, components, jobs, hold causes
    // and versions (a bundle writes operations and states; a hold, a cause and version).
    std::vector<SqlRows> app_rows() {
        std::vector<SqlRows> out;
        for (const auto *table :
             {"subathon_app_head", "subathon_app_states", "subathon_app_operations",
              "subathon_app_claims", "subathon_app_effects", "subathon_app_components",
              "subathon_app_jobs", "subathon_hold_causes", "subathon_hold_versions"})
            out.push_back(db.rows(QString("SELECT * FROM main.%1 ORDER BY 1,2").arg(table)));
        return out;
    }
    void head(int main) {
        require(db.rows("SELECT s.main_remaining_ms,s.time_debt_ms FROM subathon_app_head h "
                        "JOIN subathon_app_states s ON h.token=s.token") == SqlRows{{main, 0}} &&
                    db.rows("SELECT b.units FROM subathon_app_head h JOIN subathon_app_balances "
                            "b ON h.token=b.token ORDER BY b.balance_kind") == SqlRows{{90}, {3}},
                QString("Committed head: Main %1, debt 0, score 90, count 3").arg(main));
    }
    qsizetype claims() { return db.rows("SELECT subject_id FROM subathon_app_claims").size(); }

    // Exact durable readback under the sealed key (§3 "Command-bound"): one bundle for
    // the submitted receipt carrying the sealed bytes, its components, head and claim.
    void recorded(const AwardPorts &ports, const std::string &id, const Seeded &item, int credit,
                  int cap_limited, int main_after, std::optional<int> requested = {}) {
        const QList<QVariant> key{scope, QByteArray::fromStdString(id)};
        require(db.rows("SELECT receipt_id,choices_document FROM subathon_app_operations "
                        "WHERE operation_scope=? AND operation_ref=?",
                        key) == SqlRows{{blob8(item.receipt.value),
                                         ports.evidence().sealed_command.value_or(QByteArray())}},
                "Exactly one bundle under the sealed key carries the submitted receipt");
        if (requested)
            require(db.rows("SELECT requested_units,maximum_main_ms FROM subathon_app_effects "
                            "WHERE operation_scope=? AND operation_ref=?",
                            key) == SqlRows{{*requested, 100000}},
                    "One time effect with the captured request and the 100000 cap");
        require(
            db.rows("SELECT component_kind,units FROM subathon_app_components WHERE "
                    "operation_scope=? AND operation_ref=? ORDER BY component_kind",
                    key) == SqlRows{{0, credit}, {1, 0}, {5, cap_limited}},
            QString("Components main %1 / debt 0 / cap-limited %2").arg(credit).arg(cap_limited));
        head(main_after);
        require(claims() == 1, "Exactly one original claim");
    }

    // Durable read through the shipped bundle store in a rolled-back unit.
    RecordedApplicationBundle lookup(const ApplicationOperationKey &key) {
        std::optional<RecordedApplicationBundle> found;
        const auto work = qt_test_support::run_work(
            db.writer(),
            [&](auto context) -> QVariant {
                const auto session = context.begin();
                found = SqliteApplicationBundleStore(session).lookup(key);
                session.rollback();
                return {};
            },
            10000);
        require(found && work.transaction == TransactionOutcome::rolled_back,
                "Committed bundle is readable under its key");
        return *found;
    }

    ContributionReview review() {
        return {db.writer(), facts, [this](const auto &event) { trace.observe(event); }};
    }
};

} // namespace acct_009_fixture
