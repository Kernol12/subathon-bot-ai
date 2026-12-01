// SPDX-License-Identifier: GPL-3.0-or-later
// #834 implementation tests (fix round 2, V834I-4; spec l.598 allows them).
// Each case edits a stopped W2–W4 store outside the writer, with foreign keys
// enforced, and then runs one real S/Q service attempt. The governed follow and
// the closure fence must refuse through the writer, never commit or disclose.
// The frozen W2–W4 runner and its helpers stay unchanged; the seed below repeats
// its typed SAS1 seed through the same shipped owners.
#include "w2_w4_observer.hpp"

#include <subathon/server/application_service.hpp>
#include <subathon/server/receipt_intake.hpp>

#include <limits>

namespace storage_003_w2_w4 {
namespace {
using D = ApplicationServiceDisposition;
using Transaction = TransactionOutcome;

template <typename Body> void commit_unit(const DisposableFile &file, const char *unit, Body body) {
    SqliteWriter writer;
    require(writer.open(file.path(), unit_writer_limits) == StorageError::none,
            QString("%1: writer opens the authentic v22 store").arg(unit));
    const auto result = qt_test_support::run_work(writer, body, timeout_ms);
    require(result.transaction == Transaction::committed && result.error == WorkError::none,
            QString("%1: acknowledged COMMIT").arg(unit));
}

// The frozen W2–W4 seed: blank v22 store, the SAS1 initial unit and the three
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
        const auto *disposition = std::get_if<SqliteBundleInitialDisposition>(&staged);
        require(disposition && *disposition == SqliteBundleInitialDisposition::inserted,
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

struct Outcome {
    ApplicationServiceCompletion completion;
    Ports::Trace trace;
};

// One real S/Q service attempt on its own writer with the service limits.
Outcome attempt(const DisposableFile &file) {
    SqliteWriter writer;
    require(writer.open(file.path(), service_writer_limits) == StorageError::none,
            "Service writer opens the store");
    Ports facts;
    auto ports = facts.ports();
    OriginalApplicationService service(writer, ports);
    std::optional<ApplicationServiceCompletion> done;
    require(
        service.enqueue(command, [&done](ApplicationServiceCompletion c) { done = std::move(c); })
                .error == StorageError::none,
        "The writer admits the service work");
    require(QTest::qWaitFor([&done] { return done.has_value(); }, timeout_ms),
            "The service work completes");
    return {std::move(*done), facts.trace()};
}

QString tuple(const ApplicationServiceCompletion &c) {
    return QString("{transaction %1, work_error %2, failure %3, response %4}")
        .arg(static_cast<int>(c.transaction))
        .arg(static_cast<int>(c.work_error))
        .arg(c.failure ? QString::number(static_cast<int>(c.failure->source)) : QString("none"))
        .arg(c.response ? QString::number(static_cast<int>(c.response->disposition))
                        : QString("none"));
}

// The writer's own refusal: whole-unit rollback with the given work error, no
// owner failure detail and no response, after exactly the expected ports.
void expect_refused(const Outcome &o, WorkError error, const Ports::Trace &trace,
                    const char *what) {
    const auto &c = o.completion;
    require(o.trace == trace, QString("%1: expected port trace").arg(what));
    require(c.transaction == Transaction::rolled_back && c.work_error == error && !c.failure &&
                !c.response,
            QString("%1: writer refusal, got ").arg(what) + tuple(c));
}

void applied_basis(const DisposableFile &file) {
    seed(file);
    const auto applied = attempt(file);
    require(applied.trace == fresh_path && applied.completion.response &&
                applied.completion.response->disposition == D::applied,
            "The W3 basis commits B/2/2, got " + tuple(applied.completion));
}

// Closed edits of a stopped store outside the writer, foreign keys enforced,
// each changing exactly one row.
void edit_stopped(const DisposableFile &file, const std::vector<SqlStatement> &statements) {
    const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(file.path());
        db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=0");
        const auto run = [&] {
            require(db.open(), "Open the stopped store for the probe edit");
            QSqlQuery query(db);
            require(query.exec("PRAGMA foreign_keys=ON") && query.exec("PRAGMA foreign_keys") &&
                        query.next() && query.value(0).toInt() == 1,
                    "The probe edit keeps foreign keys enforced");
            query.finish();
            require(query.exec("BEGIN IMMEDIATE"), query.lastError().text());
            for (const auto &statement : statements) {
                require(query.prepare(statement.sql), query.lastError().text());
                for (const auto &value : statement.bindings)
                    query.addBindValue(value);
                require(query.exec(), query.lastError().text());
                require(query.numRowsAffected() == 1, "The probe edit changes exactly one row");
            }
            query.finish();
            require(query.exec("COMMIT"), query.lastError().text());
        };
        try {
            run();
        } catch (...) {
            db.close();
            db = {};
            QSqlDatabase::removeDatabase(name);
            throw;
        }
        db.close();
    }
    QSqlDatabase::removeDatabase(name);
}

} // namespace
} // namespace storage_003_w2_w4

using namespace storage_003_w2_w4;

class Storage003W2W4ProbeTests final : public QObject {
    Q_OBJECT

  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // V834I-1: the own root is relabelled and the predecessor root deleted, so
    // no root is based at the record's persisted head. The slot still exists,
    // so the own root is required and the retry refuses before disclosure.
    void fenceRequiresOwnRootOnceSlotted() {
        check([] {
            DisposableFile file;
            applied_basis(file);
            edit_stopped(file, {{"UPDATE main.subathon_clock_evidence SET operation_ref=X'5A',"
                                 "document=? WHERE revision=2 AND ordinal=0",
                                 {wrong_operation_root}},
                                {"DELETE FROM main.subathon_clock_evidence "
                                 "WHERE revision=1 AND ordinal=0",
                                 {}}});
            expect_refused(attempt(file), WorkError::sql_failure, fenced_path,
                           "Missing own root without predecessor");
        });
    }

    // V834I-2: the selected seed root's installation disagrees with the slot
    // document. The follow refuses before any write.
    void followRefusesRootIdentityDrift() {
        check([] {
            DisposableFile file;
            seed(file);
            edit_stopped(file, {{"UPDATE main.subathon_clock_evidence SET installation_ref=X'5A5A' "
                                 "WHERE revision=1 AND ordinal=0",
                                 {}}});
            expect_refused(attempt(file), WorkError::sql_failure, fresh_path,
                           "Seed root installation drift");
        });
    }

    // V834I-2: the own root's installation, timer and lineage are rewritten.
    // The fence compares them with the slot document and refuses.
    void fenceRefusesOwnRootIdentityDrift() {
        check([] {
            DisposableFile file;
            applied_basis(file);
            edit_stopped(file, {{"UPDATE main.subathon_clock_evidence SET installation_ref=X'5A5A',"
                                 "timer_ref=X'5B',lineage_ref=X'5C' WHERE revision=2 AND ordinal=0",
                                 {}}});
            expect_refused(attempt(file), WorkError::sql_failure, fenced_path,
                           "Own root identity drift");
        });
    }

    // V834I-7 (pins M7, fence half): only the own root's timer differs from the
    // slot document; its installation still matches. The fence refuses.
    void fenceRefusesOwnRootTimerDrift() {
        check([] {
            DisposableFile file;
            applied_basis(file);
            edit_stopped(file, {{"UPDATE main.subathon_clock_evidence SET timer_ref=X'5B' "
                                 "WHERE revision=2 AND ordinal=0",
                                 {}}});
            expect_refused(attempt(file), WorkError::sql_failure, fenced_path,
                           "Own root timer drift");
        });
    }

    // V834I-7 (pins M7, follow half): only the selected seed root's lineage
    // differs from the slot document. The follow refuses before any write.
    void followRefusesRootLineageDrift() {
        check([] {
            DisposableFile file;
            seed(file);
            edit_stopped(file, {{"UPDATE main.subathon_clock_evidence SET lineage_ref=X'5C' "
                                 "WHERE revision=1 AND ordinal=0",
                                 {}}});
            expect_refused(attempt(file), WorkError::sql_failure, fresh_path,
                           "Seed root lineage drift");
        });
    }

    // V834I-7 P3 (pins M8): a consistent offline rewrite of the installation in
    // the slot document and the only root, so slot and root agree but differ
    // from the command's typed principal installation I. The service refuses.
    void serviceRefusesUntypedInstallation() {
        check([] {
            DisposableFile file;
            seed(file);
            auto rewritten = slot_document;
            require(rewritten.mid(1, 5) == QByteArray::fromHex("0000000149"),
                    "The slot document starts with installation I");
            rewritten[5] = 'Z';
            edit_stopped(file, {{"UPDATE main.subathon_clock_checkpoint SET document=? "
                                 "WHERE singleton=1",
                                 {rewritten}},
                                {"UPDATE main.subathon_clock_evidence SET installation_ref=X'5A' "
                                 "WHERE revision=1 AND ordinal=0",
                                 {}}});
            expect_refused(attempt(file), WorkError::sql_failure, fresh_path,
                           "Consistent installation rewrite");
        });
    }

    // M5b pin: a second own root for S/Q under another installation (allowed
    // by the installation-keyed index) is a duplicated selection and refuses.
    void fenceRefusesDuplicateOwnRoot() {
        check([] {
            DisposableFile file;
            applied_basis(file);
            edit_stopped(file,
                         {{"INSERT INTO main.subathon_clock_evidence VALUES(3,0,0,X'59',X'54',"
                           "X'4C',X'42',X'4B',0,X'53',X'51',NULL,NULL,NULL,NULL,1,NULL,NULL,NULL,"
                           "1,?)",
                           {applied_root}}});
            expect_refused(attempt(file), WorkError::sql_failure, fenced_path,
                           "Duplicate own root");
        });
    }

    // V834I-3: generation exhaustion refuses before writes as the writer's own
    // resource_limit, with no bundle failure detail.
    void followRefusesCounterExhaustion() {
        check([] {
            DisposableFile file;
            seed(file);
            edit_stopped(file, {{"UPDATE main.subathon_clock_checkpoint SET generation=? "
                                 "WHERE singleton=1",
                                 {qint64(std::numeric_limits<qint64>::max())}}});
            expect_refused(attempt(file), WorkError::resource_limit, fresh_path,
                           "Generation exhaustion");
        });
    }
};

QTEST_GUILESS_MAIN(Storage003W2W4ProbeTests)
#include "w2_w4_probe_tests.moc"
