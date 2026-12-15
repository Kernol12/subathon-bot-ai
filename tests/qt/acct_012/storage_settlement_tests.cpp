// SPDX-License-Identifier: GPL-3.0-or-later
// ACCT-012 (#1046) PR2 T1: settlement admission round trips through the SQL carriers of
// Correction 1: "Each carrier must round-trip non-default values".
#include "../support/fresh_head_fixture.hpp"
#include "../support/sqlite_financial_refunds_fixture.hpp"
#include "settlement_vectors.hpp"
#include <QSqlDatabase>
#include <QSqlQuery>
#include <map>
#include <subathon/server/contribution_evidence.hpp>

namespace {
using namespace financial_refund_fixture;
using acct_012::SettlementVector;

template <class Scenario> void check(Scenario scenario) {
    try {
        scenario();
    } catch (const std::exception &error) {
        QFAIL(error.what());
    }
}

// The fixture's own support shape (link_support) with the vector's settlement dimension.
core::ContributionState state_for(const ContributionReceipt &r, const SettlementVector &v) {
    core::ContributionState state;
    state.payment_evidence = core::PaymentEvidence::confirmed;
    auto &c = state.conditions;
    c.valuation = {true, r.facts.money, "quote", false};
    c.review = core::ContributionReview::not_required;
    c.evidence_admission = {core::EvidencePolicy::accept_provider_report, "policy", {}};
    c.settlement = v.gate;
    c.settlement_admission = v.admission;
    return state;
}

struct Observed {
    ContributionReceipt receipt;
    core::ContributionId cid;
    core::ContributionState state;
    VerifiedActivityIdentity activity;
};

// One new support receipt observed through the real evidence service and SQL repository.
Observed observe(File &f, const SettlementVector &v) {
    const std::string name = std::string("acct012-") + v.name;
    const auto receipt = f.intake(name, core::ReceiptMoney{"4.20", "EUR"}, "support", name);
    const auto state = state_for(receipt, v);
    const VerifiedActivityIdentity activity{receipt.identity.origin, "support-v1", name};
    std::optional<core::ContributionId> cid;
    normal(f.work([&](auto context) -> QVariant {
        SqliteContributionRepository repository(context);
        const auto linked = ContributionEvidenceService(repository).observe(
            {receipt, ContributionObservationKind::support, state.payment_evidence,
             VerifiedActivityLink{activity, "proof"}, state.conditions});
        require(linked.disposition == ContributionLinkDisposition::created &&
                    linked.contribution_id,
                "Real support observation created its contribution");
        cid = linked.contribution_id;
        return 1;
    }));
    return {receipt, *cid, state, activity};
}

bool same_settlement(const core::ContributionConditions &a, const SettlementVector &v) {
    return a.settlement == v.gate && a.settlement_admission == v.admission;
}

// Revised baseline (1046.17): the production head shape at v26 (fresh store and W1) in place of
// the v15 catalog; every pre-state value a row reads is required equal to the v15 setup's.
FileSeed v26() { return {.fresh_head = fresh_head_fixture::production()}; }
void require_v26(File &f) {
    require(f.rows("SELECT max(version) FROM subathon_migration_history") == SqlRows{{26}},
            "Precondition: the store is at catalog head 26");
}

// The whole store as row sets: the schema and every table, read by the committed observer.
std::map<QString, SqlRows> whole_store(File &f) {
    std::map<QString, SqlRows> out;
    out["sqlite_schema"] =
        f.rows("SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name");
    for (const auto &table : f.rows("SELECT name FROM sqlite_schema WHERE type='table'"))
        out[table[0].toString()] = f.rows("SELECT * FROM main.\"" + table[0].toString() + "\"");
    return out;
}

// One carrier write in its own unit. The refusal is caught in the work, recorded and rethrown,
// so the unit does not commit; the whole store is compared before and after.
template <class Failure, class Code, class Write>
void refused_in_work(File &f, Code expected, const char *what, Write write) {
    const auto before = whole_store(f);
    std::optional<Code> caught;
    const auto result = qt_test_support::run_work(
        *f.writer,
        [&](SqliteWorkContext context) -> QVariant {
            try {
                write(context);
            } catch (const Failure &failure) {
                if constexpr (requires { failure.reason(); })
                    caught = failure.reason();
                else
                    caught = failure.error();
                throw;
            }
            return 1;
        },
        10000);
    require(caught == expected, what);
    require(result.transaction != TransactionOutcome::committed, "The unit does not commit");
    require(whole_store(f) == before, "The whole store is unchanged");
}

// C1046-L2 in R2's shape (storage_021 control_tests.cpp:408-414): on the unchanged v15 File, a
// carrier write with a non-default admission throws SqliteWorkFailure(feature_not_implemented)
// in the work, the unit does not commit and the whole store is unchanged.
template <class Write> void refused_below_v26(File &f, Write write) {
    require(f.rows("SELECT max(version) FROM subathon_migration_history") == SqlRows{{15}},
            "Precondition: the unchanged v15 store");
    refused_in_work<SqliteWorkFailure>(
        f, WorkError::feature_not_implemented,
        "C1046-L2: the carrier write throws SqliteWorkFailure(feature_not_implemented)", write);
}

// V1's admission on an unresolved gate: a non-default admission every carrier admits at v26.
core::ContributionState admitted(core::ContributionState state) {
    state.conditions.settlement = acct_012::vectors()[0].gate;
    state.conditions.settlement_admission = acct_012::vectors()[0].admission;
    return state;
}

// A new support receipt and its unlinked support observation with `state`'s conditions.
ContributionEvidenceRecord support_observation(File &f, const std::string &name,
                                               const core::ContributionState &state) {
    const auto receipt = f.intake(name, core::ReceiptMoney{"4.20", "EUR"}, "support", name);
    return {{receipt, ContributionObservationKind::support, state.payment_evidence,
             VerifiedActivityLink{{receipt.identity.origin, "support-v1", name}, "proof"},
             state.conditions},
            std::nullopt};
}

// The fixture's original credit as a prepared bundle whose intent expects `state`. Used on
// File(OriginalCredit{.ready = true}), which retains the plan but stages no bundle.
PreparedApplicationBundle original_bundle(File &f, const core::ContributionState &state) {
    const auto before = f.head();
    PreparedApplicationBundle b;
    b.intent = {original,
                ApplicationOperationKind::original,
                ApplicationSubjectKind::contribution,
                f.payment.support_receipt,
                f.cid,
                original_plan,
                before.token,
                state,
                document(),
                {}};
    b.advanced_before = before;
    b.after = before;
    b.after.token = "awarded";
    b.after.timer.main_remaining_ms += 1000;
    b.effects = {addition(1000, 1000, 0, 0)};
    b.result = document();
    b.audit = audit("original");
    return b;
}

// I1046-T3: one stored side row written past its CHECKs by a detached connection.
struct BadRow {
    const char *name;
    int policy;
    QByteArray policy_ref;
    int reason;
    QVariant choice, decision_ref, actor_ref;
};
const std::array<BadRow, 6> &bad_rows() {
    static const std::array<BadRow, 6> rows{{
        {"unknown-policy-3", 3, "p", 0, {}, {}, {}},
        {"unknown-choice-2", 0, "p", 0, 2, QByteArray("d"), QByteArray("a")},
        {"unknown-reason-2", 1, "p", 2, {}, {}, {}},
        {"clear-with-coverage", 1, "p", 1, {}, {}, {}},
        {"partial-decision", 0, "p", 0, 0, QByteArray("d"), {}},
        {"default-encoding", 0, "", 0, {}, {}, {}},
    }};
    return rows;
}
// Each carrier's side table keyed by the fixture's one parent row (the original's contribution,
// its support observation, original-plan revision 1 and the original's bundle snapshot).
constexpr std::array<const char *, 4> carriers{"current", "support", "plan", "bundle"};
void store_bad_row(File &f, int carrier, const BadRow &row) {
    static const std::array<QString, 4> insert{
        "INSERT INTO subathon_contribution_settlements SELECT contribution_id,?,?,?,?,?,? FROM "
        "subathon_contributions",
        "INSERT INTO subathon_observation_settlements SELECT receipt_id,?,?,?,?,?,? FROM "
        "subathon_contribution_observations",
        "INSERT INTO subathon_plan_revision_settlements SELECT plan_ref,revision,?,?,?,?,?,? FROM "
        "subathon_plan_revisions WHERE plan_ref=?",
        "INSERT INTO subathon_app_contribution_settlements SELECT operation_scope,operation_ref,"
        "?,?,?,?,?,? FROM subathon_app_contributions WHERE operation_ref=?"};
    const auto name = QStringLiteral("acct_012_bad_side_row");
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(f.path);
        require(db.open(), "Open a detached connection");
        QSqlQuery q(db);
        require(q.exec("PRAGMA ignore_check_constraints=ON") && q.prepare(insert[size_t(carrier)]),
                "Prepare the side-row insert");
        for (const QVariant &value :
             {QVariant(row.policy), QVariant(row.policy_ref), QVariant(row.reason), row.choice,
              row.decision_ref, row.actor_ref})
            q.addBindValue(value);
        if (carrier == 2)
            q.addBindValue(QByteArray("original-plan"));
        if (carrier == 3)
            q.addBindValue(QByteArray("original"));
        require(q.exec() && q.numRowsAffected() == 1, "Store exactly one side row");
    }
    QSqlDatabase::removeDatabase(name);
}
// Reads the carrier through its normal entry point and returns its typed storage reason.
// Empty when the read succeeds; otherwise whether the typed failure is invalid_stored_data.
std::optional<bool> stored_refusal(File &f, int carrier) {
    std::optional<bool> reason;
    (void)f.work(
        [&](SqliteWorkContext context) -> QVariant {
            try {
                if (carrier < 2) {
                    SqliteContributionRepository repository(context);
                    auto tx = repository.begin();
                    if (carrier == 0)
                        (void)tx->find_activity({f.payment.origin, "support-v1", "s1"});
                    else
                        (void)tx->find_receipt(f.payment.support_receipt);
                    return 1;
                }
                const auto s = context.begin();
                if (carrier == 2)
                    (void)SqliteApplicationPlanStore(s).find(original_plan.plan_ref);
                else
                    (void)SqliteApplicationBundleStore(s).lookup(original);
            } catch (const SqliteContributionStorageFailure &e) {
                reason = e.reason() == SqliteContributionStorageReason::invalid_stored_data;
            } catch (const SqlitePlanStorageFailure &e) {
                reason = e.reason() == SqlitePlanStorageReason::invalid_stored_data;
            } catch (const SqliteBundleStorageFailure &e) {
                reason = e.reason() == SqliteBundleStorageReason::invalid_stored_data;
            }
            return 1;
        },
        false);
    return reason;
}

// T1046P2A-4: stage on an expired session, so a fitting input reaches the work and fails with
// stale_session while an over-limit input fails as pure input.
std::optional<SqliteBundleInputError> staged_input_error(const PreparedApplicationBundle &b,
                                                         SqliteBundleLimits limits = {}) {
    SqliteWorkSession expired;
    try {
        (void)SqliteApplicationBundleStore(expired, limits).stage(b);
    } catch (const SqliteBundleInputFailure &e) {
        return e.error();
    } catch (const SqliteWorkFailure &e) {
        require(e.error() == WorkError::stale_session, "A fitting input reaches the session");
        return std::nullopt;
    }
    throw std::runtime_error("The expired session never stages");
}
// The least owned_bytes that admits `b`, by bisection on the expired-session stage.
qsizetype least_owned_bytes(const PreparedApplicationBundle &b) {
    qsizetype low = 1, high = SqliteBundleLimits{}.owned_bytes;
    require(!staged_input_error(b, {.owned_bytes = high}), "The default limit admits the bundle");
    while (low < high) {
        const auto mid = low + (high - low) / 2;
        const auto error = staged_input_error(b, {.owned_bytes = mid});
        require(!error || error == SqliteBundleInputError::owned_byte_limit,
                "Only the owned-byte bound refuses below the default limit");
        if (error)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}
} // namespace

class Acct012StorageSettlementTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    void t1SqlCurrentStateAndSupportConditions_data() {
        QTest::addColumn<int>("vector");
        for (int i = 0; i < int(acct_012::vectors().size()); ++i)
            QTest::newRow(acct_012::vectors()[size_t(i)].name) << i;
    }

    // T1 (intended red): current state and support conditions. V3 mirrors the evidence row
    // SC08, sqlite_contributions_tests.cpp:568–572 (C1046-K-W).
    void t1SqlCurrentStateAndSupportConditions() {
        QFETCH(int, vector);
        check([&] {
            File f({}, v26());
            require_v26(f);
            const auto &v = acct_012::vectors()[size_t(vector)];
            const auto observed = observe(f, v);
            std::optional<ContributionRecord> current;
            std::optional<ContributionEvidenceRecord> support;
            normal(f.work([&](auto context) -> QVariant {
                SqliteContributionRepository repository(context);
                auto tx = repository.begin();
                current = tx->find_activity(observed.activity);
                support = tx->find_receipt(observed.receipt.id);
                tx->commit();
                return 1;
            }));
            require(current && support && support->observation.support_conditions,
                    "Read back the stored contribution and its support observation");
            require(same_settlement(current->state.conditions, v),
                    "Current contribution state keeps the exact settlement admission");
            require(same_settlement(*support->observation.support_conditions, v),
                    "Support conditions keep the exact settlement admission");
        });
    }

    void t1RetainedPlanRevision_data() { t1SqlCurrentStateAndSupportConditions_data(); }

    // Control: empty evidence references survive the plan store; V3 mirrors it (C1046-K-W).
    // Revised baseline 2 (1046.19): on the v26 head, as t1RetainedPlanRevision.
    void planEvidenceEmptyReferencesControl() {
        check([] {
            File f({}, v26());
            require_v26(f);
            auto observed = observe(f, acct_012::vectors()[0]);
            auto &evidence = observed.state.conditions.evidence_admission;
            evidence.policy_ref.clear();
            evidence.review_decision = core::EvidenceReviewDecision{
                core::EvidenceReviewChoice::accept_labelled_report, "", ""};
            std::optional<core::ApplicationPlan> plan;
            f.write([&](const auto &s) {
                File::retain_plan(
                    s, {"acct012-evidence-plan", 1},
                    File::valued_capture(observed.receipt, observed.cid, observed.state,
                                         {request(Unit::milliseconds, 1000, "main")}));
                plan = SqliteApplicationPlanStore(s).find("acct012-evidence-plan");
            });
            require(plan && plan->revisions[0].captured.contribution_state.conditions
                                    .evidence_admission == evidence,
                    "Plan revision keeps empty evidence references");
        });
    }

    // T1 (intended red): plan revision contribution state; V3 mirrors the control above.
    void t1RetainedPlanRevision() {
        QFETCH(int, vector);
        check([&] {
            File f({}, v26());
            require_v26(f);
            const auto &v = acct_012::vectors()[size_t(vector)];
            const auto observed = observe(f, v);
            const std::string plan_ref = std::string("acct012-plan-") + v.name;
            std::optional<core::ApplicationPlan> plan;
            f.write([&](const auto &s) {
                File::retain_plan(
                    s, {plan_ref, 1},
                    File::valued_capture(observed.receipt, observed.cid, observed.state,
                                         {request(Unit::milliseconds, 1000, "main")}));
            });
            f.write([&](const auto &s) { plan = SqliteApplicationPlanStore(s).find(plan_ref); });
            require(plan && plan->revisions.size() == 1, "Read back the retained plan");
            require(same_settlement(plan->revisions[0].captured.contribution_state.conditions, v),
                    "Plan revision keeps the exact settlement admission");
        });
    }

    void t1BundleContributionSnapshot_data() {
        QTest::addColumn<int>("vector");
        QTest::newRow("V1") << 0;
        QTest::newRow("V3") << 2; // present decision, empty refs: kept, not absent (C1046-K-W)
        QTest::newRow("V5-ref") << 4;
    }

    // T1 (intended red): refund bundle intent and snapshot; each input is refundable once
    // applied (paraphrase of eligibility Correction 1 l.133–139).
    void t1BundleContributionSnapshot() {
        QFETCH(int, vector);
        check([&] {
            File f({}, v26());
            require_v26(f);
            // Preconditions: the v15 setup's head after the original credit, and no refund yet.
            f.check_head(300000, 0, 40000000, 7);
            require(!f.history(), "Precondition: no refund yet, so no payment history");
            const auto v = vector == 4 ? acct_012::with_policy_ref(acct_012::vectors()[4], "sp-5")
                                       : acct_012::vectors()[size_t(vector)];
            std::optional<core::ContributionState> current;
            f.write([&](const auto &s) {
                const auto inputs = SqliteApplicationBundleStore(s).read_inputs(
                    original_plan, ApplicationSubjectKind::contribution);
                require(inputs.inputs && inputs.inputs->current_contribution,
                        "Read the fixture's applied original");
                current = inputs.inputs->current_contribution->contribution.state;
            });
            require(current->conditions.application == core::ContributionApplication::applied &&
                        current->conditions.settlement == core::SettlementGate::clear &&
                        current->payment_evidence == core::PaymentEvidence::confirmed,
                    "Precondition: the original is applied, clear and confirmed");
            auto state = *current;
            state.conditions.settlement = v.gate;
            state.conditions.settlement_admission = v.admission;
            normal(f.work([&](auto context) -> QVariant {
                SqliteContributionRepository repository(context);
                auto tx = repository.begin();
                tx->update_state(f.cid, state);
                tx->commit();
                return 1;
            }));
            const auto c = f.command("acct012-bundle", f.refund("acct012-bundle-delivery",
                                                                core::ReceiptMoney{"5.00", "EUR"}),
                                     0);
            require(same_settlement(c.expected_contribution.conditions, v),
                    "Current contribution read for the bundle keeps the settlement admission");
            Effects effects;
            effects.apply(-75000, 0, {75000});
            const auto reply = f.refund_reply(c, quarter(), effects);
            require(reply.disposition == D::applied, "The applied input is refundable");
            const auto history = f.history();
            require(history && history->refunds.size() == 1, "Read back the recorded refund");
            const auto &bundle = history->refunds[0].application;
            require(bundle.intent.expected_contribution_state &&
                        same_settlement(bundle.intent.expected_contribution_state->conditions, v),
                    "Bundle intent keeps the exact settlement admission");
            require(bundle.contribution && same_settlement(bundle.contribution->before.conditions, v),
                    "Persisted contribution snapshot keeps the exact settlement admission");
        });
    }

    // C1046-L2 (intended red; advisor 1046.18): current state below v26.
    void belowV26CurrentStateRefused() {
        check([] {
            File f;
            const auto state = admitted(f.original_state);
            refused_below_v26(f, [&](SqliteWorkContext context) {
                SqliteContributionRepository repository(context);
                auto tx = repository.begin();
                tx->update_state(f.cid, state);
                tx->commit();
            });
        });
    }

    // C1046-L2 (intended red): support conditions below v26.
    void belowV26SupportConditionsRefused() {
        check([] {
            File f;
            const auto record =
                support_observation(f, "acct012-below-v26", admitted(f.original_state));
            refused_below_v26(f, [&](SqliteWorkContext context) {
                SqliteContributionRepository repository(context);
                auto tx = repository.begin();
                tx->append_observation(record);
                tx->commit();
            });
        });
    }

    // C1046-L2 (intended red): retained plan revision below v26.
    void belowV26PlanRevisionRefused() {
        check([] {
            File f;
            auto capture = f.support_capture;
            capture.captured.event.event_ref = "acct012-below-v26-event";
            capture.captured.contribution_state = admitted(capture.captured.contribution_state);
            refused_below_v26(f, [&](SqliteWorkContext context) {
                const auto s = context.begin();
                (void)SqliteApplicationPlanStore(s).retain_initial("acct012-below-v26-plan",
                                                                   capture);
                s.commit();
            });
        });
    }

    // C1046-L2 (intended red): bundle intent and snapshot below v26.
    void belowV26BundleSnapshotRefused() {
        check([] {
            File f(OriginalCredit{.ready = true});
            const auto b = original_bundle(f, admitted(f.original_state));
            refused_below_v26(f, [&](SqliteWorkContext context) {
                const auto s = context.begin();
                (void)SqliteApplicationBundleStore(s).stage(b);
                s.commit();
            });
        });
    }

    void i1046T3StoredSideRowRefused_data() {
        QTest::addColumn<int>("carrier");
        QTest::addColumn<int>("row");
        for (int c = 0; c < int(carriers.size()); ++c)
            for (int r = 0; r < int(bad_rows().size()); ++r)
                QTest::newRow(
                    (std::string(carriers[size_t(c)]) + "/" + bad_rows()[size_t(r)].name).c_str())
                    << c << r;
    }

    // I1046-T3 (intended red; SQL Correction 1 "fails closed as a typed storage failure",
    // C1046-L "a stored row that encodes the default is invalid_stored_data"): each carrier's
    // normal read refuses an unknown code, clear with coverage (the parent gate is clear), a
    // partial decision group and the default encoding as invalid_stored_data.
    void i1046T3StoredSideRowRefused() {
        QFETCH(int, carrier);
        QFETCH(int, row);
        check([&] {
            File f({}, v26());
            require_v26(f);
            require(!stored_refusal(f, carrier), "Precondition: the carrier reads without a row");
            store_bad_row(f, carrier, bad_rows()[size_t(row)]);
            require(stored_refusal(f, carrier) == true,
                    "The carrier's read fails as invalid_stored_data");
        });
    }

    void clearWithCoverageInputRefused_data() {
        QTest::addColumn<int>("write");
        QTest::newRow("create") << 0;
        QTest::newRow("append_observation") << 1;
        QTest::newRow("update_state") << 2;
    }

    // Clarification 1.1 (intended red): clear with refund_coverage_unverified is invalid_state
    // and writes nothing.
    void clearWithCoverageInputRefused() {
        QFETCH(int, write);
        check([&] {
            File f({}, v26());
            require_v26(f);
            auto state = f.original_state;
            state.conditions.settlement = core::SettlementGate::clear;
            state.conditions.settlement_admission = {
                core::SettlementPolicy::accept_provider_settlement,
                "settlement-policy-1",
                core::UnresolvedSettlementReason::refund_coverage_unverified,
                {}};
            const auto record = support_observation(f, "acct012-clear-coverage", state);
            refused_in_work<SqliteContributionInputFailure>(
                f, SqliteContributionInputError::invalid_state,
                "Clarification 1.1: the write is refused as invalid_state",
                [&](SqliteWorkContext context) {
                    SqliteContributionRepository repository(context);
                    auto tx = repository.begin();
                    const auto &o = record.observation;
                    if (write == 0)
                        (void)tx->create(o.receipt, o.verified_activity->identity, state);
                    else if (write == 1)
                        tx->append_observation(record);
                    else
                        tx->update_state(f.cid, state);
                    tx->commit();
                });
        });
    }

    void t1046P2A4SettlementReferenceBound_data() {
        QTest::addColumn<int>("reference");
        QTest::newRow("policy_ref") << 0;
        QTest::newRow("decision_ref") << 1;
        QTest::newRow("actor_ref") << 2;
    }

    // T1046P2A-4 (intended red; C1046-L "bounds each settlement reference by reference_bytes"):
    // 4,096 bytes reach the session, 4,097 are invalid_contribution.
    void t1046P2A4SettlementReferenceBound() {
        QFETCH(int, reference);
        check([&] {
            File f(OriginalCredit{.ready = true});
            auto state = f.original_state;
            state.conditions.settlement = core::SettlementGate::unresolved;
            state.conditions.settlement_admission = acct_012::vectors()[1].admission; // V2
            auto &a = state.conditions.settlement_admission;
            auto &ref = reference == 0   ? a.policy_ref
                        : reference == 1 ? a.review_decision->decision_ref
                                         : a.review_decision->actor_ref;
            ref = std::string(4096, 'r');
            require(!staged_input_error(original_bundle(f, state)),
                    "A 4,096-byte settlement reference reaches the session");
            ref.push_back('r');
            require(staged_input_error(original_bundle(f, state)) ==
                        SqliteBundleInputError::invalid_contribution,
                    "A 4,097-byte settlement reference is invalid_contribution");
        });
    }

    void t1046P2A4SettlementByteCharge_data() {
        QTest::addColumn<int>("vector");
        QTest::addColumn<int>("charge");
        // V2: 2 (policy, reason) + 19 ("settlement-policy-2") + 1 + 10 ("decision-2") +
        // 7 ("actor-2") = 39. V4, no decision: 2 + 19 ("settlement-policy-4") = 21.
        QTest::newRow("V2") << 1 << 39;
        QTest::newRow("V4") << 3 << 21;
    }

    // T1046P2A-4 (intended red; C1046-L "counts 2 enum bytes (policy, reason) + policy_ref
    // bytes, plus 1 + decision_ref + actor_ref bytes for a present decision"; examples.md R11
    // "the Default count +"): the least admitted owned_bytes grows by exactly the charge.
    void t1046P2A4SettlementByteCharge() {
        QFETCH(int, vector);
        QFETCH(int, charge);
        check([&] {
            File f(OriginalCredit{.ready = true});
            const auto &v = acct_012::vectors()[size_t(vector)];
            auto state = f.original_state;
            state.conditions.settlement = core::SettlementGate::unresolved;
            const auto default_bytes = least_owned_bytes(original_bundle(f, state));
            state.conditions.settlement_admission = v.admission;
            require(least_owned_bytes(original_bundle(f, state)) == default_bytes + charge,
                    "The settlement admission adds exactly its charge");
        });
    }

  private:
    // PR1 E13 first quarter (refund entitlements l.86–93): Main -75000, score -10000000.
    static FinancialEntitlement quarter() {
        const auto q = fraction(1, 4);
        FinancialEntitlement p{fraction(0), fraction(5), q, false,
                               GroupedRefundEntitlement{{original, 1, CK::main_delta}, 1, 0, {},
                                                        {75000, 0}, fraction(75000), fraction(0),
                                                        -75000, 0},
                               {}};
        p.components = {{2, {original, 2, CK::score}, 0, 0, 10000000, -10000000, q,
                         fraction(10000000), fraction(0), false},
                        {3, {original, 3, CK::whole_count}, 0, 0, 0, 0, q, fraction(7, 4),
                         fraction(7, 4), false}};
        return p;
    }
};

QTEST_GUILESS_MAIN(Acct012StorageSettlementTests)
#include "storage_settlement_tests.moc"
