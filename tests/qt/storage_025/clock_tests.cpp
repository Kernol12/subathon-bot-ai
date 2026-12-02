// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 (#750) PR3a: C11 clock checkpoint rows (L1-L6, L8) and the clock W4
// constant, on the STORAGE-003 #834 W2-W5 store. A side connection with CHECKs
// ignored writes the corrupt cell into the stopped store; then either the seed
// owner runs again (its readback, sqlite_application_bundle.cpp:118,:122) or one
// real S/Q service attempt runs the clock follow (sqlite_clock_follow.cpp:13).
// Expected outcomes come from the PR #940 contract C11 and its refusal and
// over-allowance tables; seed() and service() repeat w2_w4_probe_tests.cpp:30-96.
#include "fixture.hpp"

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
            QString("%1: writer opens the authentic v22 store").arg(unit));
    const auto result = qt_test_support::run_work(writer, body, timeout_ms);
    require(result.transaction == TransactionOutcome::committed && result.error == WorkError::none,
            QString("%1: acknowledged COMMIT").arg(unit));
}

// The frozen W2-W4 seed: blank v22 store, the SAS1 initial unit and the three
// source units, each committed by its shipped owner.
void seed(const DisposableFile &file) {
    file.create_blank();
    {
        const auto witness = candidate(file, {0, detail::ClockPredecessor::blank, {}, {}});
        SqliteWriter migrator;
        require(migrator.open(file.path(), profile(blank_advance)) == StorageError::none,
                "Migration writer opens the blank disposable file");
        expect_guarded_v22_advance(migrator, compiled_successor(), witness);
    }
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

// The outcome as one comparable token: "applied", or the writer's own refusal
// (whole-unit rollback, no owner failure detail, no response) as "refused:<WorkError>".
QString outcome(const ApplicationServiceCompletion &c) {
    if (c.transaction == TransactionOutcome::committed && c.response &&
        c.response->disposition == D::applied && c.work_error == WorkError::none)
        return "applied";
    if (c.transaction == TransactionOutcome::rolled_back && !c.failure && !c.response)
        return "refused:" + QString::number(int(c.work_error));
    return QString("other{transaction %1, work_error %2}")
        .arg(int(c.transaction))
        .arg(int(c.work_error));
}
QString refused(WorkError e) { return "refused:" + QString::number(int(e)); }

// The seed owner run again on the seeded store, in a unit that never commits.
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
            const auto staged = detail::stage_clock_checkpoint_initial(
                session, configuration, initial_state, initial_checkpoint);
            if (const auto *d = std::get_if<Initial>(&staged))
                got = *d == Initial::already_present ? "already_present"
                      : *d == Initial::conflict      ? "conflict"
                                                     : "inserted";
            else
                got = "error:" + QString::number(int(std::get<WorkError>(staged)));
            return 1;
        },
        timeout_ms);
    return got;
}

// Writes one stored cell exactly as bound, CHECKs ignored, beside the open writer.
Edit corrupt(const DisposableFile &file, const QString &sql, const QVariant &value) {
    return [&file, sql, value] {
        storage_025::Side side(file.path());
        require(side.open() && side.exec("PRAGMA ignore_check_constraints=ON") &&
                    side.exec(sql, {value}),
                "Side edit beside the open writer");
    };
}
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

    // L1 (C11 C4): the seed readback compares slot pending_revision with an expected
    // NULL. A TEXT value there (withheld scalar in B) is conflict, as on main.
    void seedReadbackPending_data() {
        QTest::addColumn<bool>("text");
        QTest::addColumn<QString>("expected");
        QTest::newRow("healthy") << false << "already_present";
        QTest::newRow("L1-text-pending") << true << "conflict";
    }
    void seedReadbackPending() {
        QFETCH(bool, text);
        QFETCH(QString, expected);
        check([&] {
            DisposableFile file;
            seed(file);
            QCOMPARE(seed_again(
                         file, text ? corrupt(file, slot_cell.arg("pending_revision"), QString("1"))
                                    : Edit{}),
                     expected);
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
    // CHECK (sqlite_clock_checkpoint.cpp:132-134) and the UPDATE fails (measured, PR body).
    void followPending_data() {
        QTest::addColumn<QVariant>("value");
        QTest::addColumn<QString>("expected");
        QTest::newRow("L5-text") << QVariant(QString("1")) << refused(WorkError::sql_failure);
        QTest::newRow("L5-blob") << QVariant(QByteArray("1")) << refused(WorkError::sql_failure);
        QTest::newRow("L6-real") << QVariant(1.0) << refused(WorkError::sql_failure);
    }
    void followPending() {
        QFETCH(QVariant, value);
        QFETCH(QString, expected);
        check([&] {
            DisposableFile file;
            seed(file);
            QCOMPARE(
                outcome(service(file, corrupt(file, slot_cell.arg("pending_revision"), value))),
                expected);
        });
    }

    // L8 (over-allowance table, C11): a slot document one byte over the unit's whole
    // result allowance. Seed: WorkError::result_limit; follow: SqliteWorkFailure
    // (result_limit) as the writer's refusal. B charges the withheld value the same (C5).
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

    // W4 (C2 r4): clock_document_bytes is 262,144 in the guard literal of both document
    // entries of read_join and of the seed's select_slot. Red today: the stub observes nothing.
    void clockConstantEqualsItsLiteral() {
        check([&] {
            DisposableFile file;
            seed(file);
            storage_025::Observed seen;
            QCOMPARE(seed_again(file), QString("already_present"));
            QCOMPARE(outcome(service(file)), QString("applied"));
            QVERIFY2(!seen.statements.isEmpty(), "guarded statements observed");
            using K = subathon::server::detail::GuardKind;
            QVERIFY(seen.has("s.document", K::document, 262144));
            QVERIFY(seen.has("e.document", K::document, 262144));
            QVERIFY(seen.has("document", K::document, 262144));
        });
    }
};

QTEST_GUILESS_MAIN(Storage025ClockTests)
#include "clock_tests.moc"
