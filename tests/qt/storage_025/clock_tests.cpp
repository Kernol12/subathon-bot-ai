// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) PR3a: C11 clock checkpoint rows (L1-L6, L8) and the clock W4
// constant, on the STORAGE-003 #834 W2-W5 store. After the writer opened, a side
// connection with CHECKs ignored writes the corrupt cell; then either the seed owner
// runs again (its readback, sqlite_application_bundle.cpp:118,:122), or one real S/Q
// service attempt runs the clock follow (sqlite_clock_follow.cpp:13) or, on a replay,
// the closure fence (:454). Expected outcomes come from the PR #940 contract C11 and
// its refusal and over-allowance tables; commit_unit() and seed() repeat
// w2_w4_probe_tests.cpp:20-75, and service() follows its attempt() at :83-98.
#include "fixture.hpp"

#include "../storage_003/release_store.hpp"
#include "../storage_003/w2_w4_observer.hpp"

#include <subathon/server/application_service.hpp>
#include <subathon/server/receipt_intake.hpp>

namespace storage_003_w2_w4 {
namespace {
using D = ApplicationServiceDisposition;
using Initial = SqliteBundleInitialDisposition;

template <typename Body> void commit_unit(const DisposableFile &file, const char *unit, Body body) {
    SqliteWriter writer;
    require(writer.open(file.path(), unit_writer_limits) == StorageError::none,
            QString("%1: writer opens the release").arg(unit));
    const auto result = qt_test_support::run_work(writer, body, timeout_ms);
    require(result.transaction == TransactionOutcome::committed && result.error == WorkError::none,
            QString("%1: acknowledged COMMIT").arg(unit));
}

// The frozen W2-W4 seed: release 1, the SAS1 initial unit and the three
// source units, each committed by its shipped owner.
void seed(const DisposableFile &file) {
    create_release(file);
    commit_unit(file, "Initial SAS1 unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        const auto staged = detail::stage_clock_checkpoint_initial(
            session, configuration, initial_state, initial_checkpoint);
        const auto *disposition = std::get_if<Initial>(&staged);
        require(disposition && *disposition == Initial::inserted,
                "Initial owner stages K, A, J root, slot and head");
        session.commit();
        return 1;
    });
    commit_unit(file, "Context and receipt unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        require(SqliteRetainedContextStore(session, context_limits).retain(arrival_context) ==
                    RetainDisposition::inserted,
                "Arrival context X is staged");
        SqliteReceiptRepository receipts(adopt_active_receipt_session, session, receipt_limits);
        require(ReceiptIntake(receipts).ingest(receipt_input).receipt_id == receipt_id,
                "The receipt owner creates receipt 1");
        return 1;
    });
    commit_unit(file, "Contribution unit", [](SqliteWorkContext context) -> QVariant {
        SqliteContributionRepository contributions(context, contribution_limits);
        require(ContributionEvidenceService(contributions).observe(support).contribution_id ==
                    contribution_id,
                "The contribution owner creates contribution 0");
        return 1;
    });
    commit_unit(file, "Plan unit", [](SqliteWorkContext context) -> QVariant {
        const auto session = context.begin();
        require(SqliteApplicationPlanStore(session, plan_limits).retain_initial("F", captured) ==
                    SqlitePlanInitialDisposition::inserted,
                "Plan F revision 1 is staged");
        session.commit();
        return 1;
    });
    expect_added(file, sas1_rows);
}

// A side edit of the store, applied after the writer opened. The writer's catalog
// inspection runs pragma_integrity_check (sqlite_catalog_inspection.cpp:206,:230-238),
// and a store whose cells break a CHECK is refused before any work (measured, PR
// body), so a corrupt cell reaches the readers only when written beside the open writer.
using Edit = std::function<void()>;

// One real S/Q service attempt on its own writer; the clock follow runs inside it.
ApplicationServiceCompletion service(const DisposableFile &file, const Edit &edit = {},
                                     StorageLimits limits = service_writer_limits) {
    SqliteWriter writer;
    require(writer.open(file.path(), limits) == StorageError::none, "Service writer opens");
    if (edit)
        edit();
    Ports facts;
    auto ports = facts.ports();
    OriginalApplicationService application(writer, ports);
    std::optional<ApplicationServiceCompletion> done;
    require(
        application
                .enqueue(command, [&done](ApplicationServiceCompletion c) { done = std::move(c); })
                .error == StorageError::none,
        "The writer admits the service work");
    require(QTest::qWaitFor([&done] { return done.has_value(); }, timeout_ms),
            "The service work completes");
    return std::move(*done);
}

// The outcome as one comparable token: "applied" or "existing_operation" (a committed
// response), or the writer's own refusal (whole-unit rollback, no owner failure detail,
// no response) as "refused:<WorkError>".
QString outcome(const ApplicationServiceCompletion &c) {
    if (c.transaction == TransactionOutcome::committed && c.response &&
        c.work_error == WorkError::none) {
        if (c.response->disposition == D::applied)
            return "applied";
        if (c.response->disposition == D::existing_operation)
            return "existing_operation";
    }
    if (c.transaction == TransactionOutcome::rolled_back && !c.failure && !c.response)
        return "refused:" + QString::number(int(c.work_error));
    return QString("other{transaction %1, work_error %2}")
        .arg(int(c.transaction))
        .arg(int(c.work_error));
}
QString refused(WorkError e) { return "refused:" + QString::number(int(e)); }

// The seed owner run again on the seeded store, in a unit that never commits. Version 1 refuses an
// occupied store with invalid_statement after the same three reads and before any write (#738).
QString seed_again(const DisposableFile &file, const Edit &edit = {},
                   StorageLimits limits = unit_writer_limits) {
    SqliteWriter writer;
    require(writer.open(file.path(), limits) == StorageError::none, "Seed writer opens");
    if (edit)
        edit();
    QString got = "none";
    (void)qt_test_support::run_work(
        writer,
        [&got](SqliteWorkContext context) -> QVariant {
            const auto session = context.begin();
            const SqlStatement changes{"SELECT total_changes()", {}};
            const auto before = session.execute(changes);
            const auto staged = detail::stage_clock_checkpoint_initial(
                session, configuration, initial_state, initial_checkpoint);
            const auto *error = std::get_if<WorkError>(&staged);
            require(!error || *error != WorkError::invalid_statement ||
                        session.execute(changes) == before,
                    "The refusal comes before any write");
            if (const auto *d = std::get_if<Initial>(&staged))
                got = *d == Initial::already_present ? "already_present"
                      : *d == Initial::conflict      ? "conflict"
                                                     : "inserted";
            else
                got = "error:" + QString::number(int(*error));
            return 1;
        },
        timeout_ms);
    return got;
}

const QString occupied = "error:" + QString::number(int(WorkError::invalid_statement));
// The stored class of the slot's pending_revision.
SqlRows pending_type(storage_025::Side &side) {
    return side.rows("SELECT typeof(pending_revision) FROM main.subathon_clock_checkpoint");
}

// Writes one stored cell exactly as bound, CHECKs ignored, beside the open writer.
// With `type`, the stored class of the slot's pending_revision is asserted after it.
Edit corrupt(const DisposableFile &file, const QString &sql, const QVariant &value,
             const QString &type = {}) {
    return [&file, sql, value, type] {
        storage_025::Side side(file.path());
        require(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                    side.exec(sql, {value}),
                "Side edit beside the open writer");
        require(type.isEmpty() || pending_type(side) == SqlRows{{type}},
                "pending_revision is stored as " + type.toStdString());
    };
}
// True when `sql` ends with the site's whole FROM-to-end tail, starting at a token
// boundary, so `LIMIT 20`, `LIMIT 2 OFFSET 1` and a longer name never select it.
bool at_end(const QString &sql, const QString &tail) {
    return sql.endsWith(tail) &&
           (sql.size() == tail.size() || sql[sql.size() - tail.size() - 1].isSpace());
}
// Guarded statements of one site (`tail`), with this entry and literal (C3 spelling).
bool observed_in(const storage_025::Observed &seen, const QString &tail, const QString &column,
                 qsizetype bound) {
    for (const auto &s : seen.statements)
        if (at_end(s.sql, tail))
            for (const auto &e : s.entries)
                if (e.column == column && e.kind == subathon::server::detail::GuardKind::document &&
                    e.bound == bound && storage_025::Observed::literal(s.sql, column, bound))
                    return true;
    return false;
}
// Each clock document site by its main FROM-to-end tail (V1098-1, V1098-2, R750P3A-6).
const QString select_slot_tail = "FROM main.subathon_clock_checkpoint LIMIT 2"; // bundle.cpp:118
const QString select_root_tail =
    "FROM main.subathon_clock_evidence WHERE (revision=1 AND "
    "ordinal=0) OR (operation_scope=? AND operation_ref=?) LIMIT 2"; // :122
const QString join_tail = "FROM subathon_clock_checkpoint s LEFT JOIN subathon_app_head h ON "
                          "h.singleton=s.singleton AND length(h.token) BETWEEN 1 AND 4096 JOIN "
                          "subathon_clock_evidence e ON e.revision=s.revision AND "
                          "e.ordinal=s.root_ordinal WHERE s.singleton=1 LIMIT 2"; // follow.cpp:13
const QString own_root_tail = "FROM main.subathon_clock_evidence WHERE kind=0 AND "
                              "operation_scope=? AND operation_ref=? ORDER BY revision,ordinal "
                              "LIMIT 2"; // follow.cpp:429
const QString fence_tail =
    "FROM main.subathon_clock_checkpoint WHERE singleton=1 LIMIT 2"; // follow.cpp:454
QByteArray padded(const QByteArray &document, qsizetype size) {
    return document + QByteArray(size - document.size(), '\0');
}
const QString slot_cell = "UPDATE main.subathon_clock_checkpoint SET %1=? WHERE singleton=1";
const QString root_document =
    "UPDATE main.subathon_clock_evidence SET document=? WHERE revision=1 AND ordinal=0";

} // namespace
} // namespace storage_003_w2_w4

using namespace storage_003_w2_w4;

class Storage025ClockTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // L1 (C11 C4): the seed reads the occupied slot, with its pending_revision NULL or an edited
    // TEXT, and refuses both (#738).
    void seedReadbackPending_data() {
        QTest::addColumn<bool>("text");
        QTest::newRow("healthy") << false;
        QTest::newRow("L1-text-pending") << true;
    }
    void seedReadbackPending() {
        QFETCH(bool, text);
        check([&] {
            DisposableFile file;
            seed(file);
            QCOMPARE(seed_again(file, text ? corrupt(file, slot_cell.arg("pending_revision"),
                                                     QString("x"), "text")
                                           : Edit([&file] {
                                                 storage_025::Side side(file.path());
                                                 require(side.open() && pending_type(side) ==
                                                                            SqlRows{{"null"}},
                                                         "pending_revision is stored as null");
                                             })),
                     occupied);
        });
    }

    // L2-L4 (C11, 750.20, 750.23): N/N+1 on clock_document_bytes (262,144) for both
    // document columns of the follow's read_join. A slot document keeps its valid
    // form-0 prefix: at N main and B apply; at N+1 B refuses (main applies, red).
    // No valid root reaches N (four refs of at most 4,096 B and 32 B of counters), so a
    // padded root fails decode_root (sqlite_clock_follow.cpp:106-124) at N and N+1 on
    // main (Q3: main refuses, measured) and in B.
    void followDocuments_data() {
        QTest::addColumn<bool>("slot");
        QTest::addColumn<int>("size");
        QTest::addColumn<QString>("expected");
        const auto failure = refused(WorkError::sql_failure);
        QTest::newRow("healthy") << true << 0 << "applied";
        QTest::newRow("L3-slot-N") << true << 262144 << "applied";
        QTest::newRow("L4-slot-N+1") << true << 262145 << failure;
        QTest::newRow("L2-root-N") << false << 262144 << failure;
        QTest::newRow("L2-root-N+1") << false << 262145 << failure;
    }
    void followDocuments() {
        QFETCH(bool, slot);
        QFETCH(int, size);
        QFETCH(QString, expected);
        check([&] {
            DisposableFile file;
            seed(file);
            const auto edit = size > 0
                                  ? corrupt(file, slot ? slot_cell.arg("document") : root_document,
                                            padded(slot ? slot_document : seed_root, size))
                                  : Edit{};
            QCOMPARE(outcome(service(file, edit)), expected);
        });
    }

    // L5, L6 (750.26, 750.32): TEXT and BLOB pending values are withheld scalars and
    // refuse with sql_failure; REAL is not withheld and compares as on main. On main all
    // three already refuse: the slot CAS sets revision, so SQLite re-evaluates the pending
    // CHECK (sqlite_clock_checkpoint.cpp:132-134) and the UPDATE fails (I750T-L5, 750.45).
    // pending_ordinal is integer 1, so only pending_revision's class breaks the CHECK; the
    // values keep their class under the column's INTEGER affinity.
    void followPending_data() {
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<QString>("type");
        QTest::addColumn<QString>("expected");
        const auto failure = refused(WorkError::sql_failure);
        QTest::newRow("L5-text") << QVariant(QString("x")) << "text" << failure;
        QTest::newRow("L5-blob") << QVariant(QByteArray("1")) << "blob" << failure;
        QTest::newRow("L6-real") << QVariant(1.5) << "real" << failure;
    }
    void followPending() {
        QFETCH(QVariant, value);
        QFETCH(QString, type);
        QFETCH(QString, expected);
        check([&] {
            DisposableFile file;
            seed(file);
            const auto edit = corrupt(file,
                                      "UPDATE main.subathon_clock_checkpoint SET "
                                      "pending_revision=?,pending_ordinal=1 WHERE singleton=1",
                                      value, type);
            QCOMPARE(outcome(service(file, edit)), expected);
        });
    }

    // L4f (R750P3A-2; C11 :452-456, 750.23): the read-only closure fence on the replay
    // path reads the slot document (sqlite_clock_follow.cpp:454) and checks only its
    // prefix (slot_identity, :458). After one applied attempt, the same command replays:
    // healthy and at N (262,144 B, valid prefix) it gives existing_operation, as on main;
    // at N+1 B withholds and refuses with sql_failure (main replays, red).
    void fencedReplayDocument_data() {
        QTest::addColumn<int>("size");
        QTest::addColumn<QString>("expected");
        QTest::newRow("healthy") << 0 << "existing_operation";
        QTest::newRow("L4f-fence-N") << 262144 << "existing_operation";
        QTest::newRow("L4f-fence-N+1") << 262145 << refused(WorkError::sql_failure);
    }
    void fencedReplayDocument() {
        QFETCH(int, size);
        QFETCH(QString, expected);
        check([&] {
            DisposableFile file;
            seed(file);
            QCOMPARE(outcome(service(file)), QString("applied"));
            const auto edit =
                size > 0 ? corrupt(file, slot_cell.arg("document"), padded(slot_document, size))
                         : Edit{};
            QCOMPARE(outcome(service(file, edit)), expected);
        });
    }

    // L8 (over-allowance table, C11): a slot document larger than the unit's whole
    // cumulative result allowance (its size is the declared allowance + 1, not an edge).
    // Seed: WorkError::result_limit; follow: SqliteWorkFailure(result_limit) as the
    // writer's refusal. B charges the withheld value the same (C5).
    void overAllowance_data() {
        QTest::addColumn<bool>("follow");
        QTest::newRow("L8-seed") << false;
        QTest::newRow("L8-follow") << true;
    }
    void overAllowance() {
        QFETCH(bool, follow);
        check([&] {
            DisposableFile file;
            seed(file);
            const auto over = [&](const StorageLimits &limits) {
                return corrupt(file, slot_cell.arg("document"),
                               padded(slot_document, limits.result_value_bytes + 1));
            };
            if (follow)
                QCOMPARE(outcome(service(file, over(service_writer_limits))),
                         refused(WorkError::result_limit));
            else
                QCOMPARE(seed_again(file, over(unit_writer_limits)),
                         "error:" + QString::number(int(WorkError::result_limit)));
        });
    }

    // W4 (C2 r4, C11): clock_document_bytes is 262,144 in the guard literal of all six clock
    // document sites: the seed's select_slot and select_root, both document entries of
    // read_join, and the fence's own-root read (:429) and slot read (:454), each statement
    // picked by its own FROM-to-end tail (R750P3A-3, V1098-1). Red today: the stub observes
    // nothing.
    void clockConstantEqualsItsLiteral() {
        check([&] {
            DisposableFile file;
            seed(file);
            storage_025::Observed seen;
            QCOMPARE(seed_again(file), occupied);
            QCOMPARE(outcome(service(file)), QString("applied"));
            QCOMPARE(outcome(service(file)), QString("existing_operation"));
            QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
            QVERIFY(observed_in(seen, select_slot_tail, "document", 262144));
            QVERIFY(observed_in(seen, select_root_tail, "document", 262144));
            QVERIFY(observed_in(seen, join_tail, "s.document", 262144));
            QVERIFY(observed_in(seen, join_tail, "e.document", 262144));
            QVERIFY(observed_in(seen, own_root_tail, "document", 262144));
            QVERIFY(observed_in(seen, fence_tail, "document", 262144));
        });
    }

    // W5 (750.17, 750.38; C5): every guarded statement of one seed re-run, one apply and one
    // replay keeps real width <= accounted + 10,245 B and <= 65,536 B; the designated clock
    // seed, clock follow, plan reader and contribution statements ran. Red today: the stub.
    void guardedWidthsWithinBounds() {
        check([&] {
            DisposableFile file;
            seed(file);
            storage_025::Observed seen;
            QCOMPARE(seed_again(file), occupied);
            QCOMPARE(outcome(service(file)), QString("applied"));
            QCOMPARE(outcome(service(file)), QString("existing_operation"));
            QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
            QCOMPARE(seen.width_violation(), QString());
            // Clock seed (bundle.cpp:118), clock follow (follow.cpp:13), the plan header
            // (sqlite_plan_reader_p.hpp:61, pinned by its plan_ref entry against another
            // plan_headers read with the same tail) and a contribution row read (the tail of
            // the plan reader's :32 and of the contribution readers, all row readers).
            for (const storage_025::Observed::Site &site :
                 {storage_025::Observed::Site{select_slot_tail},
                  storage_025::Observed::Site{join_tail},
                  storage_025::Observed::Site{
                      "FROM main.subathon_plan_headers WHERE plan_ref=? LIMIT 2", "plan_ref",
                      subathon::server::detail::GuardKind::ref},
                  storage_025::Observed::Site{
                      "FROM main.subathon_contributions WHERE contribution_id=? LIMIT 2"}})
                QVERIFY2(seen.ran(site), qPrintable(site.tail));
        });
    }

    // W8 `component` (750.2 one row per kind; C1, C2 component_bytes 16,384; Refusals :491):
    // plan F's request numerator as decimal digits 10^(N-1), exactly N bytes, with denominator
    // 1. At N the plan reader returns that exact; at N+1 it refuses with
    // SqlitePlanStorageFailure(result_limit), as on main.
    void planComponentBounds_data() {
        QTest::addColumn<int>("size");
        QTest::addColumn<bool>("refuses"); // V1101-1: each row states its own outcome
        QTest::newRow("component-N") << 16384 << false;
        QTest::newRow("component-N+1") << 16385 << true;
    }
    void planComponentBounds() {
        QFETCH(int, size);
        QFETCH(bool, refuses);
        check([&] {
            DisposableFile file;
            seed(file);
            const auto digits = "1" + QByteArray(size - 1, '0');
            SqliteWriter writer;
            require(writer.open(file.path(), unit_writer_limits) == StorageError::none, "open");
            corrupt(file,
                    "UPDATE main.subathon_plan_requests SET exact_numerator=? WHERE plan_ref=X'46'",
                    digits)();
            std::optional<core::ApplicationPlan> plan;
            QString caught = "none";
            (void)qt_test_support::run_work(
                writer,
                [&](SqliteWorkContext context) -> QVariant {
                    const auto session = context.begin();
                    try {
                        plan = SqliteApplicationPlanStore(session, plan_limits).find("F");
                    } catch (const SqlitePlanStorageFailure &e) {
                        caught = "SqlitePlanStorageFailure:" + QString::number(int(e.reason()));
                        throw;
                    }
                    return 1;
                },
                timeout_ms);
            if (refuses) {
                QCOMPARE(caught, "SqlitePlanStorageFailure:" +
                                     QString::number(int(SqlitePlanStorageReason::result_limit)));
            } else {
                QCOMPARE(caught, QString("none"));
                QVERIFY(plan && plan->revisions.size() == 1 &&
                        plan->revisions.front().captured.requested_effects.size() == 1);
                QVERIFY(plan->revisions.front()
                            .captured.requested_effects.front()
                            .exact_requested_units ==
                        core::Exact(boost::multiprecision::cpp_int(digits.toStdString())));
            }
        });
    }
};

QTEST_GUILESS_MAIN(Storage025ClockTests)
#include "clock_tests.moc"
