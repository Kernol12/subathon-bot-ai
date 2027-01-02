// SPDX-License-Identifier: GPL-3.0-or-later
// Parse the intake fixture before the server declares its ContributionReview class.
#include "../support/sqlite_intake_fixture.hpp"

#include "../../fixtures/exact_valuation_vectors.hpp"
#include "../storage_021/owning_port_fixture.hpp"
#include "../storage_035/successor_support.hpp"
#include "../support/application_port_fake.hpp"
#include "../support/sqlite_typed_work_fixture.hpp"
#include "sqlite_selected_record_read.hpp"
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
#include "../storage_035/format2/domain_advance.hpp"
#endif
#include <QProcess>
#include <subathon/core/exact_valuation.hpp>
#include <subathon/core/refund_entitlement.hpp>

namespace {
using namespace subathon::core;
namespace sql = qt_test_support::sqlite_fixture;
namespace head = storage_035_fixture;
namespace vectors = subathon::test::exact_valuation;
using Store = SqliteApplicationPlanStore;
using Initial = SqlitePlanInitialDisposition;
using Append = SqlitePlanAppendDisposition;
using Reason = SqlitePlanStorageReason;
using Input = SqlitePlanInputError;
using State = PlanValuationState;
using Revision = CapturedPlanRevision;
using History = std::vector<Revision>;

const ReceiptMoney money{"1.20", "USD"};
const ReceiptInput receipt{
    {{"p", "a"}, "n", "i"}, {"t", 1, {}, {}, {}, money, {}, {}}, {0, "c", "g", "m"}};
const HistoricalValuation old{"r", money, "CAD", "1.2000", "", "s", {}, {}, {}, {}};

// The 1.25 snapshot also pins EUR to GBP 2; `gbp` compares with that pin, USD to GBP 8/5.
ExactRetainedValuation quote(std::string key = "S", std::string spelling = "1.20",
                             ReceiptMoney amount = money, bool gbp = false) {
    const bool later = spelling == "1.25";
    EffectiveRateSnapshotInput s{
        key,
        {},
        {},
        {{{"o", "p", "c", "r", "e", {}, {}, {}, {}}, {{"EUR", "USD", spelling}}}},
        {},
        {FetchedRateConstraint{"o", 1}},
        {{{{"EUR", "1", "1"}, {"USD", later ? "5" : "6", later ? "4" : "5"}}}}};
    if (later) {
        s.overrides.push_back({"m", RateOverrideKind::pinned, "EUR", "GBP", "2", "d", "a", "x", 0});
        s.constraints.emplace_back(ManualRateConstraint{"m"});
        auto &members = s.components.front().members;
        members.insert(members.begin() + 1, RatePotentialInput{"GBP", "2", "1"});
    }
    if (gbp)
        return make_exact_retained_valuation(
            {"r", amount, "GBP", "8", "5", SnapshotValuationInput{s}});
    return make_exact_retained_valuation(
        {"r", amount, "EUR", later ? "4" : "5", later ? "5" : "6", SnapshotValuationInput{s}});
}

Revision revision(std::uint64_t n, std::optional<ExactRetainedValuation> value = {},
                  ReceiptMoney amount = money, Exact exact = 1, std::int64_t units = 1) {
    Revision r{};
    r.revision = n;
    if (n > 1) {
        r.parent_revision = n - 1;
        r.override_decision = PlanOverrideDecision{OverrideAuthority::authorized, "a", "x", "d"};
    }
    auto &c = r.captured;
    c.event = {"e", {}, "e", {7}, receipt.identity, receipt.facts, receipt.arrival, {}};
    c.event.facts.money = amount;
    auto legacy = old;
    legacy.original_money = amount;
    c.contribution_state.conditions.valuation = {true, amount, "r", false};
    c.contribution_state.conditions.evidence_admission.policy_ref = "p";
    c.valuation = {State::resolved, value ? std::nullopt : std::optional{legacy}, value};
    c.requested_effects.push_back(
        {"a", "v", "r", "t", RequestedUnit::milliseconds, true, exact, units, "x", "b"});
    return r;
}
History mixed() { return {revision(1), revision(2, quote()), revision(3), revision(4, quote())}; }

void open_writer(SqliteWriter &w, const QString &path, StorageLimits limits = setup_profile) {
    require(w.open(path, limits) == StorageError::none, "Open ordinary plan writer");
}

void seed(const QString &path, const ReceiptMoney &amount = money) {
    sql::ReceiptFixture raw(path);
    auto input = receipt;
    input.facts.money = amount;
    require(
        raw.open() &&
            raw.exec("INSERT INTO subathon_retained_configurations VALUES(X'67',X'78')") &&
            raw.exec("INSERT INTO subathon_retained_contexts VALUES(X'6D',X'78',NULL)") &&
            raw.original(sql::id_blob(7), input) &&
            raw.observation(sql::id_blob(7), 1, sql::attempt(input, ReceiptDisposition::created)),
        "Seed matching receipt and arrival references");
}

// The rows of the STORAGE-021 donor (seed_plans in storage_021/bounds_tests.cpp) in their old
// shape: receipt 1 with a configuration and a context of its own and 128 plans without a valuation.
// The domain list has them in its master, the plain list in the v21 store of P9. No case names
// them, and every refusal has to keep them.
void seed_donor_rows(const QString &path) {
    sql::ReceiptFixture raw(path);
    require(raw.open() && raw.exec("PRAGMA foreign_keys=ON"), "Open with foreign keys");
    for (const auto *row :
         {"INSERT INTO subathon_retained_configurations VALUES(X'4b',X'01')",
          "INSERT INTO subathon_retained_contexts VALUES(X'43',X'01',X'4b')",
          "INSERT INTO subathon_receipts(receipt_id,provider,source_account,identifier_namespace,"
          "opaque_id,event_type,schema_version,server_timestamp_utc_ms,connection_ref,"
          "configuration_ref,modifier_context_ref) "
          "VALUES(X'0000000000000001',X'50',X'41',X'4e',X'49',X'45',1,0,X'53',X'4b',X'43')",
          "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<128) INSERT INTO "
          "subathon_plan_headers(plan_ref,event_ref,root_event_ref,receipt_id,head_revision) "
          "SELECT CAST(printf('plan-%03d',i) AS BLOB),X'45',X'45',X'0000000000000001',"
          "X'0000000000000001' FROM n ORDER BY i",
          "INSERT INTO subathon_plan_revisions(plan_ref,revision,payment_evidence,monetary,"
          "missing_rate,review,evidence_policy,policy_ref,application,reversal,settlement,"
          "valuation_state) SELECT plan_ref,head_revision,0,0,0,0,0,X'50',0,0,0,0 "
          "FROM subathon_plan_headers ORDER BY plan_ref"})
        require(raw.exec(row), QString("Insert the donor row ") + row);
}

void write_plan(SqliteWriter &writer, const Revision &r, const std::string &ref = "P",
                std::source_location at = std::source_location::current()) {
    try {
        committed_work(writer, [&](auto s) {
            Store store(s);
            if (r.revision == 1)
                require(store.retain_initial(ref, r) == Initial::inserted, "Insert initial", at);
            else
                require(store.append(ref, r.revision - 1, r) == Append::appended, "Append next",
                        at);
        });
    } catch (const SqlitePlanInputFailure &e) {
        require(
            false,
            QString("Valid revision %1 refused at input %2").arg(r.revision).arg(int(e.error())),
            at);
    } catch (const SqlitePlanStorageFailure &e) {
        require(false, QString("Valid write refused by storage %1").arg(int(e.reason())), at);
    }
}

void read_plan(SqliteWriter &w, const History &expected, const std::string &ref = "P") {
    committed_work(w, [&](auto s) {
        require(Store(s).find(ref) == ApplicationPlan{ref, expected},
                "Whole history including all owned fields");
    });
    for (const auto &r : expected)
        committed_work(w, [&](auto s) {
            require(Store(s).find_revision(ref, r.revision) == SqlitePlanRevisionSnapshot{ref, r},
                    "Selected revision including provenance");
        });
}

// Prepare a known row without invoking the exact store writer. The old row
// supplies the same source, structural fields, children and audit. Without `write` the
// rows already exist; an empty history only seeds S.
void install(SqliteWriter &w, sql::ReceiptFixture &raw, const History &history, bool write = true) {
    for (auto r : write ? history : History{}) {
        r.captured.valuation = {State::resolved, old, {}};
        write_plan(w, r);
    }
    require(raw.exec("INSERT INTO subathon_valuation_snapshots VALUES(?,?,?)",
                     {QByteArray("S"), head::literal(vectors::rsv1_format),
                      head::literal(vectors::rsv1_s)}),
            "Seed frozen S");
    for (const auto &r : history)
        if (r.captured.valuation.exact)
            require(
                raw.exec("UPDATE subathon_plan_revisions SET historical_resolution_ref=NULL,"
                         "historical_original_decimal=NULL,historical_currency=NULL,comparison_"
                         "currency=NULL,"
                         "effective_rate_decimal=NULL,fetched_rate_decimal=NULL,snapshot_ref=NULL,"
                         "valuation_format=1,exact_format_ref=?,exact_document=?,exact_snapshot_"
                         "ref=X'53' "
                         "WHERE plan_ref=X'50' AND revision=?",
                         {head::literal(vectors::evk1_format), head::literal(vectors::evk1_e1),
                          sql::id_blob(r.revision)}),
                "Install literal EVK1");
}

void storage_error(SqliteWriter &w, Reason expected, auto call,
                   WorkError outer = WorkError::work_exception) {
    std::optional<Reason> caught;
    const auto result = w.run_idle_owner_work([&](auto context) {
        auto s = context.begin();
        try {
            call(s);
        } catch (const SqlitePlanStorageFailure &e) {
            caught = e.reason();
            throw;
        }
        return QVariant(1);
    });
    require(caught == expected && result.transaction == TransactionOutcome::rolled_back &&
                !result.value && result.error == outer,
            QString("Expected storage %1 and rollback, got %2, work %3")
                .arg(int(expected))
                .arg(caught ? int(*caught) : -1)
                .arg(int(result.error)));
}

void attempt(const Store &store, const Revision &r) {
    if (r.revision == 1)
        (void)store.retain_initial("P", r);
    else
        (void)store.append("P", 1, r);
}

// Consume the sole statement first. Any SQL by the port would poison
// this transaction and prevent the successful commit.
void input_error(SqliteWriter &w, const Revision &r, Input expected) {
    committed_work(w, [&](auto s) {
        (void)s.execute({"SELECT 1", {}});
        auto call = [&] { attempt(Store(s), r); };
        try {
            sql::expect_input_error<SqlitePlanInputFailure>(call, expected, "Wrong input reason",
                                                            "Missing input refusal");
        } catch (const SqlitePlanStorageFailure &e) {
            require(false,
                    QString("SQL attempted before input refusal, reason %1").arg(int(e.reason())));
        }
    });
}

void check_damage(SqliteWriter &w, sql::ReceiptFixture &raw, const QString &damage, Reason error) {
    const History good{revision(1, quote())};
    install(w, raw, good);
    require(raw.exec(damage) && raw.scalar("SELECT changes()").toInt() == 1, "Damage one row");
    for (bool full : {true, false})
        storage_error(w, error, [&](auto s) {
            if (full)
                (void)Store(s).find("P");
            else
                (void)Store(s).find_revision("P", 1);
        });
}

// #1564: the owning readers above the plan store.
using Subject = ApplicationSubjectKind;
using BundleReason = SqliteBundleStorageReason;
using HoldReason = SqliteHoldStorageReason;

// The one committed original of receipt 7 on P1: A at Main 10000 to B, one time addition.
PreparedApplicationBundle original(Exact exact = 1, std::int64_t units = 1) {
    PreparedApplicationBundle b;
    b.intent.operation = {"test", "original"};
    b.intent.subject_kind = Subject::receipt;
    b.intent.receipt_id = {7};
    b.intent.plan = {"P", 1};
    b.intent.expected_state_token = "A";
    b.intent.choices = {"i", "x"};
    b.advanced_before = {"A", {"E", "active"},
                         "W", {TimerLifecycle::Active, CountdownPhase::Main, 10000, 0, false},
                         0,   {}};
    b.after = b.advanced_before;
    b.after.token = "B";
    b.after.timer.main_remaining_ms += units;
    b.effects.push_back({1,
                         ApplicationArithmeticRole::time_addition,
                         RequestedUnit::milliseconds,
                         exact,
                         units,
                         exact - units,
                         {},
                         {},
                         {},
                         "t",
                         {{ApplicationComponentKind::main_delta, units, {}},
                          {ApplicationComponentKind::debt_delta, 0, {}},
                          {ApplicationComponentKind::cap_limited_time, 0, {}}}});
    b.result = {"r", "y"};
    b.audit.envelope = {"a", "z"};
    return b;
}
void check_effect(const ApplicationEffect &e, Exact exact, std::int64_t units, Exact residual) {
    const auto component = [&](std::size_t n, ApplicationComponentKind kind, std::int64_t value) {
        const auto &c = e.components[n];
        return c.kind == kind && c.units == value && !c.target_ref;
    };
    require(
        e.request_ordinal == 1 && e.arithmetic_role == ApplicationArithmeticRole::time_addition &&
            e.unit == RequestedUnit::milliseconds && e.exact_requested_units == exact &&
            e.requested_units == units && e.rounding_residual == residual && !e.maximum_main_ms &&
            !e.deficit_policy && !e.deficit_disposition && e.application_explanation == "t" &&
            e.components.size() == 3 && component(0, ApplicationComponentKind::main_delta, units) &&
            component(1, ApplicationComponentKind::debt_delta, 0) &&
            component(2, ApplicationComponentKind::cap_limited_time, 0),
        "The one retained time addition");
}
void check_original(const RecordedApplicationBundle &v) {
    const auto &i = v.intent;
    const auto envelope = [](const ApplicationEnvelope &e, const char *format, const char *text) {
        return e.format_ref == format && e.document == text;
    };
    require(i.operation.operation_scope == "test" && i.operation.operation_ref == "original" &&
                i.kind == ApplicationOperationKind::original &&
                i.subject_kind == Subject::receipt && i.receipt_id.value == 7 &&
                !i.contribution_id && i.plan.plan_ref == "P" && i.plan.revision == 1 &&
                i.expected_state_token == "A" && !i.expected_contribution_state &&
                envelope(i.choices, "i", "x") && !i.reversal_ref,
            "Every field of the original intent");
    check_state(v.persisted_head);
    check_state(v.advanced_before);
    check_state(v.after, "B", 10001);
    require(v.advance_explanation.empty() && !v.contribution && v.effects.size() == 1 &&
                v.jobs.empty() && v.transitions.empty() && v.reversals.empty() &&
                envelope(v.result, "r", "y") && !v.audit.actor_ref && !v.audit.decision_ref &&
                !v.audit.reason && envelope(v.audit.envelope, "a", "z"),
            "Every remaining field of the original record");
    check_effect(v.effects.front(), 1, 1, 0);
}
void stage(SqliteWriter &w, const PreparedApplicationBundle &b) {
    exact_work(w, [&](auto s) {
        require(SqliteApplicationBundleStore(s).stage(b).disposition ==
                    SqliteBundleStageDisposition::staged,
                "Stage the original");
    });
}
// Reopens the copy, applies `change` to one row and runs `body(writer)`, which must leave every
// table as it was. The change comes after the open because an opening writer already refuses a
// broken CHECK or foreign key.
void unchanged(const DisposableFile &db, auto body, const QString &change = {},
               const QList<QVariant> &values = {}) {
    sql::ReceiptFixture raw(db.path());
    require(raw.open(), "Open disposable observer");
    SqliteWriter w;
    open_writer(w, db.path());
    require(change.isEmpty() ||
                (raw.exec("PRAGMA ignore_check_constraints=ON") && raw.exec(change, values) &&
                 raw.scalar("SELECT changes()").toInt() == 1),
            "Change one stored row");
    const auto before = raw.snapshot();
    body(w);
    require(raw.snapshot() == before, "The database is unchanged");
}

struct ServicePorts final : qt_test_support::ApplicationPortFake {
    using View = const ApplicationReferenceReadView &;
    using Command = const OriginalApplicationCommand &;
    using Inputs = const ApplicationBundleInputs &;
    using Policy = const BoundApplicationPolicy &;
    bool later = false; // Any port call after the access grant.
    ApplicationUnavailable unexpected() {
        later = true;
        return {"unexpected"};
    }
    AccessDecision check(View, Command) override { return ApplicationAccessAllowed{"grant"}; }
    bool disclose_application(View, Command, const RecordedApplicationBundle &) override {
        return !(later = true);
    }
    bool disclose_holds(View, Command, const ApplicationHoldActiveSet &) override {
        return !(later = true);
    }
    PolicyResolution resolve(View, Command, Inputs, const AccessDecision &) override {
        return unexpected();
    }
    ClockResolution observe(View, Command, Inputs, Policy) override { return unexpected(); }
    ActionResolution prepare(View, Command, Inputs, Policy,
                             const ApplicationCalculatedProposal &) override {
        return unexpected();
    }
    ReferenceResolution issue(ApplicationReferencePurpose,
                              const ApplicationReferenceBinding &) override {
        return unexpected();
    }
};
// Answers every port so that receipt 7 can be applied on state A with the document `state_a`.
struct AnsweringPorts final : qt_test_support::ApplicationPortFake {
    using View = const ApplicationReferenceReadView &;
    using Command = const OriginalApplicationCommand &;
    using Inputs = const ApplicationBundleInputs &;
    using Policy = const BoundApplicationPolicy &;
    AccessDecision check(View, Command) override { return ApplicationAccessAllowed{"grant"}; }
    bool disclose_application(View, Command, const RecordedApplicationBundle &) override {
        return true;
    }
    bool disclose_holds(View, Command, const ApplicationHoldActiveSet &) override { return true; }
    PolicyResolution resolve(View, Command c, Inputs, const AccessDecision &) override {
        BoundApplicationPolicy p;
        p.operation = c.operation;
        p.source = {c.subject_kind, c.receipt_id, c.contribution_id};
        p.plan = c.plan;
        p.checked_state_token = "A";
        p.configuration_ref = "W";
        p.permission_revision_ref = "grant";
        p.policy_revision_ref = "p";
        p.pause_recovery_revision = "running";
        p.admission.disposition = ApplicationPolicyAdmission::allow_active;
        return p;
    }
    ClockResolution observe(View, Command, Inputs, Policy) override {
        return ApplicationClockObservation{"L", "o", "W", "p", "A", 1000, {}};
    }
    ActionResolution prepare(View, Command, Inputs, Policy,
                             const ApplicationCalculatedProposal &) override {
        return PreparedApplicationActions{};
    }
    ReferenceResolution issue(ApplicationReferencePurpose purpose,
                              const ApplicationReferenceBinding &binding) override {
        const bool after = purpose == ApplicationReferencePurpose::after_state;
        return IssuedApplicationReference{binding, after ? "B" : "C"};
    }
};
// State A of W1 as the service's own document, written by hand: configuration W, no basis, clock
// lineage L, observation o at 1000 without segments, policy p, Active, Main 10000, no debt.
const QByteArray state_a = QByteArray::fromHex("53415331"
                                               "0000000157"
                                               "00"
                                               "000000014c"
                                               "000000016f"
                                               "00000000000003e8"
                                               "00000000"
                                               "0000000170"
                                               "01"
                                               "00"
                                               "0000000000002710"
                                               "0000000000000000"
                                               "00"
                                               "0000000000000000"
                                               "00000000");
// Every field of two stored originals without jobs, transitions, contribution and reversals.
bool same_record(const RecordedApplicationBundle &a, const RecordedApplicationBundle &b) {
    const auto envelope = [](const ApplicationEnvelope &x, const ApplicationEnvelope &y) {
        return x.format_ref == y.format_ref && x.document == y.document;
    };
    const auto state = [&](const ApplicationStateSnapshot &x, const ApplicationStateSnapshot &y) {
        return x.token == y.token && envelope(x.envelope, y.envelope) &&
               x.configuration_ref == y.configuration_ref &&
               x.timer.lifecycle == y.timer.lifecycle && x.timer.phase == y.timer.phase &&
               x.timer.main_remaining_ms == y.timer.main_remaining_ms &&
               x.timer.grace_remaining_ms == y.timer.grace_remaining_ms &&
               x.timer.awaiting_confirmation == y.timer.awaiting_confirmation &&
               x.time_debt_ms == y.time_debt_ms && x.balances.empty() && y.balances.empty();
    };
    const auto component = [](const ApplicationComponent &x, const ApplicationComponent &y) {
        return x.kind == y.kind && x.units == y.units && x.target_ref == y.target_ref;
    };
    const auto effect = [&](const ApplicationEffect &x, const ApplicationEffect &y) {
        return x.request_ordinal == y.request_ordinal && x.arithmetic_role == y.arithmetic_role &&
               x.unit == y.unit && x.exact_requested_units == y.exact_requested_units &&
               x.requested_units == y.requested_units &&
               x.rounding_residual == y.rounding_residual &&
               x.maximum_main_ms == y.maximum_main_ms && x.deficit_policy == y.deficit_policy &&
               x.deficit_disposition == y.deficit_disposition &&
               x.application_explanation == y.application_explanation &&
               std::ranges::equal(x.components, y.components, component);
    };
    const auto none = [](const RecordedApplicationBundle &v) {
        return v.jobs.empty() && v.transitions.empty() && !v.contribution && v.reversals.empty();
    };
    const auto &i = a.intent, &j = b.intent;
    return i.operation.operation_scope == j.operation.operation_scope &&
           i.operation.operation_ref == j.operation.operation_ref && i.kind == j.kind &&
           i.subject_kind == j.subject_kind && i.receipt_id == j.receipt_id &&
           i.contribution_id == j.contribution_id && i.plan.plan_ref == j.plan.plan_ref &&
           i.plan.revision == j.plan.revision && i.expected_state_token == j.expected_state_token &&
           i.expected_contribution_state == j.expected_contribution_state &&
           envelope(i.choices, j.choices) && i.reversal_ref == j.reversal_ref &&
           state(a.persisted_head, b.persisted_head) &&
           state(a.advanced_before, b.advanced_before) && state(a.after, b.after) &&
           a.advance_explanation == b.advance_explanation &&
           std::ranges::equal(a.effects, b.effects, effect) && none(a) && none(b) &&
           envelope(a.result, b.result) && a.audit.actor_ref == b.audit.actor_ref &&
           a.audit.decision_ref == b.audit.decision_ref && a.audit.reason == b.audit.reason &&
           envelope(a.audit.envelope, b.audit.envelope);
}
// The work and the service completion of `command` on the real writer.
struct Submitted {
    std::optional<SqliteWorkResult> work;
    ApplicationServiceCompletion service;
};
Submitted submit(SqliteWriter &w, const OriginalApplicationCommand &command,
                 qt_test_support::ApplicationPortFake &fake, ApplicationServiceLimits limits = {}) {
    auto ports = fake.ports();
    const auto result = std::make_shared<Submitted>();
    const OriginalApplicationService service(w, ports, limits);
    auto pair = service.make_work(command, [result](auto c) { result->service = std::move(c); });
    require(w.enqueue_work(std::move(pair.body),
                           [result, done = std::move(pair.completion)](auto raw) {
                               done(raw);
                               result->work = std::move(raw);
                           }) == StorageError::none &&
                QTest::qWaitFor([result] { return result->work.has_value(); }, 10000),
            "The real writer completes the service work");
    return *result;
}
Submitted submit(SqliteWriter &w, const OriginalApplicationCommand &command) {
    ServicePorts fake;
    const auto result = submit(w, command, fake);
    require(!fake.later, "No port call follows the failed read");
    return result;
}

void restart_check(const QString &path) {
    SqliteWriter w;
    open_writer(w, path);
    const History durable{revision(1), revision(2, quote())};
    read_plan(w, durable);
    committed_work(w, [&](auto s) {
        require(Store(s).append("P", 1, durable.back()) == Append::stale_head,
                "Repeated append is stale");
    });
    read_plan(w, durable);
}

class ExactPlanStore final : public QObject {
    Q_OBJECT
    DisposableFile master;
    // #1564, both with the 128 plans: release 1 on the domain list, v23 on the plain one.
    DisposableFile w1;    // With the W1 state.
    DisposableFile ports; // With W1, capture A, P1-P3 and hold-1 to hold-3.
    QByteArray w1_seal, ports_seal;

    void scenario(auto test, StorageLimits limits = setup_profile) {
        head::row([&] {
            DisposableFile db;
            master.copy_to(db);
            SqliteWriter w;
            open_writer(w, db.path(), limits);
            sql::ReceiptFixture raw(db.path());
            require(raw.open(), "Open disposable observer");
            try {
                test(w, raw, db);
            } catch (const SqlitePlanInputFailure &e) {
                require(false, QString("Unexpected input refusal %1").arg(int(e.error())));
            } catch (const SqlitePlanStorageFailure &e) {
                require(false, QString("Unexpected storage refusal %1").arg(int(e.reason())));
            }
        });
    }
    void limited(auto test) {
        auto limits = setup_profile;
        limits.statements_per_batch = 1;
        scenario([&](auto &w, auto &, auto &) { test(w); }, limits);
    }

    // Capture A with exact P2, and with exact P3 too when `both`.
    void exact_ports(DisposableFile &db, bool both = false) {
        ports.copy_to(db);
        install_exact(db, 2, true);
        if (both)
            install_exact(db, 3, false);
    }
    // W1 and receipt 7 with `plan` as P1. Without `plan` the exact P1 of quote().
    void receipt_store(DisposableFile &db, const Revision &plan = revision(1, quote()),
                       const ReceiptMoney &amount = money) {
        w1.copy_to(db);
        seed(db.path(), amount);
        SqliteWriter w;
        open_writer(w, db.path());
        write_plan(w, plan);
        shutdown_writer(w);
    }
    // The original is staged on legacy P1; then P1 gets the exact cells of E1.
    void converted(DisposableFile &db) {
        const History exact{revision(1, quote())};
        receipt_store(db, revision(1));
        SqliteWriter w;
        open_writer(w, db.path());
        stage(w, original());
        exact_work(w, [](auto s) {
            const auto v = SqliteApplicationBundleStore(s).lookup({"test", "original"});
            require(v.has_value(), "Legacy control");
            check_original(*v);
        });
        sql::ReceiptFixture raw(db.path());
        require(raw.open(), "Open the converted copy");
        install(w, raw, exact, false);
        read_plan(w, exact);
        shutdown_writer(w);
    }

  private slots:
    // #738: one program for each list. On the domain list P1-P8 and P10-P19 run on one store that
    // took two receipts and 128 plans from release 1 to version 3, and the readers above the plan
    // store on two stopped stores of release 1 from the program of the guard. The plain list has P9
    // and, until their makers go, the two stores of version 23.
    void initTestCase() {
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
        head::row([&] {
            namespace domain = storage_035_domain;
            DisposableFile file;
            domain::build(file, 1);
            seed_donor_rows(file.path());
            seed(file.path());
            SqliteWriter w;
            open_writer(w, file.path());
            { // As the writer has opened it, before the steps.
                sql::ReceiptFixture raw(file.path());
                require(raw.open(), "Observe version 1");
                // Each receipt with its configuration, its context and the number of its plans.
                expect_rows(
                    raw.rows("SELECT concat_ws(' ',hex(receipt_id),quote(c.reference),"
                             "quote(c.document),quote(m.reference),quote(m.document),"
                             "quote(m.configuration_ref),(SELECT count(*) FROM "
                             "subathon_plan_headers h WHERE h.receipt_id=r.receipt_id)) "
                             "FROM subathon_receipts r JOIN subathon_retained_configurations c "
                             "ON c.reference=r.configuration_ref JOIN subathon_retained_contexts m "
                             "ON m.reference=r.modifier_context_ref ORDER BY receipt_id"),
                    {{"0000000000000001 X'4B' X'01' X'43' X'01' X'4B' 128"},
                     {"0000000000000007 X'67' X'78' X'6D' X'78' NULL 0"}},
                    "Two receipts, each with its own configuration and context");
                require(raw.count("subathon_receipts") == 2 &&
                            raw.count("subathon_retained_configurations") == 2 &&
                            raw.count("subathon_retained_contexts") == 2,
                        "No other receipt, configuration or context");
                require(raw.count("subathon_receipt_attempts") == 1 &&
                            raw.count("subathon_plan_revisions") == 128 &&
                            raw.scalar("SELECT count(*) FROM subathon_plan_revisions WHERE "
                                       "valuation_state=0 AND parent_revision IS NULL")
                                    .toInt() == 128,
                        "One arrival and 128 revisions without a valuation");
            }
            domain::advance(w, file.path(), 1); // Every row keeps its bytes.
            file.copy_to(master);
            for (const auto &[kind, store] : {std::pair{"clock", &w1}, { "owning", &ports }})
                require(QProcess::execute(SUBATHON_GUARD_PROGRAM,
                                          {"--export-h1", kind, store->path()}) == 0,
                        QString("The guard writes the stopped release 1 with the rows of ") + kind);
            w1_seal = w1.seal(), ports_seal = ports.seal();
        });
#else
        head::row([&] {
            for (bool owning : {false, true}) {
                Fixture f(RATES_009_DONOR);
                if (owning)
                    seed_owning_ports(f);
                else
                    require(std::get<SqliteBundleInitialDisposition>(attempt_w1(f.writer)) ==
                                SqliteBundleInitialDisposition::inserted,
                            "Ordinary W1 on v22");
                commit_v23(f);
                shutdown_writer(f.writer);
                f.file.copy_to(owning ? ports : w1);
            }
        });
#endif
    }
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
    void cleanupTestCase() {
        head::row([&] {
            require(w1.seal() == w1_seal && ports.seal() == ports_seal,
                    "No case changes the two stores of release 1");
        });
    }
#else
  private:
#endif
    void P1_inverse() {
        scenario([](auto &w, auto &raw, auto &db) {
            const History h{revision(1, quote()), revision(2, quote())};
            for (const auto &r : h)
                write_plan(w, r);
            shutdown_writer(w);
            const auto rows = raw.rows(
                "SELECT valuation_format,exact_format_ref,exact_document,exact_snapshot_ref,"
                "historical_resolution_ref,historical_original_decimal,historical_currency,"
                "comparison_currency,"
                "effective_rate_decimal,fetched_rate_decimal,snapshot_ref,rate_source_ref,rate_"
                "timestamp_utc_ms,"
                "fetch_timestamp_utc_ms,manual_decision_ref FROM subathon_plan_revisions WHERE "
                "plan_ref=X'50'");
            require(rows.size() == 2, "Both exact rows");
            for (const auto &row : rows)
                require(row[0].toInt() == 1 &&
                            row[1].toByteArray() == head::literal(vectors::evk1_format) &&
                            row[2].toByteArray() == head::literal(vectors::evk1_e1) &&
                            row[3].toByteArray() == "S" &&
                            std::all_of(row.begin() + 4, row.end(),
                                        [](const auto &v) { return v.isNull(); }),
                        "EVK1 and eleven NULLs");
            expect_rows(raw.rows("SELECT * FROM subathon_valuation_snapshots"),
                        {{QByteArray("S"), head::literal(vectors::rsv1_format),
                          head::literal(vectors::rsv1_s)}},
                        "Frozen RSV1");
            SqliteWriter reopened;
            open_writer(reopened, db.path());
            read_plan(reopened, h);
        });
    }
    void P2_identityAndManual() {
        scenario([](auto &w, auto &raw, auto &db) {
            History h{revision(1, make_exact_retained_valuation(
                                      {"r", money, "USD", "1", "1", IdentityValuationBasis{}}))};
            for (auto time : {std::optional<std::int64_t>{}, std::optional<std::int64_t>{0}})
                h.push_back(revision(h.size() + 1,
                                     make_exact_retained_valuation(
                                         {"r", money, "EUR", "5", "6",
                                          ManualValuationBasis{"EUR", "USD", "1.2000", "decision",
                                                               "actor", "reason", time}})));
            for (const auto &r : h)
                write_plan(w, r);
            shutdown_writer(w);
            require(raw.count("subathon_valuation_snapshots") == 0 &&
                        raw.scalar("SELECT count(*) FROM subathon_plan_revisions WHERE "
                                   "plan_ref=X'50' AND valuation_format=1 "
                                   "AND exact_snapshot_ref IS NULL")
                                .toInt() == 3,
                    "No snapshot for identity or manual");
            SqliteWriter reopened;
            open_writer(reopened, db.path());
            read_plan(reopened, h);
        });
    }
    void P3_mixedHistory() {
        scenario([](auto &w, auto &raw, auto &) {
            const auto h = mixed();
            const auto legacy = [&] {
                return raw.rows("SELECT * FROM subathon_plan_revisions WHERE plan_ref=X'50' "
                                "AND valuation_format=0 ORDER BY revision");
            };
            SqlRows before;
            for (const auto &r : h) {
                write_plan(w, r);
                if (r.captured.valuation.historical) {
                    const auto rows = legacy();
                    require(rows.size() == before.size() + 1, "One additional format-zero row");
                    before.append(rows.last());
                }
                expect_rows(legacy(), before, "Preserve earlier legacy rows byte for byte");
            }
            read_plan(w, h);
        });
    }
    void P4_exactAnchor() {
        scenario([](auto &w, auto &raw, auto &) {
            const History h{revision(1, quote()), revision(2)};
            install(w, raw, {h.front()});
            write_plan(w, h.back());
            read_plan(w, h);
        });
    }
    void P5_sharedSnapshot() {
        scenario([](auto &w, auto &raw, auto &) {
            install(w, raw, {revision(1, quote())});
            write_plan(w, revision(1, quote()), "Q");
            require(raw.count("subathon_valuation_snapshots") == 1, "Reuse S");
            read_plan(w, {revision(1, quote())}, "Q");
            const auto before = raw.snapshot();
            for (auto n : {1, 2}) {
                const auto changed = revision(n, quote("S", "1.2000"));
                storage_error(w, Reason::snapshot_identity_conflict, [&](auto s) {
                    (void)s.execute(
                        {"INSERT INTO subathon_retained_configurations VALUES(X'78',X'79')", {}});
                    if (n == 1)
                        (void)Store(s).retain_initial("R", changed);
                    else
                        (void)Store(s).append("P", 1, changed);
                });
                require(raw.snapshot() == before,
                        "Conflict rolls back every table, including caller writes");
            }
        });
    }
    void P6_laterFacts() {
        scenario([](auto &w, auto &raw, auto &) {
            const History h{revision(1, quote())};
            install(w, raw, h);
            const auto earlier = [&] {
                return QList<SqlRows>{
                    raw.rows("SELECT * FROM subathon_plan_revisions WHERE plan_ref=X'50'"),
                    raw.rows("SELECT * FROM subathon_valuation_snapshots WHERE snapshot_ref=X'53'"),
                    raw.rows("SELECT * FROM subathon_plan_requests WHERE plan_ref=X'50'")};
            };
            const auto before = earlier();
            const auto later = revision(1, quote("S2", "1.25"));
            write_plan(w, later, "Q");
            read_plan(w, {later}, "Q");
            require(earlier() == before, "Later observation and override preserve retained bytes");
            read_plan(w, h);
        });
    }
    void P7_statePriority() {
        limited([](auto &w) {
            for (auto n : {1, 2}) {
                auto both = revision(n, quote());
                both.captured.valuation.historical = old;
                auto neither = revision(n);
                neither.captured.valuation.historical.reset();
                auto other = revision(n, quote());
                other.captured.valuation.state = State::not_applicable;
                auto missing = other;
                missing.captured.valuation.state = State::missing_historical;
                missing.captured.requested_effects.clear();
                auto dependent = neither;
                dependent.captured.valuation.state = State::missing_historical;
                for (auto r : {both, neither, other, missing, dependent}) {
                    input_error(w, r, Input::invalid_valuation);
                    auto bad = r;
                    bad.rules.push_back({std::string(4097, 'a'), "v", true, "x"});
                    input_error(w, bad, Input::invalid_valuation);
                    bad = r;
                    bad.modifiers.push_back({std::string(4097, 'a'), "i", "t", "g", "o", "p", "1"});
                    input_error(w, bad, Input::invalid_valuation);
                    bad = r;
                    bad.captured.requested_effects = revision(n).captured.requested_effects;
                    bad.captured.requested_effects[0].requires_historical_valuation =
                        r == dependent;
                    bad.captured.requested_effects[0].action_ref.assign(4097, 'a');
                    input_error(w, bad, Input::invalid_valuation);
                }
            }
        });
    }
    void P8_exactProjectionPriority() {
        limited([](auto &w) {
            for (auto n : {1, 2}) {
                auto amount = revision(n, quote());
                amount.captured.event.facts.money->original_decimal = "1.2";
                auto currency = revision(n, quote());
                currency.captured.event.facts.money->currency = "GBP";
                auto resolution = revision(n, quote());
                resolution.captured.contribution_state.conditions.valuation.resolution_ref =
                    "other";
                for (auto r : {amount, currency, resolution}) {
                    input_error(w, r, Input::invalid_exact_valuation);
                    r.rules.push_back({std::string(4097, 'a'), "v", true, "x"});
                    input_error(w, r, Input::invalid_exact_valuation);
                }
            }
        });
    }
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
  private:
#else
  private slots:
#endif
    void P9_oldSchemas() {
        for (bool plan4 : {true, false})
            head::row([&] {
                DisposableFile db;
                if (plan4)
                    require(sql::install_with_owned_completion(
                                db.path(), setup_profile, application_plan_repository_manifest),
                            "Install plan-4 fixture");
                else {
                    // v21 from the public runner. Against v22 it lacks only the clock objects, and
                    // neither has the valuation columns.
                    SqliteWriter writer;
                    open_writer(writer, db.path());
                    expect_current(
                        migrate(writer, request(MigrationMode::advance,
                                                milestone_slot_interruption_repository_manifest())),
                        21, 21);
                    shutdown_writer(writer);
                    seed_donor_rows(db.path());
                }
                seed(db.path());
                sql::ReceiptFixture raw(db.path());
                require(raw.open(), "Observe old schema");
                {
                    SqliteWriter control;
                    open_writer(control, db.path());
                    write_plan(control, revision(1));
                    write_plan(control, revision(2), "P");
                    read_plan(control, {revision(1), revision(2)});
                }
                for (auto n : {1, 2}) {
                    const auto before = raw.snapshot();
                    {
                        auto limits = setup_profile;
                        limits.statements_per_batch = 1;
                        SqliteWriter w;
                        open_writer(w, db.path(), limits);
                        storage_error(w, Reason::unsupported_valuation_schema, [&](auto s) {
                            (void)s.execute({"SELECT 1", {}});
                            if (n == 1)
                                (void)Store(s).retain_initial("Q", revision(1, quote()));
                            else
                                (void)Store(s).append("P", 2, revision(3, quote()));
                        });
                        require(raw.snapshot() == before, "No old schema change");
                    }
                }
            });
    }
#ifdef SUBATHON_SUCCESSOR_DOMAIN_LIST
  private slots:
#else
  private:
#endif
    void P10_corruptClosure() {
        // The baseline refuses even the undamaged row. Check the healthy
        // control separately so every corruption is exercised on its own.
        scenario([](auto &w, auto &raw, auto &) {
            const History good{revision(1, quote())};
            install(w, raw, good);
            read_plan(w, good);
        });
        for (auto damage :
             {"DELETE FROM subathon_valuation_snapshots",
              "UPDATE subathon_plan_revisions SET "
              "exact_document=CAST(substr(exact_document,1,46)||X'54' AS BLOB) WHERE "
              "valuation_format=1",
              "UPDATE subathon_plan_revisions SET exact_document=substr(exact_document,1,46) WHERE "
              "valuation_format=1",
              "UPDATE subathon_plan_revisions SET exact_document=CAST(exact_document||X'00' AS "
              "BLOB) WHERE valuation_format=1"})
            scenario([&](auto &w, auto &raw, auto &) {
                check_damage(w, raw, damage, Reason::invalid_stored_data);
            });
    }
    void P11_unknownFormat() {
        for (auto damage :
             {"UPDATE subathon_plan_revisions SET exact_format_ref=X'78' WHERE valuation_format=1",
              "UPDATE subathon_valuation_snapshots SET format_ref=X'78'"})
            scenario([&](auto &w, auto &raw, auto &) {
                check_damage(w, raw, damage, Reason::unsupported_valuation_format);
            });
    }
    void P12_resultBudget() {
        scenario([](auto &w, auto &raw, auto &db) {
            const auto h = mixed();
            install(w, raw, h);
            shutdown_writer(w);
            // Writer triples: header, receipt, two retained records, summary;
            // four scalars, parent/audit, legacy data, requests, EVK1 and RSV1.
            constexpr auto need = 215 + 589 + 172 + 134 + 4 * 1028 + 3 * 14 + 2 * 18 +
                                  4 * (93 + 421) + 2 * (172 + 260);
            for (auto bytes : {need - 1, need}) {
                auto limits = setup_profile;
                limits.result_value_bytes = bytes;
                SqliteWriter reader;
                open_writer(reader, db.path(), limits);
                if (bytes == need)
                    committed_work(reader, [&](auto s) {
                        require(Store(s).find("P") == ApplicationPlan{"P", h},
                                "Exact result boundary");
                    });
                else
                    storage_error(
                        reader, Reason::result_limit, [](auto s) { (void)Store(s).find("P"); },
                        WorkError::result_limit);
            }
        });
    }
    void P13_atomicFailure() {
        for (auto fault : {"AFTER INSERT ON subathon_valuation_snapshots",
                           "AFTER INSERT ON subathon_plan_revisions WHEN NEW.valuation_format=1",
                           "BEFORE UPDATE ON subathon_plan_headers"})
            scenario([&](auto &w, auto &raw, auto &) {
                const bool append = QString(fault).startsWith("BEFORE");
                if (append)
                    write_plan(w, revision(1));
                require(
                    raw.exec(
                        QString(
                            "CREATE TRIGGER fail_plan %1 BEGIN SELECT RAISE(ABORT,'fault'); END")
                            .arg(fault)),
                    "Install disposable SQL fault");
                const auto before = raw.snapshot();
                const auto r = revision(append ? 2 : 1, quote());
                storage_error(
                    w, Reason::sql_failure,
                    [&](auto s) {
                        (void)s.execute(
                            {"INSERT INTO subathon_retained_configurations VALUES(X'78',X'79')",
                             {}});
                        attempt(Store(s), r);
                    },
                    WorkError::sql_failure);
                require(raw.snapshot() == before && raw.released(),
                        "No partial plan, snapshot or caller write");
                require(raw.exec("DROP TRIGGER fail_plan"), "Clear disposable fault");
                write_plan(w, r);
                read_plan(w, append ? History{revision(1), r} : History{r});
            });
    }
    void P14_unknownCommit() {
        head::row([&] {
            DisposableFile db;
            master.copy_to(db);
            {
                SqliteWriter w;
                open_writer(w, db.path());
                write_plan(w, revision(1));
                using namespace subathon::server::testing;
                require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                            w, WorkControlFault::lose_next_commit_ack) == StorageError::none,
                        "Arm actual commit acknowledgement loss");
                bool staged = false;
                const auto result = w.run_idle_owner_work([&](auto context) {
                    const auto s = context.begin();
                    staged = Store(s).append("P", 1, revision(2, quote())) == Append::appended;
                    s.commit();
                    return QVariant(1);
                });
                require(staged && result.transaction == TransactionOutcome::outcome_unknown &&
                            result.error == WorkError::uncertain_outcome && !result.value,
                        "Unknown append, no payload");
                require(w.enqueue({{"PRAGMA foreign_keys", {}}}, [](auto) {}) ==
                            StorageError::shutting_down,
                        "The writer is fail-closed after an unknown outcome");
            }
            QProcess child;
            child.start(QCoreApplication::applicationFilePath(), {"--reconcile", db.path()});
            require(child.waitForFinished(30000) && child.exitStatus() == QProcess::NormalExit &&
                        child.exitCode() == 0,
                    "New process reconciles actual state and stale retry");
        });
    }
    void P15_candidateLimit() {
        limited([](auto &w) {
            for (auto n : {1, 2}) {
                auto r = revision(n, quote());
                r.rules.assign(4, {"r", "v", true, std::string(262144, 'x')});
                input_error(w, r, Input::valuation_resource_limit);
            }
        });
    }
    void P16_dispositions() {
        scenario([](auto &w, auto &raw, auto &) {
            const auto initial = revision(1, quote());
            install(w, raw, {initial});
            const auto before = raw.snapshot();
            committed_work(w, [&](auto s) {
                Store store(s);
                const auto count = s.execute({"SELECT total_changes()", {}});
                require(store.retain_initial("P", initial) == Initial::already_present,
                        "Idempotent exact retain");
                require(store.retain_initial("P", revision(1, quote("T"))) == Initial::conflict,
                        "Different snapshot");
                require(store.append("P", 0, revision(2, quote("U"))) == Append::stale_head,
                        "Stale");
                require(store.append("P", 1, revision(3, quote("V"))) == Append::revision_conflict,
                        "Wrong revision");
                auto other = revision(2, quote("W"));
                other.captured.event.event_ref = "other";
                require(store.append("P", 1, other) == Append::event_conflict, "Wrong event");
                require(s.execute({"SELECT total_changes()", {}}) == count, "No own writes");
            });
            require(raw.snapshot() == before, "No orphan snapshot");
        });
    }
    void P17_sharedCopies() {
        for (bool exact : {false, true})
            scenario([&](auto &w, auto &raw, auto &) {
                History h;
                for (unsigned n = 1; n <= 8; ++n) {
                    auto r = exact ? revision(n, quote()) : revision(n);
                    // Eight copies cross 1 MiB, charging S just once would fit.
                    r.rules.push_back({"r", "v", true, std::string(exact ? 130935 : 130969, 'x')});
                    h.push_back(r);
                }
                if (!exact) {
                    for (const auto &r : h)
                        write_plan(w, r);
                    read_plan(w, h);
                } else {
                    install(w, raw, h);
                    require(raw.count("subathon_valuation_snapshots") == 1, "One durable S");
                    storage_error(w, Reason::result_limit,
                                  [](auto s) { (void)Store(s).find("P"); });
                    committed_work(w, [&](auto s) {
                        require(Store(s).find_revision("P", 8) ==
                                    SqlitePlanRevisionSnapshot{"P", h.back()},
                                "One copy fits");
                    });
                    write_plan(w, revision(9, quote()));
                    h.pop_back();
                    for (const auto &r : h)
                        write_plan(w, r, "Q");
                    read_plan(w, h, "Q");
                }
            });
    }
    void P18_unselectedClosure() {
        // Revision 2 gets a snapshot of its own: T in place of S, the last EVK1
        // byte and RSV1 byte 9 (after the magic and the U32 length of the key).
        const History h{revision(1, quote()), revision(2, quote("T")), revision(3)};
        struct Row {
            QString damage;
            bool appends;
        };
        for (const auto &row :
             {Row{"", true},
              Row{"UPDATE subathon_plan_revisions SET exact_document=substr(exact_document,1,46) "
                  "WHERE exact_snapshot_ref=X'54'",
                  false},
              Row{"DELETE FROM subathon_valuation_snapshots WHERE snapshot_ref=X'54'", false},
              Row{"UPDATE subathon_valuation_snapshots SET document=substr(document,1,135) "
                  "WHERE snapshot_ref=X'54'",
                  true}})
            scenario([&](auto &w, auto &raw, auto &) {
                install(w, raw, h);
                require(raw.exec("INSERT INTO subathon_valuation_snapshots SELECT X'54',format_ref,"
                                 "CAST(substr(document,1,8)||X'54'||substr(document,10) AS BLOB) "
                                 "FROM subathon_valuation_snapshots") &&
                            raw.exec("UPDATE subathon_plan_revisions SET exact_snapshot_ref=X'54',"
                                     "exact_document=CAST(substr(exact_document,1,46)||X'54' AS "
                                     "BLOB) WHERE revision=?",
                                     {sql::id_blob(2)}),
                        "Give revision 2 its own snapshot");
                if (!row.damage.isEmpty())
                    require(raw.exec(row.damage) && raw.scalar("SELECT changes()").toInt() == 1,
                            "Damage one row of revision 2");
                if (row.appends) {
                    write_plan(w, revision(4));
                    if (row.damage.isEmpty())
                        read_plan(w, {h[0], h[1], h[2], revision(4)});
                    else
                        storage_error(w, Reason::invalid_stored_data,
                                      [](auto s) { (void)Store(s).find("P"); });
                } else {
                    const auto before = raw.snapshot();
                    storage_error(w, Reason::invalid_stored_data,
                                  [](auto s) { (void)Store(s).append("P", 3, revision(4)); });
                    require(raw.snapshot() == before, "Refused append writes nothing");
                }
            });
    }
    void P19_formatZeroCells_data() {
        // Assignments that turn the healthy exact revision 1 into a format 0 row. The
        // legacy group is `old` as literal bytes; the exact cells not named stay filled.
        const QString other = "valuation_format=0,valuation_state=0";
        const QString legacy =
            "valuation_format=0,historical_resolution_ref=X'72',historical_original_decimal="
            "X'312E3230',historical_currency=X'555344',comparison_currency=X'434144',"
            "effective_rate_decimal=X'312E32303030',fetched_rate_decimal=X'',snapshot_ref=X'73'";
        const QString format = ",exact_format_ref=NULL", document = ",exact_document=NULL",
                      link = ",exact_snapshot_ref=NULL";
        QTest::addColumn<QString>("cells");
        QTest::addColumn<QString>("call");
        QTest::newRow("healthy legacy") << legacy + format + document + link << "healthy";
        for (const auto *call : {"find", "find_revision", "append"}) {
            QTest::addRow("not_applicable %s", call) << other << call;
            QTest::addRow("resolved %s", call) << legacy << call;
        }
        QTest::newRow("only exact_format_ref") << legacy + document + link << "find";
        QTest::newRow("only exact_document") << legacy + format + link << "find";
        QTest::newRow("only exact_snapshot_ref") << legacy + format + document << "find";
    }
    void P19_formatZeroCells() {
        QFETCH(QString, cells);
        QFETCH(QString, call);
        scenario([&](auto &w, auto &raw, auto &) {
            install(w, raw, {revision(1, quote())});
            require(raw.exec("PRAGMA ignore_check_constraints=ON") &&
                        raw.exec("UPDATE subathon_plan_revisions SET " + cells +
                                 " WHERE plan_ref=X'50'") &&
                        raw.scalar("SELECT changes()").toInt() == 1,
                    "Set the tag of one row to 0");
            if (call == "healthy")
                return read_plan(w, {revision(1)});
            const auto before = raw.snapshot();
            storage_error(w, Reason::invalid_stored_data, [&](auto s) {
                if (call == "find")
                    (void)Store(s).find("P");
                else if (call == "find_revision")
                    (void)Store(s).find_revision("P", 1);
                else
                    (void)Store(s).append("P", 1, revision(2));
            });
            require(raw.snapshot() == before, "A refusal writes nothing");
        });
    }

    // The readers above the plan store, on release 1 with the guard's rows.
    void F_formatZeroCells_data() {
        QTest::addColumn<QString>("cell");
        QTest::addColumn<QByteArray>("value");
        QTest::newRow("F1") << "exact_format_ref" << head::literal(vectors::evk1_format);
        QTest::newRow("F2") << "exact_document" << head::literal(vectors::evk1_e1);
        QTest::newRow("F3") << "exact_snapshot_ref" << QByteArray("S");
    }
    void F_formatZeroCells() {
        QFETCH(QString, cell);
        QFETCH(QByteArray, value);
        head::row([&] {
            DisposableFile db;
            ports.copy_to(db);
            unchanged(db, [](auto &w) { exact_work(w, [](auto s) { bundle_port(s, 3, false); }); });
            if (value == "S") {
                SqliteWriter none;
                sql::ReceiptFixture raw(db.path());
                require(raw.open(), "Open the stopped copy");
                install(none, raw, {});
            }
            unchanged(db,
                      [](auto &w) {
                          refused_work<SqliteBundleStorageFailure>(
                              w, BundleReason::invalid_stored_data,
                              [](auto s) { bundle_port(s, 3, false); });
                      },
                      "UPDATE subathon_plan_revisions SET " + cell +
                          "=? WHERE plan_ref=X'50' AND revision=? AND valuation_format=0",
                      {value, sql::id_blob(3)});
        });
    }
    void B_fullByteCount() {
        head::row([&] {
            DisposableFile db;
            receipt_store(db);
            const auto read = [](auto s, qsizetype bytes) {
                SqliteBundleLimits limits;
                limits.owned_bytes = bytes;
                return SqliteApplicationBundleStore(s, limits).read_inputs({"P", 1},
                                                                           Subject::receipt);
            };
            // SC §4 by hand: subject and head 9, key 9, state 36, revision 81, exact fields with
            // the basis tag 14, snapshot S 38.
            constexpr qsizetype need = 9 + 9 + 36 + 81 + 14 + 38;
            static_assert(need == 187);
            unchanged(db, [&](auto &w) {
                exact_work(w, [&](auto s) {
                    const auto v = read(s, need);
                    require(v.disposition == SqliteBundleInputDisposition::ready && v.inputs &&
                                v.inputs->subject_kind == Subject::receipt &&
                                v.inputs->plan.plan_ref == "P" && v.inputs->plan.revision == 1 &&
                                v.inputs->actual_plan_head == 1 &&
                                v.inputs->selected_plan == revision(1, quote()) &&
                                !v.inputs->current_contribution,
                            "187 bytes own the complete exact inputs");
                    check_state(v.inputs->current_state);
                });
                refused_work<SqliteBundleStorageFailure>(w, BundleReason::result_limit,
                                                         [&](auto s) { (void)read(s, need - 1); });
            });
        });
    }
    void C_originalClaim_data() {
        QTest::addColumn<bool>("subject");
        QTest::newRow("C1") << true;
        QTest::newRow("C2") << false;
    }
    void C_originalClaim() {
        QFETCH(bool, subject);
        head::row([&] {
            DisposableFile db;
            converted(db);
            unchanged(db, [&](auto &w) {
                exact_work(w, [&](auto s) {
                    const SqliteApplicationBundleStore store(s);
                    // C2 is an unclaimed contribution of the claimed receipt.
                    const auto claim = store.lookup_original_claim(
                        subject ? ApplicationOriginalClaimSelector{Subject::receipt, {7}, {}}
                                : ApplicationOriginalClaimSelector{
                                      Subject::contribution, {7}, ContributionId{9}});
                    require(claim && claim->kind == (subject ? SqliteOriginalClaimKind::subject
                                                             : SqliteOriginalClaimKind::source),
                            "Claim kind");
                    check_original(claim->existing);
                    const auto changes = s.execute({"SELECT total_changes()", {}});
                    const auto again = store.stage(original());
                    require(again.disposition == SqliteBundleStageDisposition::already_present &&
                                again.existing &&
                                s.execute({"SELECT total_changes()", {}}) == changes,
                            "The identical stage is already present and writes nothing");
                    check_original(*again.existing);
                });
            });
        });
    }
    void H_activeAndHistory() {
        head::row([&] {
            DisposableFile db;
            exact_ports(db);
            unchanged(db, [](auto &w) {
                exact_work(w, [](auto s) {
                    const SqliteApplicationHoldStore store(s);
                    const auto active = store.active({ContributionId{0}});
                    const auto *subject = std::get_if<ContributionId>(&active.subject.id);
                    require(subject && subject->value == 0 && active.holds.size() == 3,
                            "Three active holds of contribution 0");
                    for (std::uint64_t n : {1, 2, 3})
                        check_hold(active.holds[n - 1], n);
                    const auto history = store.history({"hold-2", 0, "v1"});
                    require(history.disposition == SqliteHoldHistoryDisposition::ready &&
                                history.page && history.page->hold_ref == "hold-2" &&
                                history.page->checked_version_ref == "v1" &&
                                history.page->entries.size() == 1 && !history.page->next_position &&
                                !history.page->has_more,
                            "One complete history page");
                    const auto &entry = history.page->entries.front();
                    const auto *event = std::get_if<ApplicationHoldDetection>(&entry.event);
                    require(event, "The entry is the first detection");
                    check_detection(event->cause, event->request, entry.version, 2);
                });
            });
        });
    }
    // The healthy twins are R3B (DB), C1 (DC) and R3H (DH).
    void D_damagedTwin_data() {
        QTest::addColumn<QString>("change");
        QTest::newRow("DB") << "UPDATE subathon_plan_revisions SET resolution_ref=X'51' "
                               "WHERE plan_ref=X'50' AND revision=X'0000000000000003'";
        QTest::newRow("DC") << "DELETE FROM subathon_valuation_snapshots WHERE snapshot_ref=X'53'";
        QTest::newRow("DH") << "UPDATE subathon_valuation_snapshots SET document=CAST("
                               "substr(document,1,8)||X'5300FE'||substr(document,12) AS BLOB)";
    }
    void D_damagedTwin() {
        QFETCH(QString, change);
        const QByteArray row = QTest::currentDataTag();
        head::row([&] {
            DisposableFile db;
            if (row == "DC")
                converted(db);
            else
                exact_ports(db, row == "DB");
            unchanged(
                db,
                [&](auto &w) {
                    if (row == "DH")
                        return refused_work<SqliteHoldStorageFailure>(
                            w, HoldReason::invalid_stored_data,
                            [](auto s) { (void)SqliteApplicationHoldStore(s).find("hold-2"); });
                    refused_work<SqliteBundleStorageFailure>(
                        w, BundleReason::invalid_stored_data, [&](auto s) {
                            const SqliteApplicationBundleStore store(s);
                            if (row == "DC")
                                (void)store.lookup_original_claim({Subject::receipt, {7}, {}});
                            else
                                (void)store.read_inputs({"P", 3}, Subject::contribution);
                        });
                },
                change);
        });
    }
    void U_unselectedMetadata() {
        head::row([&] {
            DisposableFile db;
            exact_ports(db);
            unchanged(db, [](auto &w) { exact_work(w, [](auto s) { bundle_port(s, 3, false); }); });
            unchanged(
                db,
                [](auto &w) {
                    refused_work<SqliteBundleStorageFailure>(
                        w, BundleReason::invalid_stored_data,
                        [](auto s) { bundle_port(s, 3, false); });
                },
                "UPDATE subathon_plan_revisions SET resolution_ref=X'51' "
                "WHERE plan_ref=X'50' AND revision=X'0000000000000002'");
        });
    }
    // v1 reference disclosure stays without money (exact-valuation-storage-v1 l.485-491), so
    // these two private reads still refuse exact plans, on a live ticket.
    void P_privateRead_data() {
        QTest::addColumn<bool>("hold");
        QTest::newRow("PA") << false;
        QTest::newRow("PH") << true;
    }
    void P_privateRead() {
        QFETCH(bool, hold);
        head::row([&] {
            namespace selected = selected_record_read;
            DisposableFile db;
            if (hold)
                exact_ports(db);
            else
                converted(db);
            unchanged(db, [&](auto &w) {
                committed_work(w, [&](auto s) {
                    std::optional<selected::Failure> failure;
                    const auto keep = [&](const auto &result) {
                        if (const auto *f = std::get_if<selected::Failure>(&result))
                            failure = *f;
                    };
                    if (hold)
                        keep(selected::read_hold(s, "hold-2", {}));
                    else
                        keep(selected::read_application(s, {"test", "original"}, {}));
                    require(failure == selected::Failure::invalid_data, "Local typed failure");
                    require(s.execute({"SELECT 1", {}})[0][0].toInt() == 1, "Usable ticket");
                });
            });
        });
    }
    void S_serviceReasons_data() {
        const QString format = "UPDATE subathon_plan_revisions SET exact_format_ref=X'78' "
                               "WHERE valuation_format=1";
        const QString snapshot = "UPDATE subathon_valuation_snapshots SET format_ref=X'78'";
        QTest::addColumn<QString>("change");
        QTest::addColumn<QString>("operation");
        QTest::newRow("S1") << format << "original";
        QTest::newRow("S2") << snapshot << "fresh";
        QTest::newRow("S3") << snapshot << "fresh";
        QTest::newRow("S4") << format << "fresh";
        QTest::newRow("S5") << format << "fresh";
    }
    void S_serviceReasons() {
        QFETCH(QString, change);
        QFETCH(QString, operation);
        const QByteArray row = QTest::currentDataTag();
        head::row([&] {
            DisposableFile db;
            OriginalApplicationCommand command;
            command.operation = {"test", operation.toStdString()};
            command.subject_kind = Subject::receipt;
            command.receipt_id = {7};
            command.plan = {"P", 1};
            command.principal = {ApplicationPrincipalKind::account, "I", "u"};
            if (row == "S3") {
                exact_ports(db);
                command.subject_kind = Subject::contribution;
                command.contribution_id = ContributionId{0};
                command.plan.revision = 3;
            } else if (row == "S4" || row == "S5") {
                receipt_store(db);
            } else {
                converted(db);
            }
            unchanged(
                db,
                [&](auto &w) {
                    using namespace subathon::server::testing;
                    if (row == "S5")
                        require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                                    w, WorkControlFault::lose_next_rollback_ack) ==
                                    StorageError::none,
                                "Arm actual rollback acknowledgement loss");
                    const auto result = submit(w, command);
                    const auto &raw = *result.work;
                    const auto &service = result.service;
                    require(raw.transaction == service.transaction &&
                                raw.error == service.work_error && !raw.value && !service.response,
                            "The writer outcome survives without a value or response");
                    if (row == "S5") {
                        require(raw.transaction == TransactionOutcome::outcome_unknown &&
                                    raw.error == WorkError::uncertain_outcome && !service.failure,
                                "An unknown outcome remembers no storage failure");
                        return;
                    }
                    // The numeric slots: bundle 12 and hold 8 are unsupported_valuation_format.
                    const auto expected = row == "S3"
                                              ? ApplicationServiceFailureReason{HoldReason(8)}
                                              : ApplicationServiceFailureReason{BundleReason(12)};
                    const auto number = [](const ApplicationServiceFailureReason &r) {
                        return std::visit([](auto v) { return int(v); }, r);
                    };
                    require(service.failure.has_value(), "The service keeps the storage failure");
                    require(raw.transaction == TransactionOutcome::rolled_back &&
                                raw.error == WorkError::work_exception &&
                                int(service.failure->source) == (row == "S3" ? 1 : 0) &&
                                service.failure->reason == expected,
                            QString("Expected reason %1, got source %2 reason %3, work %4")
                                .arg(number(expected))
                                .arg(int(service.failure->source))
                                .arg(number(service.failure->reason))
                                .arg(int(raw.error)));
                },
                change);
        });
    }
    // S6: the plan that the service reads again and the stored record are two intermediate values
    // with a limit of their own each. By SC section 4 the exact P1 of quote() has 7 items (effect,
    // observation, quote, constraint, component, two members), the record 4 (effect, three parts).
    void S6_rereadPlanLimit() {
        head::row([&] {
            DisposableFile db;
            receipt_store(db);
            OriginalApplicationCommand command;
            command.operation = {"test", "original"};
            command.subject_kind = Subject::receipt;
            command.receipt_id = {7};
            command.plan = {"P", 1};
            command.principal = {ApplicationPrincipalKind::account, "I", "u"};
            AnsweringPorts fake;
            sql::ReceiptFixture raw(db.path());
            SqliteWriter writer;
            open_writer(writer, db.path());
            require(raw.open() &&
                        raw.exec("UPDATE subathon_app_states SET format_ref=?,document=? "
                                 "WHERE token=X'41'",
                                 {QByteArray("subathon.internal.application-state.v1"), state_a}) &&
                        raw.scalar("SELECT changes()").toInt() == 1,
                    "State A gets the service's own document");
            const auto answer = [](const Submitted &v) {
                const auto &s = v.service;
                return QString("transaction %1, work %2, source %3, reason %4, disposition %5")
                    .arg(int(s.transaction))
                    .arg(int(s.work_error))
                    .arg(s.failure ? int(s.failure->source) : -1)
                    .arg(s.failure ? std::visit([](auto r) { return int(r); }, s.failure->reason)
                                   : -1)
                    .arg(s.response ? int(s.response->disposition) : -1);
            };
            const auto committed = [&](const Submitted &v, ApplicationServiceDisposition expected) {
                const auto &s = v.service;
                require(
                    s.transaction == TransactionOutcome::committed &&
                        s.work_error == WorkError::none && !s.failure && s.response &&
                        s.response->disposition == expected,
                    QString("Expected disposition %1, got %2").arg(int(expected)).arg(answer(v)));
                return std::get<RecordedApplicationBundle>(s.response->payload);
            };
            const auto record =
                committed(submit(writer, command, fake), ApplicationServiceDisposition::applied);
            require(record.effects.size() == 1 && record.effects.front().components.size() == 3 &&
                        record.after.token == "B" && record.after.timer.main_remaining_ms == 10001,
                    "The original of receipt 7 on the exact P1");
            shutdown_writer(writer);

            ApplicationServiceLimits limits;
            limits.intermediate_items = 6;
            unchanged(db, [&](auto &w) {
                const auto v = submit(w, command, fake, limits);
                const auto &s = v.service;
                require(s.transaction == TransactionOutcome::rolled_back &&
                            s.work_error == WorkError::work_exception && !v.work->value &&
                            !s.response && s.failure &&
                            s.failure->source == ApplicationServiceFailureSource::port_contract &&
                            s.failure->reason ==
                                ApplicationServiceFailureReason{
                                    ApplicationServiceLocalReason::result_limit},
                        "With 6 items the reread plan is refused: " + answer(v));
            });
            limits.intermediate_items = 7;
            unchanged(db, [&](auto &w) {
                const auto existing = committed(submit(w, command, fake, limits),
                                                ApplicationServiceDisposition::existing_operation);
                require(same_record(existing, record), "The existing record, field by field");
            });
        });
    }
    void E_refundExample_data() {
        QTest::addColumn<int>("amount");
        QTest::addColumn<int>("halves");
        QTest::addColumn<int>("units");
        QTest::addColumn<int>("later");
        QTest::newRow("E3") << 3 << 5 << 2 << 5;
        QTest::newRow("E9") << 9 << 15 << 8 << 14;
    }
    void E_refundExample() {
        QFETCH(int, amount);
        QFETCH(int, halves);
        QFETCH(int, units);
        QFETCH(int, later);
        head::row([&] {
            const ReceiptMoney paid{std::to_string(amount), "USD"};
            const Exact exact = Exact(halves) / 2;
            const Exact residual = Exact(amount == 3 ? 1 : -1) / 2;
            const auto first = revision(1, quote("S", "1.20", paid), paid, exact, units);
            const auto main = 10000 + units;
            {
                DisposableFile control;
                receipt_store(control, revision(1, {}, paid, exact, units), paid);
                SqliteWriter w;
                open_writer(w, control.path());
                committed_work(w, [&](auto s) {
                    require(
                        SqliteApplicationBundleStore(s).stage(original(exact, units)).disposition ==
                            SqliteBundleStageDisposition::staged,
                        "Legacy control");
                });
            }
            DisposableFile db;
            receipt_store(db, first, paid);
            {
                SqliteWriter w;
                open_writer(w, db.path());
                stage(w, original(exact, units));
                // The changed synthetic inputs: 24/5 and 72/5 would round to 5 and 14.
                write_plan(w, revision(2, quote("T", "1.25", paid, true), paid,
                                       Exact(amount) * 8 / 5, later));
                exact_work(w, [&](auto s) {
                    const auto v =
                        SqliteApplicationBundleStore(s).read_inputs({"P", 2}, Subject::receipt);
                    require(v.inputs && v.inputs->actual_plan_head == 2, "P2 is the plan head");
                    check_state(v.inputs->current_state, "B", main);
                });
                shutdown_writer(w);
            }
            unchanged(db, [&](auto &w) {
                exact_work(w, [&](auto s) {
                    const auto read = SqliteApplicationBundleStore(s).read_reversal_basis(
                        {{"test", "original"}, 1, ApplicationComponentKind::main_delta});
                    require(read.disposition == SqliteBundleBasisDisposition::ready && read.basis,
                            "Ready basis of the original credit");
                    const auto &b = *read.basis;
                    require(b.original.operation.operation_scope == "test" &&
                                b.original.operation.operation_ref == "original" &&
                                b.original.request_ordinal == 1 &&
                                b.original.component_kind == ApplicationComponentKind::main_delta &&
                                b.subject_kind == Subject::receipt && b.plan.plan_ref == "P" &&
                                b.plan.revision == 1 && b.selected_plan == first &&
                                b.actual_credit_units == units && !b.target &&
                                b.application_before_token == "A" &&
                                b.application_configuration_ref == "W" &&
                                !b.contribution_original_receipt_id && b.progress.position == 0 &&
                                b.progress.cumulative == 0 && b.progress.cumulative_fraction == 0 &&
                                !b.progress.full_refund && !b.progress.last,
                            "Original P1 and its actual credit without earlier reversals");
                    check_effect(b.effect, exact, units, residual);
                    // ERV1 E1 with this amount in place of 1.20 (bytes 9 to 16).
                    const std::string e1(vectors::erv1_e1_head);
                    require(
                        encode_exact_retained_valuation(*b.selected_plan.captured.valuation.exact)
                                .document == e1.substr(0, 9) + std::string("\0\0\0\1", 4) +
                                                 paid.original_decimal + e1.substr(17) +
                                                 std::string(vectors::rsv1_s),
                        "Unchanged literal ERV1");
                    const auto refund = calculate_refund_entitlement(
                        {amount, 0, amount}, RequestedUnit::milliseconds, b.actual_credit_units, 0);
                    require(refund.cumulative_fraction == 1 && refund.exact_entitlement == units &&
                                refund.cumulative_units == units && refund.rounding_residual == 0 &&
                                refund.requested_increment == -units && refund.full_refund,
                            "A full refund returns the actual credit");
                });
            });
        });
    }
};
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 3 && app.arguments()[1] == "--reconcile") {
        try {
            restart_check(app.arguments()[2]);
            return 0;
        } catch (const std::exception &e) {
            qCritical() << e.what();
            return 1;
        }
    }
    ExactPlanStore tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "plan_store_tests.moc"
