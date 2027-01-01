// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STORAGE-021 (#609) control fixture and owning-port oracles, moved unchanged out of
// control_tests.cpp (pure move, 776.72 (a)) so RULES-007 (#776) can replay the v23 owning-port
// sequence at its successor head. Needs STORAGE_021_CAPTURE_VECTOR and the v22 donor.
#include "../storage_003/constraint_specimen.hpp"
#include "../../fixtures/valuation_snapshot_codec_vectors.hpp"
#include "contribution_review_writer_access.hpp"
#include "owner_checks.hpp"
#include "fake_ops02_update_hold.hpp"
#include "sqlite_v23_rebuild.hpp"
#include "sqlite_successor_catalog.hpp"
#include "sqlite_terminal_partition.hpp"
#ifdef SUBATHON_RATES_015_V24
#include "../rate_override_removal/fixture.hpp"
#include "../rates_015/v24_entry.hpp"
#include "sqlite_clock_checkpoint.hpp"
#include <QSqlQuery>
#include <map>
#include <subathon/server/sqlite_reference_authority.hpp>
#endif

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <subathon/server/contribution_review.hpp>
#include <subathon/server/sqlite_application_plans.hpp>
#include <subathon/server/sqlite_financial_refunds.hpp>
#include <subathon/server/sqlite_milestone_groups.hpp>
#include <subathon/server/sqlite_modifier_activations.hpp>
#include <subathon/server/sqlite_rate_overrides.hpp>
#include <subathon/server/sqlite_reference_capture.hpp>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QTest>
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

#include <algorithm>
#include <limits>
#include <thread>
#include <type_traits>

namespace {
using namespace storage_003_fixture;
using namespace subathon::server::detail;
using subathon::server::detail::testing::FakeOps02UpdateHoldIssuer;

using RebuildEntry = decltype(&enqueue_v23_rebuild);
template <class Witness>
constexpr bool can_enqueue_rebuild =
    std::is_invocable_v<RebuildEntry, Witness, Ops02UpdateHold, V23StoppedWriterLease,
                        V23RebuildBudget, V23Cancellation, SqliteMigrationRunner::Completion>;

static_assert(can_enqueue_rebuild<V22PreOpenWitness>);
static_assert(!can_enqueue_rebuild<V23PreOpenObservation>);
static_assert(!std::is_convertible_v<V23PreOpenObservation, V22PreOpenWitness>);
static_assert(!std::is_constructible_v<V22PreOpenWitness, V23PreOpenObservation>);

constexpr MigrationAdmission invalid{StorageError::invalid_options,
                                     MigrationReason::invalid_manifest};

void expect_admission(MigrationAdmission actual, MigrationAdmission expected) {
    require(actual.error == expected.error && actual.reason == expected.reason,
            QString("Admission error/reason %1/%2, expected %3/%4")
                .arg(static_cast<int>(actual.error))
                .arg(static_cast<int>(actual.reason))
                .arg(static_cast<int>(expected.error))
                .arg(static_cast<int>(expected.reason)));
}

QByteArray main_digest(const QString &path) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    require(file.open(QIODevice::ReadOnly) && hash.addData(&file), "Hash disposable main file");
    return hash.result();
}

QByteArray wal_bytes(const QString &path) {
    QFile wal(path + "-wal");
    if (!wal.exists())
        return {};
    require(wal.open(QIODevice::ReadOnly), "Open disposable WAL for byte comparison");
    auto bytes = wal.readAll();
    require(wal.error() == QFileDevice::NoError && bytes.size() == wal.size(),
            "Read all disposable WAL bytes");
    return bytes;
}

struct FileState {
    QByteArray main;
    QByteArray wal;

    bool operator==(const FileState &) const = default;
};

void verify_scan_donor(const DisposableFile &file) {
    expect_rows(read_stopped(file,
                             "SELECT page_count, page_size, auto_vacuum, "
                             "(SELECT count(*) FROM subathon_plan_revisions) "
                             "FROM pragma_page_count(), pragma_page_size(), pragma_auto_vacuum()",
                             1),
                {{integer(1024), integer(4096), integer(0), integer(128)}},
                "Pinned scan donor SQL extent, page size, auto-vacuum and copy row count");
}

class Fixture final {
  public:
    explicit Fixture(const QString &donor, bool scan_control = false) {
        require(!QFileInfo::exists(donor + "-wal") && !QFileInfo::exists(donor + "-shm") &&
                    !QFileInfo::exists(donor + "-journal"),
                "Stopped donor has no sidecars");
        require(QFile::copy(donor, file.path()), "Copy stopped donor to disposable storage");
        require(file.seal().toHex() ==
                    storage_021_donor_pin(1024),
                "Disposable copy matches independently pinned v22 donor");
        const auto before = file.seal();
        auto inspected = inspect_v22_pre_open(file.path(), setup_profile);
        require(std::holds_alternative<V22PreOpenWitness>(inspected) && file.seal() == before,
                "Authenticate v22 donor without changing its bytes");
        witness = std::get<V22PreOpenWitness>(std::move(inspected));
        if (scan_control)
            verify_scan_donor(file);
        open(writer);
        settings = owner_settings(writer);
    }

    void open(SqliteWriter &owner) const {
        require(owner.open(file.path(), setup_profile) == StorageError::none,
                "Open ordinary writer on disposable v22 donor");
    }

    // Queue rejection is the observable check that setup obtained a live reservation.
    V23StoppedWriterLease reserve() {
        auto lease = V23RebuildAccess::acquire(writer);
        require(writer.enqueue_work([](auto) { return QVariant{}; }, [](auto) {}) ==
                    StorageError::busy,
                "Idle owner obtained a live reservation");
        return lease;
    }

    FileState file_state() const { return {main_digest(file.path()), wal_bytes(file.path())}; }

    void require_unchanged(const FileState &before) const {
        require(file_state() == before && !QFileInfo::exists(file.path() + "-journal"),
                "Main and WAL bytes are unchanged and no rollback journal remains");
    }

    void reject(V23StoppedWriterLease lease, Ops02UpdateHold hold, MigrationAdmission expected,
                V23RebuildBudget budget = {}, bool null_completion = false) {
        const auto before = file_state();
        auto calls = std::make_shared<int>(0);
        SqliteMigrationRunner::Completion completion;
        if (!null_completion)
            completion = [calls](auto) { ++*calls; };
        expect_admission(enqueue_v23_rebuild(witness, std::move(hold), std::move(lease), budget, {},
                                             std::move(completion)),
                         expected);
        QCoreApplication::processEvents();
        require(*calls == 0, "Synchronous refusal delivers no completion");
        require_unchanged(before);
    }

    DisposableFile file;
    V22PreOpenWitness witness;
    SqliteWriter writer;
    QList<SqlRows> settings; // owner TEMP and spill values before any run
};

void commit_v23(Fixture &f, V23RebuildBudget budget = {}) {
    require(f.witness.version == 22 && f.witness.prefix == QByteArray::fromHex(prefix22) &&
                f.witness.projection_objects == 292,
            "Exact independent v22 predecessor identity");
    const auto result = collect_migration<MigrationResult>([&](auto done) {
        return enqueue_v23_rebuild(f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(), budget,
                                   {}, std::move(done));
    });
    require(result.reason == MigrationReason::none,
            QString("Ordinary private v23 owner failed to commit, reason %1")
                .arg(static_cast<int>(result.reason)));
    expect_current(result, 23, 1);
}

void commit_and_stop_v23(Fixture &f, int expected_revisions = 128) {
    commit_v23(f);
    shutdown_writer(f.writer);
    authenticate_stopped_v23(f.file, expected_revisions);
}

void require_not_v22(const DisposableFile &file) {
    const auto before = file.seal();
    const auto inspected = inspect_v22_pre_open(file.path(), setup_profile);
    const auto *reason = std::get_if<MigrationReason>(&inspected);
    require(reason && *reason == MigrationReason::unsupported_version && file.seal() == before,
            "Authentic v23 does not yield a v22 predecessor witness");
}

void normal_v23_reopen(Fixture &f) {
    commit_and_stop_v23(f);
    const auto before = f.file.seal();
    SqliteWriter reopened;
    require(reopened.open(f.file.path(), setup_profile) == StorageError::none,
            "Normal v23 writer opens");
    require(reopened.enqueue({{"CREATE TABLE subathon_test_reopen_probe(v INTEGER)", {}}},
                             [](auto) {}) == StorageError::invalid_batch,
            "Reopened writer enforces the governing SQL policy");
    const auto result = reopened.run_idle_owner_work([](auto context) {
        const auto session = context.begin();
        expect_rows(session.execute({"PRAGMA foreign_keys", {}}), {{integer(1)}},
                    "Normal reopen enables foreign keys");
        require(!CatalogWriterAccess::verified_v22(session), "Reopen does not classify as v22");
        session.commit();
        return 1;
    });
    expect_commit(result);
    expect_migration_rollback(
        migrate(reopened, request(MigrationMode::inspect, compiled_successor())),
        MigrationReason::unsupported_version);
    shutdown_writer(reopened);
    require(f.file.seal() == before, "Normal reopen and v22-only inspection preserve the store");
    require_not_v22(f.file);
}

// `past_list` is the normal-reopen unknown head (872.17, contract 03.9): the authenticated
// history runs through the highest sealed successor entry, from the same seal the writer
// recognizes, and one unknown row follows it. `future` stays the private-inspection specimen.
enum class V23Drift { digest, projection, future, past_list };

MigrationReason prepare_v23_drift(const DisposableFile &file, V23Drift drift) {
    // Each stopped copy gets one alteration. Authenticate it independently of
    // both product inspection paths before checking the refusal.
    auto history = history23();
    if (drift == V23Drift::projection) {
        ConstraintSpecimen(file).drift(ConstraintSpecimen::Drift::index22);
        expect_rows(read_stopped(file,
                                 "SELECT tbl_name FROM sqlite_schema WHERE type='index' "
                                 "AND name='subathon_test_v22_drift'",
                                 2),
                    {{QStringLiteral("subathon_clock_evidence")}}, "Projection drift is present");
    } else {
        const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            const auto remove = qScopeGuard([&] {
                db = {};
                QSqlDatabase::removeDatabase(name);
            });
            db.setDatabaseName(file.path());
            require(db.open(), "Open detached v23 history specimen");
            QSqlQuery query(db);
            if (drift == V23Drift::digest) {
                auto digest = QByteArray::fromHex(v23_digest);
                digest[0] = char(static_cast<unsigned char>(digest.at(0)) ^ 1);
                require(query.prepare("UPDATE subathon_migration_history SET content_sha256=? "
                                      "WHERE version=23"),
                        "Prepare v23 digest drift");
                query.addBindValue(digest);
                history.back().back() = blob(digest);
            } else if (drift == V23Drift::past_list) {
                qint64 version = 23;
                const auto append = [&](const QString &id, const QByteArray &digest) {
                    require(query.prepare("INSERT INTO subathon_migration_history VALUES(?,?,?)"),
                            "Prepare one appended history row");
                    query.addBindValue(++version);
                    query.addBindValue(id);
                    query.addBindValue(digest);
                    history.append(SqlRow{integer(version), id, blob(digest)});
                };
                for (const auto &entry : sqlite_successor_catalog().entries) {
                    append(QString::fromUtf8(entry.id.data(), qsizetype(entry.id.size())),
                           QByteArray::fromHex(QByteArray(entry.step_sha256_hex.data(),
                                                          qsizetype(entry.step_sha256_hex.size()))));
                    require(entry.version == version && query.exec() &&
                                query.numRowsAffected() == 1,
                            "Write one sealed successor history row");
                }
                append(QStringLiteral("unknown-future-head"), QByteArray(32, 'F'));
            } else {
                require(query.prepare("INSERT INTO subathon_migration_history VALUES(24,?,?)"),
                        "Prepare a structurally valid unknown head");
                const auto digest = QByteArray(32, 'F');
                query.addBindValue(QStringLiteral("unknown-future-head"));
                query.addBindValue(digest);
                history.append(
                    SqlRow{integer(24), QStringLiteral("unknown-future-head"), blob(digest)});
            }
            require(query.exec() && query.numRowsAffected() == 1,
                    drift == V23Drift::past_list ? "Write the unknown row past the sealed entries"
                                                 : "Change exactly one history row");
        }
    }
    expect_rows(read_stopped(file, select_history, std::max<qsizetype>(25, history.size())),
                history, "Exact altered history specimen");
    switch (drift) {
    case V23Drift::digest:
        return MigrationReason::catalog_mismatch;
    case V23Drift::projection:
        return MigrationReason::schema_mismatch;
    case V23Drift::future:
    case V23Drift::past_list:
        return MigrationReason::unsupported_version;
    }
    Q_UNREACHABLE();
}

void refuse_v23_reopen(const DisposableFile &file, MigrationReason expected) {
    const auto before = file.seal();
    SqliteWriter owner;
    const auto opened = owner.open(file.path(), setup_profile);
    require(opened == StorageError::none, "Normal open permits typed inspection-only refusal");
    const auto calls = std::make_shared<int>(0);
    const auto admission = SqliteMigrationRunner::enqueue(
        owner, request(MigrationMode::advance, compiled_successor()),
        [calls](auto) { ++*calls; });
    bool ran = false;
    const auto work = owner.run_idle_owner_work([&](auto) {
        ran = true;
        return 1;
    });
    shutdown_writer(owner);
    expect_admission(admission, {StorageError::invalid_options, expected});
    require(*calls == 0 && !ran && work.error == WorkError::protocol_error &&
                work.transaction == TransactionOutcome::not_started && !work.value,
            "Unusable store runs no ordinary migration or idle work");
    require(file.seal() == before && !QFileInfo::exists(file.path() + "-journal"),
            "Refused reopen leaves the stopped store unchanged");
}

auto attempt_w1(SqliteWriter &owner) {
    using Result = std::variant<SqliteBundleInitialDisposition, WorkError>;
    const auto staged = std::make_shared<std::optional<Result>>();
    const auto work = owner.run_idle_owner_work([staged](auto context) {
        using namespace subathon::core;
        const auto session = context.begin();
        const ApplicationStateSnapshot snapshot{
            "A", {"E", "active"},
            "W", {TimerLifecycle::Active, CountdownPhase::Main, 10000, 0, false},
            0,   {}};
        *staged = stage_clock_checkpoint_initial(
            session, {{RetainedKind::configuration, "W"}, "configuration", {}}, snapshot,
            {"I", "T", "L", {"S", "J"}, 1000, 0, slot_document, seed_root});
        // If a refusal accidentally left a pending write, commit on this
        // disposable store so the stopped-file check can observe it.
        session.commit();
        return 1;
    });
    expect_commit(work);
    require(staged->has_value(), "W1 staging body reached its typed result");
    return staged->value();
}

void w1_v22_positive(Fixture &f) {
    const auto staged = attempt_w1(f.writer);
    const auto *inserted = std::get_if<SqliteBundleInitialDisposition>(&staged);
    require(inserted && *inserted == SqliteBundleInitialDisposition::inserted,
            "Identical W1 input is valid and inserts on authentic v22");
    shutdown_writer(f.writer);
    expect_rows(read_stopped(f.file, select_head, 2), initial_head,
                "Positive control physically installed its initial head");
}

void w1_refuses_v23(Fixture &f) {
    commit_v23(f);
    const auto before = f.file_state();
    const auto staged = attempt_w1(f.writer);
    const auto *refusal = std::get_if<WorkError>(&staged);
    f.require_unchanged(before);
    shutdown_writer(f.writer);
    require(refusal && *refusal == WorkError::invalid_statement,
            "W1 refuses exact v23 with a type");
    authenticate_stopped_v23(f.file);
    expect_rows(read_stopped(f.file, select_head, 2), {}, "W1 leaves the head empty");
    expect_rows(read_stopped(f.file, "SELECT singleton FROM subathon_clock_checkpoint", 2), {},
                "W1 leaves the checkpoint empty");
    expect_rows(read_stopped(f.file, "SELECT revision FROM subathon_clock_evidence", 2), {},
                "W1 leaves the evidence empty");
    require_not_v22(f.file);
}

namespace core = subathon::core;
const ReferenceInitialCapture capture{
    {"I", {{"synthetic.reference.v1", "A"}, "N", "E"}}, {7}, {0}, "C", "X", "V", {"P", 1}, "Y"};

template <class Body> void committed_work(SqliteWriter &writer, Body body) {
    std::exception_ptr problem;
    const auto result = writer.run_idle_owner_work([&](auto context) {
        const auto session = context.begin();
        try {
            body(session);
            session.commit();
            return QVariant(1);
        } catch (...) {
            problem = std::current_exception();
            throw;
        }
    });
    if (problem)
        std::rethrow_exception(problem);
    expect_commit(result);
}

template <class Failure, class Reason, class Body>
void refused_work(SqliteWriter &writer, Reason reason, Body body) {
    bool returned = false;
    std::optional<Reason> caught;
    const auto result = writer.run_idle_owner_work([&](auto context) {
        const auto session = context.begin();
        try {
            body(session);
            returned = true;
            session.commit();
            return QVariant(1);
        } catch (const Failure &failure) {
            caught = failure.reason();
            throw;
        }
    });
    require(!returned && caught == reason && !result.value &&
                result.transaction == TransactionOutcome::rolled_back &&
                result.error == WorkError::work_exception,
            QString("Expected typed rollback without a result; reason %1 (expected %2), work %3")
                .arg(caught ? int(*caught) : -1)
                .arg(int(reason))
                .arg(int(result.error)));
}

// Use the independently frozen reference capture A SQL for intake and plan/SRX
// prerequisites. The normal typed port admits the capture index.
void seed_capture_rows(const SqliteWorkSession &session) {
    QFile file(STORAGE_021_CAPTURE_VECTOR);
    require(file.open(QIODevice::ReadOnly), "Open frozen reference capture vectors");
    const auto a = QJsonDocument::fromJson(file.readAll()).object()["captures"].toObject()["A"].toObject();
    for (auto part : {"intake", "capture"}) {
        for (const auto value : a[part].toArray()) {
            const auto row = value.toObject();
            SqlStatement statement{row["sql"].toString(), {}};
            for (const auto binding : row["bindings"].toArray()) {
                const auto cell = binding.toObject();
                const auto type = cell["type"].toString();
                require(type == "null" || type == "blob" || type == "integer", "Frozen binding type");
                statement.bindings.append(
                    type == "null" ? QVariant{} : type == "blob"
                        ? QVariant(QByteArray::fromHex(cell["hex"].toString().toLatin1()))
                        : QVariant(cell["decimal"].toString().toLongLong()));
            }
            (void)session.execute(statement);
        }
    }
}
// Capture A through its port, the revisions 2 and 3 of plan P and a hold on each revision, through
// the writer of any store that W1 has initialized: v22 or version 1 of the release (#738).
void seed_owning_rows(SqliteWriter &writer) {
    committed_work(writer, [](const auto &session) {
        seed_capture_rows(session);
        require(SqliteReferenceCaptureStore(session).retain_initial(capture) ==
                    ReferenceCaptureRetainDisposition::inserted,
                "Normal reference capture admitted");
        const SqliteApplicationPlanStore plans(session);
        const auto initial = plans.find_revision("P", 1);
        require(initial.has_value(), "Read the frozen initial plan");
        auto next = initial->revision;
        next.override_decision = core::PlanOverrideDecision{
            core::OverrideAuthority::authorized, "actor", "revision reason", "decision"};
        for (std::uint64_t rev : {1, 2, 3}) {
            if (rev > 1) {
                next.revision = rev;
                next.parent_revision = rev - 1;
                require(plans.append("P", rev - 1, next) == SqlitePlanAppendDisposition::appended,
                        "Normal legacy revision appended");
            }
            // The older refund guard prevents creating holds via the v22 facade.
            const auto name = QString("X'%1'").arg(QString("hold-%1").arg(rev).toLatin1().toHex());
            const QVariantList key{encode_plan_revision_uint64(rev)};
            (void)session.execute({"INSERT INTO subathon_hold_mutations(mutation_ref,mutation_kind,"
                                   "subject_kind,subject_id,expected_count,entry_count) VALUES(?,0,0,zeroblob(8),0,1)",
                                   {QByteArray("hold-") + QByteArray::number(rev)}});
            (void)session.execute({
                QString("INSERT INTO subathon_hold_causes(hold_ref,subject_kind,subject_id,contribution_id,"
                        "source_receipt_id,event_ref,root_event_ref,configuration_ref,arrival_context_ref,command_scope,"
                        "command_ref,command_format_ref,command_document,cause_kind,first_detection_ref,plan_evidence_kind,"
                        "plan_ref,plan_revision,extent,occurrence_count,missing_policy_reason) "
                        "VALUES(%1,0,zeroblob(8),zeroblob(8),X'0000000000000007',X'56',X'56',X'43',X'58',X'73',"
                        "%1,X'69',X'',2,%1,0,X'50',?,0,1,X'70')").arg(name), key});
            for (auto sql : {
                "INSERT INTO subathon_hold_cause_observations VALUES(%1,X'41',X'6F',X'',NULL,NULL,NULL,NULL,NULL,NULL)",
                "INSERT INTO subathon_hold_detections VALUES(%1,%1,NULL,X'7631',X'61',X'')",
                "INSERT INTO subathon_hold_detection_observations VALUES(%1,X'41',X'6F',X'',NULL,NULL,NULL,NULL,NULL,NULL)",
                "INSERT INTO subathon_hold_versions VALUES(%1,X'7631',1,NULL,0,%1,NULL,NULL)",
                "INSERT INTO subathon_hold_heads VALUES(%1,X'7631',1)"})
                (void)session.execute({QString::fromLatin1(sql).arg(name), {}});
            (void)session.execute({
                QString("INSERT INTO subathon_hold_occurrences SELECT %1,ordinal,action_ref,action_version_ref,"
                        "rule_ref,target_ref,unit,exact_numerator,exact_denominator,requested_units,"
                        "calculation_explanation FROM subathon_plan_requests WHERE plan_ref=X'50' AND revision=?")
                    .arg(name), key});
        }
    });
}
void seed_owning_ports(Fixture &f) {
    require(attempt_w1(f.writer) == decltype(attempt_w1(f.writer)){SqliteBundleInitialDisposition::inserted},
            "Ordinary W1 installs the v22 application state");
    seed_owning_rows(f.writer);
}
// EVK1 links frozen RSV1-02, where EUR to USD is exactly 6/5.
const QByteArray snapshot_key("S\0\xff", 3);
const QByteArray snapshot_evk = QByteArray::fromHex(
    "45564b31000000015200000002313000000003455552000000035553440000000136000000013501000000035300ff");
const QByteArray exact_key_format("subathon.internal.exact-valuation-key.v1");
void install_exact(const DisposableFile &file, std::uint64_t revision, bool wrong_fk_control) {
    const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    const auto remove = qScopeGuard([&] {
        db = {};
        QSqlDatabase::removeDatabase(name);
    });
    db.setDatabaseName(file.path());
    require(db.open(), "Open detached disposable successor specimen");
    QSqlQuery q(db);
    require(q.exec("PRAGMA foreign_keys=ON") && q.exec("PRAGMA foreign_keys") && q.next() &&
                q.value(0).toInt() == 1,
            "Detached fixture enforces foreign keys");
    const auto update = [&](const QVariant &snapshot) {
        require(q.prepare("UPDATE subathon_plan_revisions SET valuation_format=1,valuation_state=2,"
                          "monetary=1,original_decimal=X'3130',currency=X'455552',resolution_ref=X'52',"
                          "exact_format_ref=?,exact_document=?,exact_snapshot_ref=? "
                          "WHERE plan_ref=X'50' AND revision=?"),
                "Prepare exact specimen with otherwise identical update");
        q.addBindValue(exact_key_format);
        q.addBindValue(snapshot_evk);
        q.addBindValue(snapshot);
        q.addBindValue(encode_plan_revision_uint64(revision));
        return q.exec();
    };
    if (wrong_fk_control) {
        require(!update(QByteArray("absent-snapshot")) &&
                    q.lastError().databaseText().contains("FOREIGN KEY constraint failed"),
                "r3: a missing exact snapshot target refuses through the enforced FK");
        require(q.exec("SELECT sum(valuation_format) FROM subathon_plan_revisions WHERE plan_ref=X'50'") &&
                    q.next() && q.value(0).toInt() == 0,
                "Wrong FK attempt left no exact row");
        for (const QString table : {"subathon_receipts", "subathon_receipt_attempts"})
            require(q.exec("UPDATE " + table + " SET money_original_decimal=X'3130',"
                           "money_currency=X'455552' WHERE receipt_id=X'0000000000000007'") &&
                        q.numRowsAffected() == 1,
                    "Exact valuation source has matching observed EUR 10");
        constexpr auto document = subathon::test::valuation_snapshot::populated_document;
        require(q.exec(QString("INSERT INTO subathon_valuation_snapshots VALUES(X'5300ff',"
                               "CAST('subathon.internal.valuation-snapshot.v1' AS BLOB),X'%1')")
                           .arg(QByteArray(document.data(), qsizetype(document.size())).toHex())),
                "Install independently frozen RSV1-02 snapshot");
    }
    require(update(snapshot_key) && q.numRowsAffected() == 1, "Install canonical snapshot-linked valuation");
}
void verify_exact(const DisposableFile &file, const char *tags) {
    expect_v23_inspection(file, MigrationReason::none);
    expect_rows(read_stopped(file, "SELECT group_concat(valuation_format,'') FROM "
                                  "(SELECT valuation_format FROM subathon_plan_revisions "
                                  "WHERE plan_ref=X'50' ORDER BY revision)", 1),
                {{QString::fromLatin1(tags)}}, "Exact expected legacy/exact revision order");
    const auto rows = read_stopped(file, "SELECT exact_format_ref,exact_document,exact_snapshot_ref,"
                                         "historical_resolution_ref,effective_rate_decimal "
                                         "FROM subathon_plan_revisions WHERE plan_ref=X'50' "
                                         "AND valuation_format=1", 3);
    for (const auto &row : rows)
        expect_rows({row}, {{blob(exact_key_format), blob(snapshot_evk), blob(snapshot_key), {}, {}}},
                    "Exact BLOBs, linked snapshot and absent legacy valuation scalars");
}
using Port = void (*)(const SqliteWorkSession &, std::uint64_t, bool);
void plan_port(const SqliteWorkSession &s, std::uint64_t rev, bool chain) {
    const SqliteApplicationPlanStore store(s);
    if (chain) {
        (void)store.find("P");
        return;
    }
    const auto value = store.find_revision("P", rev);
    require(value && value->plan_ref == "P" && value->revision.revision == rev &&
                value->revision.parent_revision == (rev == 1 ? std::nullopt : std::optional{rev - 1}) &&
                value->revision.captured.valuation.state == core::PlanValuationState::not_applicable &&
                value->revision.captured.requested_effects.size() == 1 &&
                value->revision.captured.requested_effects.front().requested_units == 600000,
            "Plan returns authoritative selected legacy body and parent key");
}
void bundle_port(const SqliteWorkSession &s, std::uint64_t rev, bool) {
    const auto value = SqliteApplicationBundleStore(s).read_inputs(
        {"P", rev}, ApplicationSubjectKind::contribution);
    require(value.disposition == SqliteBundleInputDisposition::ready && value.inputs &&
                value.inputs->selected_plan.revision == rev &&
                value.inputs->selected_plan.captured.requested_effects.size() == 1 &&
                value.inputs->selected_plan.captured.requested_effects.front().requested_units == 600000 &&
                value.inputs->current_state.token == "A" && value.inputs->current_contribution,
            "Bundle returns authoritative legacy inputs and W1 head");
}
void hold_port(const SqliteWorkSession &s, std::uint64_t rev, bool) {
    const auto name = "hold-" + std::to_string(rev);
    const auto value = SqliteApplicationHoldStore(s).find(name);
    require(value && value->current_version.locator.hold_ref == name &&
                value->current_version.locator.version_ref == "v1" && value->cause.plan_evidence.plan &&
                value->cause.plan_evidence.plan->revision == rev &&
                value->cause.plan_evidence.occurrences.size() == 1 &&
                value->cause.plan_evidence.occurrences.front().finalized_units == 600000,
            "Hold returns the retained finalized occurrence and its authority");
}
void capture_port(const SqliteWorkSession &s, std::uint64_t, bool) {
    const auto value = SqliteReferenceCaptureStore(s).find(capture.key);
    require(value && value->key.source == capture.key.source &&
                value->key.installation_ref == "I" && value->receipt_id.value == 7 &&
                value->contribution_id.value == 0 && value->configuration_ref == "C" &&
                value->arrival_context_ref == "X" && value->event_ref == "V" &&
                value->plan.plan_ref == "P" && value->plan.revision == 1 &&
                value->execution_context_ref == "Y",
            "Reference capture returns the complete authoritative initial legacy binding");
}
struct PortCase {
    const char *name;
    Port read;
    void (*refuse)(SqliteWriter &, Port, std::uint64_t, bool);
};
template <class Failure, class Reason>
void refuse_exact(SqliteWriter &writer, Port read, std::uint64_t rev, bool chain) {
    refused_work<Failure>(writer, Reason::invalid_stored_data,
                          [&](const auto &s) { read(s, rev, chain); });
}
const PortCase owning_ports[] = {
    {"plan", plan_port, refuse_exact<SqlitePlanStorageFailure, SqlitePlanStorageReason>},
    {"bundle", bundle_port, refuse_exact<SqliteBundleStorageFailure, SqliteBundleStorageReason>},
    {"hold", hold_port, refuse_exact<SqliteHoldStorageFailure, SqliteHoldStorageReason>},
    {"reference capture", capture_port, refuse_exact<ReferenceCaptureStorageFailure, ReferenceCaptureStorageReason>},
};

// Commits one healthy read; a refusal by the owning port names its numeric reason.
template <class Body> void exact_work(SqliteWriter &writer, Body body) {
    try {
        committed_work(writer, body);
    } catch (const SqliteBundleStorageFailure &e) {
        require(false, QString("Exact data refused with bundle reason %1").arg(int(e.reason())));
    } catch (const SqliteHoldStorageFailure &e) {
        require(false, QString("Exact data refused with hold reason %1").arg(int(e.reason())));
    }
}

// RATES-009, SC §6. install_exact links the independently frozen RSV1-02. `read` returns the
// valuation of one exact revision from an owning port.
template <class Read> void check_exact_value(SqliteWriter &writer, Read read) {
    exact_work(writer, [&](auto s) {
        const core::PlanValuation v = read(s);
        require(v.state == core::PlanValuationState::resolved && !v.historical && v.exact,
                "Only the exact alternative is present");
        const auto &d = v.exact->data();
        const auto *basis = std::get_if<core::SnapshotValuationBasis>(&d.basis);
        require(d.resolution_ref == "R" && d.original_money == core::ReceiptMoney{"10", "EUR"} &&
                    d.comparison_currency == "USD" && d.effective_numerator == "6" &&
                    d.effective_denominator == "5" && basis,
                "Exact EUR to USD valuation and resolution");
        const auto &snapshot = basis->snapshot.data();
        require(snapshot.snapshot_ref == std::string("S\0\xff", 3) &&
                    snapshot.parent_snapshot_ref == "P" && snapshot.constructed_at_utc_ms == -1 &&
                    snapshot.sources.size() == 1 && snapshot.overrides.size() == 1 &&
                    snapshot.constraints.size() == 2 && snapshot.components.size() == 1,
                "Hydrated RSV1-02 snapshot");
        const auto &source = snapshot.sources.front().data();
        const auto &c = source.context;
        require(c.observation_ref == "o" && c.provider_ref == std::string("p\0\x80", 3) &&
                    c.configuration_ref == "c" && c.request_ref == "r" &&
                    c.source_evidence_ref == "e" && c.provider_snapshot_ref == "v" &&
                    c.fetched_at_utc_ms == 0 &&
                    c.source_rate_time.original_text == std::string("t\0", 2) &&
                    !c.source_rate_time.utc_ms && c.publication_time.original_text == "" &&
                    c.publication_time.utc_ms == -2,
                "Independent time evidence and provenance");
        const auto &q = source.quotes;
        require(q.size() == 2 && q[0].from_currency == "EUR" && q[0].to_currency == "USD" &&
                    q[0].rate.original() == "9.99" && q[0].rate.value() == core::Exact(999) / 100 &&
                    q[1].from_currency == "EUR" && q[1].to_currency == "GBP" &&
                    q[1].rate.original() == "9.0e-1" && q[1].rate.value() == core::Exact(9) / 10,
                "Fetched quotes retain their order and spellings");
        const auto &m = snapshot.overrides.front();
        require(m.override_ref == "m" && m.kind == core::RateOverrideKind::pinned &&
                    m.from_currency == "EUR" && m.to_currency == "USD" &&
                    m.rate.original() == "1.2000" && m.rate.value() == core::Exact(6) / 5 &&
                    m.decision_ref == "d" && m.actor_ref == "a" &&
                    m.reason == std::string("R\0\xff", 3) && m.recorded_at_utc_ms == -3,
                "Pinned rate and its audit fields");
        const auto &f = std::get<core::FetchedRateConstraint>(snapshot.constraints[0]);
        const auto &a = std::get<core::ManualRateConstraint>(snapshot.constraints[1]);
        const auto &w = snapshot.components.front().members;
        require(f.observation_ref == "o" && f.quote_ordinal == 2 && a.override_ref == "m" &&
                    w.size() == 3 && w[0].currency == "EUR" && w[0].weight == 1 &&
                    w[1].currency == "GBP" && w[1].weight == core::Exact(9) / 10 &&
                    w[2].currency == "USD" && w[2].weight == core::Exact(6) / 5,
                "Ordered constraints and exact component weights");
    });
}
[[maybe_unused]] void check_exact_history(SqliteWriter &writer) {
    check_exact_value(writer, [](auto s) {
        const auto plan = SqliteApplicationPlanStore(s).find("P");
        require(plan && plan->plan_ref == "P" && plan->revisions.size() == 3 &&
                    plan->revisions[1].revision == 2,
                "Complete mixed history includes revision two");
        return plan->revisions[1].captured.valuation;
    });
}

// #1564: the literal W1 state of attempt_w1, or its successor with another token and Main.
[[maybe_unused]] void check_state(const ApplicationStateSnapshot &v, const std::string &token = "A",
                                  std::int64_t main = 10000) {
    require(v.token == token && v.envelope.format_ref == "E" && v.envelope.document == "active" &&
                v.configuration_ref == "W" && v.timer.lifecycle == core::TimerLifecycle::Active &&
                v.timer.phase == core::CountdownPhase::Main && v.timer.main_remaining_ms == main &&
                v.timer.grace_remaining_ms == 0 && !v.timer.awaiting_confirmation &&
                v.time_debt_ms == 0 && v.balances.empty(),
            "Every field of the application state");
}
// R3B: exact P3 on 011. The literals are frozen capture A, seed_owning_ports and install_exact.
[[maybe_unused]] void check_exact_inputs(SqliteWriter &writer) {
    check_exact_value(writer, [](auto s) {
        const auto value = SqliteApplicationBundleStore(s).read_inputs(
            {"P", 3}, ApplicationSubjectKind::contribution);
        require(value.disposition == SqliteBundleInputDisposition::ready && value.inputs,
                "Exact current revision is ready");
        const auto &i = *value.inputs;
        const core::ReceiptIdentity identity{{"synthetic.reference.v1", "A"}, "N", "E"};
        const core::ReceiptFacts facts{"synthetic.reference.support.v1", 1, {}, {}, {},
                                       core::ReceiptMoney{"10", "EUR"}, {}, {}};
        const core::ReceiptArrival arrival{0, "Q", "C", "X"};
        core::ContributionState state{core::PaymentEvidence::not_applicable, {}};
        state.conditions.valuation.monetary = false;
        state.conditions.review = core::ContributionReview::not_required;
        state.conditions.evidence_admission.policy_ref = "C";
        state.conditions.settlement = core::SettlementGate::clear;
        core::CapturedPlanRevision plan{};
        plan.revision = 3;
        plan.parent_revision = 2;
        plan.captured = {{"V", {}, "V", {7}, identity, facts, arrival, core::ContributionId{0}},
                         state,
                         i.selected_plan.captured.valuation, // Checked by check_exact_value.
                         {{"a", "b", "R", "T", core::RequestedUnit::milliseconds, false,
                           core::Exact(600000), 600000, "reference.integer-ms.v1",
                           "reference.original-time.v1"}}};
        plan.captured.contribution_state.conditions.valuation = {
            true, core::ReceiptMoney{"10", "EUR"}, "R", false};
        plan.rules = {{"R", "r", true, "reference.single-rule.match.v1"}};
        plan.override_decision = {core::OverrideAuthority::authorized, "actor", "revision reason",
                                  "decision"};
        require(i.subject_kind == ApplicationSubjectKind::contribution && i.plan.plan_ref == "P" &&
                    i.plan.revision == 3 && i.actual_plan_head == 3 && i.selected_plan == plan,
                "Every field of exact P3 with its provenance, rule and request");
        check_state(i.current_state);
        require(i.current_contribution &&
                    i.current_contribution->contribution ==
                        ContributionRecord{{0}, {}, {7}, facts, arrival, state} &&
                    i.current_contribution->support_anchor ==
                        ContributionEvidenceRecord{{{{7}, identity, facts, arrival},
                                                    ContributionObservationKind::support,
                                                    core::PaymentEvidence::not_applicable,
                                                    {},
                                                    state.conditions},
                                                   core::ContributionId{0}},
                "Unchanged current contribution and support anchor");
        return i.selected_plan.captured.valuation;
    });
}
// The detection part that seed_owning_ports writes the same way for hold-1, hold-2 and hold-3.
[[maybe_unused]] void check_detection(const ApplicationHoldCause &c,
                                      const ApplicationHoldDetectionData &d,
                                      const ApplicationHoldVersion &v, std::uint64_t n) {
    const auto name = "hold-" + std::to_string(n);
    const auto envelope = [](const ApplicationEnvelope &e, const char *format) {
        return e.format_ref == format && !e.document.isNull() && e.document.isEmpty();
    };
    const auto observation = [&](const ApplicationHoldObservation &o) {
        return o.persisted_state_token == "A" && envelope(o.annotation, "o") &&
               !o.policy_revision_ref && !o.permission_revision_ref && !o.actor_ref &&
               !o.decision_ref && !o.observed_utc_ms && !o.elapsed_ms;
    };
    const auto *subject = std::get_if<core::ContributionId>(&c.source.subject.id);
    require(c.hold_ref == name && subject && subject->value == 0 &&
                c.source.receipt_id.value == 7 && c.source.event_ref == "V" &&
                !c.source.parent_event_ref && c.source.root_event_ref == "V" &&
                c.source.configuration_ref == "C" && c.source.arrival_context_ref == "X" &&
                c.command.operation.operation_scope == "s" &&
                c.command.operation.operation_ref == name && envelope(c.command.intent, "i") &&
                observation(c.first_observation) &&
                c.kind == ApplicationHoldCauseKind::unresolved_policy && !c.failure && !c.timer &&
                c.missing_policy_reason == "p" && !c.supersedes_hold_ref,
            "Hold source, command, first observation and unresolved policy");
    const auto &e = c.plan_evidence;
    require(e.kind == ApplicationHoldPlanKind::captured_revision && e.plan &&
                e.plan->plan_ref == "P" && e.plan->revision == n &&
                e.extent == ApplicationHoldExtent::captured_complete && !e.stopped_for &&
                !e.failed_capture && e.occurrences.size() == 1,
            "Complete captured plan evidence");
    const auto &o = e.occurrences.front();
    require(o.ordinal == 1 && o.action_ref == "a" && o.action_version_ref == "b" &&
                o.rule_ref == "R" && o.target_ref == "T" &&
                o.unit == core::RequestedUnit::milliseconds &&
                o.attempted_units == core::Exact(600000) && o.finalized_units == 600000 &&
                o.explanation == "reference.integer-ms.v1",
            "Complete occurrence of the captured revision");
    require(d.mutation_ref == name && !d.expected_version_ref && d.proposed_version_ref == "v1" &&
                observation(d.observation) && envelope(d.audit, "a"),
            "First detection");
    require(v.locator.hold_ref == name && v.locator.version_ref == "v1" && v.position == 1 &&
                !v.parent_version_ref && v.state == ApplicationHoldState::active &&
                v.producer_mutation_ref == name && !v.replacement,
            "Active version v1");
}
[[maybe_unused]] void check_hold(const ApplicationHoldView &v, std::uint64_t n) {
    check_detection(v.cause, v.first_detection, v.first_version, n);
    check_detection(v.cause, v.first_detection, v.current_version, n);
    require(!v.current_event, "The first version is current");
}
// R3H: the hold on exact P2 of 010.
[[maybe_unused]] void check_exact_hold(SqliteWriter &writer) {
    exact_work(writer, [](auto s) {
        const auto value = SqliteApplicationHoldStore(s).find("hold-2");
        require(value.has_value(), "Hold on an exact revision is found");
        check_hold(*value, 2);
    });
}

// V872T-1: the full find of plan P (three legacy revisions) at an exact result-byte budget,
// so the {23, 24, 25} gate at sqlite_application_plans.cpp:446 is observable (25: the RULES-007
// head, K19). With the gate each
// revision row also returns valuation_format, typeof and length: 8 + (8 + 7) + 8 = 31 bytes,
// 93 for three. The author's replay of the shipped full-find queries over this store with
// the shipped per-value charge (PR body) gives 7,444 bytes; without the gate 7,351.
constexpr qsizetype full_find_bytes = 7444;

void full_find_at(const DisposableFile &file, const char *head) {
    for (const auto budget : {full_find_bytes, full_find_bytes - 1}) {
        auto limits = setup_profile;
        limits.result_value_bytes = budget;
        SqliteWriter writer;
        require(writer.open(file.path(), limits) == StorageError::none, "Open with the budget");
        std::optional<qsizetype> revisions;
        std::optional<SqlitePlanStorageReason> refused;
        (void)writer.run_idle_owner_work([&](auto context) {
            const auto session = context.begin();
            try {
                const auto plan = SqliteApplicationPlanStore(session).find("P");
                revisions = plan ? plan->revisions.size() : 0;
            } catch (const SqlitePlanStorageFailure &failure) {
                refused = failure.reason();
            }
            return QVariant(1);
        });
        shutdown_writer(writer);
        require(budget == full_find_bytes
                    ? revisions == 3 && !refused
                    : !revisions && refused == SqlitePlanStorageReason::result_limit,
                QString("Full find at %1 bytes on the %2 store: %3")
                    .arg(budget)
                    .arg(head)
                    .arg(budget == full_find_bytes ? "all three revisions" : "result_limit"));
    }
}
} // namespace
