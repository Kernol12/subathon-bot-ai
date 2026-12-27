// SPDX-License-Identifier: GPL-3.0-or-later
// Parse the intake fixture before the server declares its ContributionReview class.
#include "../support/sqlite_intake_fixture.hpp"

#include "../../fixtures/exact_valuation_vectors.hpp"
#include "../storage_021/owning_port_fixture.hpp"
#include "../storage_035/successor_support.hpp"
#include "../support/sqlite_typed_work_fixture.hpp"
#include <QProcess>
#include <subathon/core/exact_valuation.hpp>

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

ExactRetainedValuation quote(std::string key = "S", std::string spelling = "1.20") {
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
    return make_exact_retained_valuation(
        {"r", money, "EUR", later ? "4" : "5", later ? "5" : "6", SnapshotValuationInput{s}});
}

Revision revision(std::uint64_t n, std::optional<ExactRetainedValuation> value = {}) {
    Revision r{};
    r.revision = n;
    if (n > 1) {
        r.parent_revision = n - 1;
        r.override_decision = PlanOverrideDecision{OverrideAuthority::authorized, "a", "x", "d"};
    }
    auto &c = r.captured;
    c.event = {"e", {}, "e", {7}, receipt.identity, receipt.facts, receipt.arrival, {}};
    c.contribution_state.conditions.valuation = {true, money, "r", false};
    c.contribution_state.conditions.evidence_admission.policy_ref = "p";
    c.valuation = {State::resolved, value ? std::nullopt : std::optional{old}, value};
    c.requested_effects.push_back(
        {"a", "v", "r", "t", RequestedUnit::milliseconds, true, Exact(1), 1, "x", "b"});
    return r;
}
History mixed() { return {revision(1), revision(2, quote()), revision(3), revision(4, quote())}; }

void open_writer(SqliteWriter &w, const QString &path, StorageLimits limits = setup_profile) {
    require(w.open(path, limits) == StorageError::none, "Open ordinary plan writer");
}

void seed(const QString &path) {
    sql::ReceiptFixture raw(path);
    require(
        raw.open() &&
            raw.exec("INSERT INTO subathon_retained_configurations VALUES(X'67',X'78')") &&
            raw.exec("INSERT INTO subathon_retained_contexts VALUES(X'6D',X'78',NULL)") &&
            raw.original(sql::id_blob(7), receipt) &&
            raw.observation(sql::id_blob(7), 1, sql::attempt(receipt, ReceiptDisposition::created)),
        "Seed matching receipt and arrival references");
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
// supplies the same source, structural fields, children and audit.
void install(SqliteWriter &w, sql::ReceiptFixture &raw, const History &history) {
    for (auto r : history) {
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

  private slots:
    void initTestCase() {
        head::row([&] {
            Fixture f(RATES_009_DONOR);
            commit_and_stop_v23(f);
            SqliteWriter w;
            f.open(w);
            const auto n = head::production().entries.back().version;
            expect_current(head::advance(w), n, n - 23);
            shutdown_writer(w);
            seed(f.file.path());
            f.file.copy_to(master);
        });
    }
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
    void P9_oldSchemas() {
        for (bool plan4 : {true, false})
            head::row([&] {
                DisposableFile db;
                if (plan4)
                    require(sql::install_with_owned_completion(
                                db.path(), setup_profile, application_plan_repository_manifest),
                            "Install plan-4 fixture");
                else {
                    Fixture donor(RATES_009_DONOR);
                    shutdown_writer(donor.writer);
                    donor.file.copy_to(db);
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
