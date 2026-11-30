// SPDX-License-Identifier: GPL-3.0-or-later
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

void commit_and_stop_v23(Fixture &f) {
    commit_v23(f);
    shutdown_writer(f.writer);
    authenticate_stopped_v23(f.file);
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
void seed_owning_ports(Fixture &f) {
    require(attempt_w1(f.writer) == decltype(attempt_w1(f.writer)){SqliteBundleInitialDisposition::inserted},
            "Ordinary W1 installs the v22 application state");
    committed_work(f.writer, [](const auto &session) {
        seed_capture_rows(session);
        require(SqliteReferenceCaptureStore(session).retain_initial(capture) ==
                    ReferenceCaptureRetainDisposition::inserted,
                "Normal v22 reference capture admitted");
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
                        "Normal v22 legacy revision appended");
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

class ReviewGrant final : public ContributionReviewFacts {
  public:
    AccessDecision check(const ApplicationReferenceReadView &, const ReviewAuthorityQuery &q) override {
        checks.push_back(q.use);
        return ApplicationAccessAllowed{"permission"};
    }
    std::optional<ReviewPolicyFacts> policy(const ApplicationReferenceReadView &,
                                           const ReviewSelector &) override {
        ++policy_calls;
        return std::nullopt;
    }
    std::vector<ReviewAuthorityUse> checks;
    int policy_calls = 0;
};

ContributionReview::PreviewResult review_preview(SqliteWriter &writer, ReviewGrant &grant) {
    ContributionReview review(writer, grant);
    const auto result = std::make_shared<std::optional<ContributionReview::PreviewResult>>();
    ReviewEntryIntent entry;
    entry.selector = {{0}, {7}};
    review.preview({{ApplicationPrincipalKind::account, "I", "reviewer"}, {entry}}, "proof",
                   [result](auto outcome) { *result = std::move(outcome); });
    require(QTest::qWaitFor([result] { return result->has_value(); }, 10000),
            "Review preview delivers a completion");
    return std::move(result->value());
}

// STORAGE-036 §4a revised baseline (867.3 = A, contract r4). Authentic v23 takes
// each reader's v21 branch over the same seed. Typed refusals of forged, unknown
// and drifted heads live in the storage_036 suite. These replace the frozen
// 609.14 reader refusals (867.14).
//
// T2 derivation (R867-10). scope() asks {session, batch_key}. project() then
// reads one row: execute_row and disclose_row are allowed. The seed anchors
// contribution 0 to receipt 7, and plan P has a head, so policy() runs once and
// returns nullopt. Without a policy plan_row cannot apply: it returns at the
// blockers or the closures of the seed's active holds, or calculate() refuses.
// The final execute_row/disclose_row checks then disclose the row.
void review_routed(SqliteWriter &writer) {
    using U = ReviewAuthorityUse;
    ReviewGrant grant;
    const auto result = review_preview(writer, grant);
    const auto *rows = std::get_if<std::vector<ReviewPreviewRow>>(&result);
    const auto *facts = rows && rows->size() == 1 ? &rows->front().facts : nullptr;
    require(facts && rows->front().ordinal == 1 && *facts &&
                (*facts)->selector == ReviewSelector{{0}, {7}} && !(*facts)->basis.isEmpty() &&
                !(*facts)->may_apply && (*facts)->prospective_effects.empty() &&
                (*facts)->occurrences.empty() && !(*facts)->reached_deficit &&
                grant.checks == std::vector{U::session, U::batch_key, U::execute_row,
                                            U::disclose_row, U::execute_row, U::disclose_row} &&
                grant.policy_calls == 1,
            "T2: routed Review discloses the v21 row and calls policy() once");
}

void reader_refusals(auto run) {
    const auto read = [&](const char *name, auto body) {
        run(name, [body](auto &w) { committed_work(w, body); });
    };
    read("terminal partition", [](const auto &s) { // T1: interruption class
        require(terminal_partition::selected(s) &&
                    terminal_partition::catalog(s) == terminal_partition::Catalog::interruption,
                "T1: v23 selects the interruption partition");
    });
    run("Contribution Review", review_routed); // T2
    read("milestone", [](const auto &s) {      // T3: the seed has no groups
        require(SqliteMilestoneGroupStore(s).pending().empty(), "T3: no pending groups");
    });
    read("refund", [](const auto &s) { // T4: the seed has no refunds
        require(!SqliteFinancialRefundStore(s).lookup({"scope", "refund"}), "T4: absent refund");
    });
    read("modifier", [](const auto &s) { // T5: the seed has no modifiers
        require(!SqliteModifierActivationStore(s).current_definition("modifier"),
                "T5: absent modifier definition");
    });
    read("rates", [](const auto &s) { // T6: the v17 step seeds the empty root E
        const auto head = SqliteRateOverrideUnit(s).head();
        const auto *root = std::get_if<core::EffectiveRateSnapshot>(&head);
        require(root && root->data().snapshot_ref == "E" && !root->data().parent_snapshot_ref &&
                    root->data().overrides.empty(),
                "T6: rate head is the migration's root revision E");
    });
}

void owning_port_controls(Fixture &f) {
    seed_owning_ports(f);
    commit_v23(f);
    shutdown_writer(f.writer);
    expect_v23_inspection(f.file, MigrationReason::none);
    bool passed = true;
    const auto run = [&](const char *name, const char *stage, auto body, const DisposableFile *copy = nullptr) {
        try {
            const auto &file = copy ? *copy : f.file;
            const FileState before{main_digest(file.path()), wal_bytes(file.path())};
            SqliteWriter writer;
            require(writer.open(file.path(), setup_profile) == StorageError::none, "Normal v23 reopen");
            std::exception_ptr failure;
            try {
                body(writer);
            } catch (...) {
                failure = std::current_exception();
            }
            shutdown_writer(writer);
            require(FileState{main_digest(file.path()), wal_bytes(file.path())} == before &&
                        !QFileInfo::exists(file.path() + "-journal"), "Main and WAL bytes are unchanged and no rollback journal remains");
            if (failure)
                std::rethrow_exception(failure);
            qInfo().noquote() << name << stage << "passed";
        } catch (const std::exception &failure) {
            qCritical().noquote() << name << stage << failure.what();
            passed = false;
        }
    };
    for (const auto &p : owning_ports)
        run(p.name, "legacy", [&](auto &w) { committed_work(w, [&](auto s) { p.read(s, 3, false); }); });
    reader_refusals([&](auto name, auto body) { run(name, "reader refusal", body); });
    DisposableFile reference_exact;
    f.file.copy_to(reference_exact);
    install_exact(reference_exact, 1, true);
    install_exact(f.file, 2, true);
    verify_exact(f.file, "010");
    run("hold", "legacy before exact", [](auto &w) { committed_work(w, [](auto s) { hold_port(s, 1, false); }); });
    for (const auto &p : std::span(owning_ports).first<3>())
        run(p.name, "mixed", [&](auto &w) { committed_work(w, [&](auto s) { p.read(s, 3, false); }); });
    run("plan", "exact-dependent complete history", [&](auto &w) { owning_ports[0].refuse(w, plan_port, 2, true); });
    run("hold", "exact-dependent captured revision", [&](auto &w) { owning_ports[2].refuse(w, hold_port, 2, false); });
    install_exact(f.file, 3, false);
    verify_exact(f.file, "011");
    run("bundle", "exact-dependent current revision", [&](auto &w) { owning_ports[1].refuse(w, bundle_port, 3, false); });
    verify_exact(reference_exact, "100");
    run("plan", "legacy with exact anchor", [](auto &w) { committed_work(w, [](auto s) { plan_port(s, 2, false); }); }, &reference_exact);
    run("reference capture", "exact-dependent initial revision", [&](auto &w) { owning_ports[3].refuse(w, capture_port, 1, false); }, &reference_exact);
    require(passed, "All v23 owning-port and reader controls");
}

#ifdef SUBATHON_RATES_015_V24
// RATES-015 (#872) tests stage, contract rate-sync-publication-v1.md r2: controls (1)-(3) and
// the upgrade controls R1-R6 and R14 on the seeded store, advanced from v23 to v24 through
// SuccessorAdvanceAccess and reopened by a normal writer. R7-R13 are storage_036's S24
// cells. Where the flow allows, each row runs its checks shared with v23 first, so until the
// entry lands the row fails at its first v24-specific check (intended red).
namespace v24 = rates_015;
namespace s35 = storage_035_fixture;
using RecognitionCharge = std::array<qsizetype, 5>;

// Closes a writer that the committed advance left open (a verify-only advance at v23).
void release(SqliteWriter &writer) {
    if (writer.enqueue_work({}, {}) != StorageError::not_open)
        shutdown_writer(writer);
}

// Commits f's v23 rebuild, then runs the successor advance on f's writer.
MigrationResult to_v24(Fixture &f) {
    commit_v23(f);
    return s35::advance(f.writer);
}

void require_v24(const DisposableFile &file, const MigrationResult &advanced) {
    expect_current(advanced, 24, 1);
    expect_rows(read_stopped(file, select_history, 25), v24::history24(),
                "History gains exactly (24, rate-sync-publications-v1, digest)");
}

// Every table's rows by name, and the schema as (type, name, tbl_name, sql).
std::map<QString, SqlRows> dump(const DisposableFile &file) {
    std::map<QString, SqlRows> out{
        {"sqlite_schema",
         read_stopped(file, "SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name",
                      512)}};
    // I872T-9: each row becomes one exact key, a NULL marker or its type, then its bytes, per
    // cell; NULL versus '' and integer versus real differ. Keys sorted: a stable order.
    const auto key = [](const SqlRow &row) {
        QByteArray bytes;
        for (const auto &cell : row)
            bytes += QByteArray(cell.isNull() ? "NULL" : cell.typeName()) + ':' +
                     cell.toByteArray().toHex() + ';';
        return bytes;
    };
    for (const auto &row :
         read_stopped(file, "SELECT name FROM sqlite_schema WHERE type='table'", 512)) {
        SqlRows keys;
        for (const auto &cells :
             read_stopped(file, "SELECT * FROM \"" + row[0].toString() + "\"", 4096))
            keys.append(SqlRow{key(cells)});
        std::ranges::sort(keys, {}, [](const SqlRow &k) { return k[0].toByteArray(); });
        out[row[0].toString()] = keys;
    }
    return out;
}

void insert_history(const DisposableFile &file, qint64 version, const QString &id,
                    const QByteArray &digest) {
    const auto name = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto db = QSqlDatabase::addDatabase("QSQLITE", name);
    const auto remove = qScopeGuard([&] {
        db = {};
        QSqlDatabase::removeDatabase(name);
    });
    db.setDatabaseName(file.path());
    QSqlQuery query(db);
    require(db.open() && query.prepare("INSERT INTO subathon_migration_history VALUES(?,?,?)"),
            "Prepare one detached history row");
    query.addBindValue(version);
    query.addBindValue(id);
    query.addBindValue(digest);
    require(query.exec() && query.numRowsAffected() == 1, "Write one detached history row");
}

// I872T-2, populated-upgrade oracle row 1: the reviewed RATES-013 temporary example
// (rate_override_removal/oracle.hpp) through the shipped owner at v22. Introduction O makes
// S and introduction Q makes T. I872T-7: O2 then names O as its replacement on O's pair
// (as rate_override_removal/tests.cpp:331-333) and makes R, and the removal of O2 makes U.
void seed_rates(SqliteWriter &writer) {
    namespace rm = removal_test;
    const auto example = rm::example(rm::Start::temporary);
    const auto trust = rate_fixture::literal_rate_trust();
    auto replacement = example.introductions.front();
    replacement.operation = "L2";
    replacement.base = "T";
    replacement.successor = "R";
    replacement.override_input.override_ref = "O2";
    replacement.override_input.decision_ref = "J2";
    replacement.override_input.original_decimal = "1.50";
    replacement.replacement = "O";
    auto edits = example.introductions;
    edits.push_back(replacement);
    for (const auto &input : edits)
        committed_work(writer, [&](const auto &s) {
            const SqliteRateOverrideUnit unit(s);
            rate_fixture::Authority source(rm::permitted());
            const auto preview = unit.preview(source, trust, input, example.basis);
            const auto *p = std::get_if<RateEditPreview>(&preview);
            require(p && std::holds_alternative<RateReceiptSelection>(
                             unit.save(source, trust, p->edit, *p, p->basis,
                                       [] { return std::optional<std::int64_t>{0}; })),
                    "The rate owner saves each introduction and the replacement");
        });
    auto expected = example.expected_preview();
    expected.edit.base = "R";
    expected.edit.removed_override_ref = "O2";
    committed_work(writer, [&](const auto &s) {
        const SqliteRateOverrideUnit unit(s);
        rate_fixture::Authority source(rm::permitted()), saver(rm::permitted());
        const auto preview = unit.preview_removal(source, trust, expected.edit, expected.basis);
        const auto *p = std::get_if<RateRemovalPreview>(&preview);
        require(p && std::holds_alternative<RateRemovalReceiptSelection>(
                         unit.save_removal(saver, trust, p->edit, *p, p->basis,
                                           [] { return std::optional<std::int64_t>{}; })),
                "The rate owner saves the removal");
        const auto head = unit.head();
        const auto *u = std::get_if<core::EffectiveRateSnapshot>(&head);
        require(u && u->data().snapshot_ref == "U" && u->data().parent_snapshot_ref == "R" &&
                    u->data().overrides.size() == 1,
                "The head is U after R, with only Q left");
    });
}

// Control (1) and R3: W1 clock rows, the rate rows above, legacy plans 1 and 3, exact plan 2,
// holds and a reference capture advance; every earlier row stays byte-equal, the step adds
// one empty table and its two autoindexes, and the owning ports read as at v23.
void populated_advance(Fixture &f) {
    require(v24::statement.size() == 812 &&
                QCryptographicHash::hash(QByteArray(v24::statement.data(), 812) + ";\n",
                                         QCryptographicHash::Sha256)
                        .toHex() ==
                    "3b80b74c3bc798d0450bdfb0fc7210e41fb85e34882493f334e689d0e393a121",
            "The DDL literal is the contract block");
    seed_owning_ports(f);
    seed_rates(f.writer);
    commit_v23(f);
    shutdown_writer(f.writer);
    install_exact(f.file, 2, true);
    verify_exact(f.file, "010");
    auto before = dump(f.file);
    SqliteWriter owner;
    f.open(owner);
    const auto advanced = s35::advance(owner);
    release(owner);
    auto after = dump(f.file);
    const auto table = v24::qtext(v24::table);
    const auto relation = after.find(table);
    const bool empty = relation != after.end() && relation->second.isEmpty();
    SqlRows schema;
    qsizetype added = 0;
    for (const auto &row : after.at("sqlite_schema")) {
        if (row[2].toString() != table) {
            schema.append(row);
            continue;
        }
        ++added;
        require(row[0].toString() == "table" ? row[3].toString() == v24::qtext(v24::statement)
                                             : row[3].isNull(),
                "The table keeps the step's SQL; its autoindexes have NULL SQL");
    }
    expect_rows(schema, before.at("sqlite_schema"), "Every earlier schema object is unchanged");
    for (auto *rows : {&before, &after})
        for (const auto &name :
             {QString("sqlite_schema"), QString("subathon_migration_history"), table})
            rows->erase(name);
    require(after == before, "Every earlier row is byte-equal: clock, rate, plan, hold, capture");
    // R3 on a normal writer: the reads owning_port_controls makes at v23 on the same "010" rows.
    SqliteWriter reader;
    f.open(reader);
    committed_work(reader, [](auto s) { hold_port(s, 1, false); });
    for (const auto &p : std::span(owning_ports).first<3>())
        committed_work(reader, [&](auto s) { p.read(s, 3, false); });
    owning_ports[0].refuse(reader, plan_port, 2, true);
    owning_ports[2].refuse(reader, hold_port, 2, false);
    shutdown_writer(reader);
    require(empty && added == 3, "The step adds one empty table and its two autoindexes");
    require_v24(f.file, advanced);
}

// Populated-upgrade oracle row 2 on the production entry (I872T-8; #943 E18 is the mechanism
// row on the fixture list): the v24 advance, cancelled at before_commit after its DDL, rolls
// back. The prior catalog and every existing row remain and the publication relation and both
// autoindexes are absent. A clean retry creates the three objects once.
void precommit_retry(Fixture &f) {
    seed_owning_ports(f);
    seed_rates(f.writer);
    commit_v23(f);
    shutdown_writer(f.writer);
    const auto before = dump(f.file);
    SqliteWriter owner;
    f.open(owner);
    bool reached = false;
    const auto cancelled =
        s35::advance(owner, {}, {[&reached](const MigrationProgress &p) {
                         return reached = p.checkpoint == MigrationCheckpoint::before_commit;
                     }});
    expect_migration_rollback(cancelled, MigrationReason::cancelled);
    require(reached && s35::head(owner) == 23, "Cancelled at before_commit; writer open at v23");
    shutdown_writer(owner);
    require(dump(f.file) == before,
            "The prior catalog and every row remain; the relation and its indexes are absent");
    SqliteWriter retry;
    f.open(retry);
    const auto retried = s35::advance(retry);
    release(retry);
    const auto after = dump(f.file);
    const auto table = v24::qtext(v24::table);
    SqlRows schema;
    for (const auto &row : after.at("sqlite_schema"))
        if (row[2].toString() != table)
            schema.append(row);
    require(after.at("sqlite_schema").size() == schema.size() + 3 && after.contains(table) &&
                after.at(table).isEmpty(),
            "The retry creates the empty table and its two autoindexes exactly once");
    expect_rows(schema, before.at("sqlite_schema"), "Every earlier schema object is unchanged");
    require_v24(f.file, retried);
}

// Control (2), R2 and R3's gate: after the completion returns, the same SqliteWriter reopens
// the store through the normal open path, verifies head 24, reads plans through the {23, 24}
// gate and refuses W1 staging without writing.
void same_writer_reopen(Fixture &f) {
    seed_owning_ports(f);
    const auto advanced = to_v24(f);
    require(f.writer.open(f.file.path(), setup_profile) == StorageError::none,
            "The writer that ran the advance reopens the store");
    require(s35::head(f.writer) == 24, "The reopened writer verifies head 24");
    committed_work(f.writer, [](auto s) { plan_port(s, 3, false); });
    const auto before = f.file_state();
    const auto staged = attempt_w1(f.writer);
    f.require_unchanged(before);
    shutdown_writer(f.writer);
    require(std::get_if<WorkError>(&staged) &&
                std::get<WorkError>(staged) == WorkError::invalid_statement,
            "R2: clock initial staging returns invalid_statement at v24");
    require_v24(f.file, advanced);
}

// R1: a normal open recognizes head 24 as governing, admits a batch and charges the
// contract's v24 recognition {10, 1,009, 328, 3,747, 352,983} (v23's E27 charge plus three
// schema rows and one history row, derived in the PR body).
void recognition(Fixture &f) {
    const auto advanced = to_v24(f);
    release(f.writer);
    SqliteWriter owner;
    f.open(owner);
    const auto head = s35::head(owner);
    (void)owner_pragmas(owner, {{"PRAGMA foreign_keys", {}}});
    const auto charge = s35::Fixture::recognition_charge(owner);
    shutdown_writer(owner);
    require(head == 24, "R1: head 24, governing");
    require(charge == RecognitionCharge{10, 1009, 328, 3747, 352'983},
            "R1: the v24 recognition charge");
    require_v24(f.file, advanced);
}

// R1: the v24 ID with a wrong digest is a forged known head (catalog_mismatch, 02.2).
void forged_head(Fixture &f) {
    commit_and_stop_v23(f);
    auto digest = QByteArray::fromHex(QByteArray(v24::digest.data(), 64));
    digest[0] = char(static_cast<unsigned char>(digest.at(0)) ^ 1);
    insert_history(f.file, 24, v24::qtext(v24::id), digest);
    refuse_v23_reopen(f.file, MigrationReason::catalog_mismatch);
}

// R4, R14 and control (3) on the upgraded store; none of them mutates it.
void runner_entries(Fixture &f) {
    const auto advanced = to_v24(f);
    release(f.writer);
    const auto before = f.file.seal();
    SqliteWriter owner;
    f.open(owner);
    auto v1_v23 = compiled_successor();
    v1_v23.steps.append(s35::to_step(sqlite_v23_step_data()));
    v1_v23.supported_starting_versions.append(23);
    auto v1_v24 = v1_v23;
    auto step = s35::to_step(sqlite_v23_step_data());
    step = {24, v24::qtext(v24::id), {v24::qtext(v24::statement)}, step.expected_schema};
    const auto name = v24::qtext(v24::table);
    step.expected_schema.append({"table", name, name, v24::qtext(v24::statement)});
    for (const auto *suffix : {"_1", "_2"})
        step.expected_schema.append({"index", "sqlite_autoindex_" + name + suffix, name, {}});
    v1_v24.steps.append(step);
    v1_v24.supported_starting_versions.append(24);
    for (const auto &manifest : {v1_v23, v1_v24})
        for (const auto mode : {MigrationMode::inspect, MigrationMode::advance})
            expect_admission(
                SqliteMigrationRunner::enqueue(owner, request(mode, manifest), [](auto) {}),
                invalid);
    const auto inspected = migrate(owner, request(MigrationMode::inspect, compiled_successor()));
    const auto advanced_v22 = migrate(owner, request(MigrationMode::advance, compiled_successor()));
    const auto host = reference_authority_repository_manifest();
    const auto at_host = migrate(owner, {MigrationMode::inspect, host, {}, {}});
    const auto calls = std::make_shared<int>(0);
    const auto gate = enqueue_successor_advance(owner, {}, [calls](auto) { ++*calls; });
    QCoreApplication::processEvents();
    shutdown_writer(owner);
    require(inspected.reason == MigrationReason::unsupported_version &&
                advanced_v22.reason == MigrationReason::unsupported_version,
            "R4: canonical v22 inspect and advance complete with unsupported_version");
    require(at_host.reason == MigrationReason::unsupported_version &&
                !(at_host.report && at_host.report->state == CatalogState::current),
            "R14: the API host's v10 inspection is not current (operation_refused/unavailable)");
    expect_admission(gate, {StorageError::invalid_options, MigrationReason::resource_limit});
    require(*calls == 0 && f.file.seal() == before, "No completion; the store is unchanged");
    require_v24(f.file, advanced);
}

// R5 and R6 on the stopped upgraded store: clock pre-open, guarded clock advance and the
// private v22/v23 inspections all refuse unsupported_version without mutation; production
// inspect_v23_pre_open keeps resource_limit.
void clock_and_private(Fixture &f) {
    const auto advanced = to_v24(f);
    release(f.writer);
    const auto before = f.file.seal();
    const auto probe = probe_stopped(f.file, setup_profile);
    SqliteWriter owner;
    f.open(owner);
    const auto guarded = advance(owner, request(MigrationMode::advance, compiled_successor()),
                                 {clock_predecessor_version, ClockPredecessor::ready, "A", "K"});
    shutdown_writer(owner);
    const auto v22 = inspect_v22_pre_open(f.file.path(), setup_profile);
    const auto production = inspect_v23_pre_open(f.file.path(), StorageLimits{});
    require(probe.disposition == ClockPreOpenResult::Disposition::unavailable &&
                probe.reason == MigrationReason::unsupported_version && !probe.witness,
            "R5: the clock pre-open probe refuses unsupported_version");
    require(guarded.migration.reason == MigrationReason::unsupported_version &&
                guarded.refusal == ClockAdvanceRefusal::none,
            "R5: the guarded clock advance refuses before changed_basis");
    require(std::get_if<MigrationReason>(&v22) &&
                std::get<MigrationReason>(v22) == MigrationReason::unsupported_version &&
                std::get_if<MigrationReason>(&production) &&
                std::get<MigrationReason>(production) == MigrationReason::resource_limit &&
                f.file.seal() == before,
            "R6: v22 pre-open unsupported_version, production v23 resource_limit, no mutation");
    expect_v23_inspection(f.file, MigrationReason::unsupported_version);
    require_v24(f.file, advanced);
}

// I872T-1, R3: the owning_port_controls reads whose result depends on the {23, 24} plan gate,
// on the v24 store. "100" (reference_exact): plan revision 2 reads only if the exact revision 1
// anchor is recognized (sqlite_application_plans.cpp:473); the capture's exact initial
// revision refuses. "011": the bundle refuses its exact current revision. The capture's
// legacy read runs before any exact row.
void exact_ports(Fixture &f) {
    seed_owning_ports(f);
    const auto advanced = to_v24(f);
    release(f.writer);
    const auto tags = [](const DisposableFile &file, const char *expected) {
        expect_rows(read_stopped(file,
                                 "SELECT group_concat(valuation_format,'') FROM (SELECT "
                                 "valuation_format FROM subathon_plan_revisions WHERE "
                                 "plan_ref=X'50' ORDER BY revision)",
                                 1),
                    {{QString::fromLatin1(expected)}}, "Exact legacy/exact revision order");
    };
    const auto read = [](const DisposableFile &file, auto body) {
        SqliteWriter writer;
        require(writer.open(file.path(), setup_profile) == StorageError::none, "Normal reopen");
        std::exception_ptr failure;
        try {
            body(writer);
        } catch (...) {
            failure = std::current_exception();
        }
        shutdown_writer(writer);
        if (failure)
            std::rethrow_exception(failure);
    };
    read(f.file, [](auto &w) { committed_work(w, [](auto s) { capture_port(s, 1, false); }); });
    DisposableFile reference_exact;
    f.file.copy_to(reference_exact);
    install_exact(reference_exact, 1, true);
    install_exact(f.file, 2, true);
    install_exact(f.file, 3, false);
    tags(f.file, "011");
    tags(reference_exact, "100");
    read(f.file, [](auto &w) { owning_ports[1].refuse(w, bundle_port, 3, false); });
    read(reference_exact,
         [](auto &w) { committed_work(w, [](auto s) { plan_port(s, 2, false); }); });
    read(reference_exact, [](auto &w) { owning_ports[3].refuse(w, capture_port, 1, false); });
    require_v24(f.file, advanced);
}

// V872T-1: the full find of plan P (three legacy revisions) at an exact result-byte budget,
// so the {23, 24} gate at sqlite_application_plans.cpp:446 is observable. With the gate each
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

void full_find_budget(Fixture &f) {
    seed_owning_ports(f);
    commit_v23(f);
    shutdown_writer(f.writer);
    full_find_at(f.file, "v23");
    SqliteWriter owner;
    f.open(owner);
    const auto advanced = s35::advance(owner);
    release(owner);
    full_find_at(f.file, "v24");
    require_v24(f.file, advanced);
}

void v24_controls(auto run) {
    run("v24 populated advance", populated_advance);
    run("v24 precommit rollback and retry", precommit_retry);
    run("v24 same-writer reopen", same_writer_reopen);
    run("v24 recognition", recognition);
    run("v24 forged head", forged_head);
    run("v24 runner and successor entries", runner_entries);
    run("v24 clock and private inspections", clock_and_private);
    run("v24 exact-dependent ports", exact_ports);
    run("v24 full-find budget", full_find_budget);
}
#endif

void require_frameless_wal(const QString &path) {
    const auto wal = wal_bytes(path);
    require(wal.isEmpty() || wal.size() == 32, "WAL is empty or contains only its header");
}

void cancel_before_begin(Fixture &f, V23StoppedWriterLease lease, Ops02UpdateHold hold,
                         V23RebuildBudget budget = {}) {
    const auto path = f.file.path();
    const auto before = cancelled_main_bytes(path);
    require_frameless_wal(path);
    struct Observation {
        QList<MigrationCheckpoint> checkpoints;
        int completions = 0;
        std::optional<MigrationResult> result;
    };
    auto observed = std::make_shared<Observation>();
    expect_admission(enqueue_v23_rebuild(
                         f.witness, std::move(hold), std::move(lease), budget,
                         [observed](const MigrationProgress &progress) {
                             observed->checkpoints.append(progress.checkpoint);
                             return true;
                         },
                         [observed](auto result) {
                             ++observed->completions;
                             observed->result = std::move(result);
                         }),
                     {});
    require(QTest::qWaitFor([observed] { return observed->result.has_value(); }, 10000),
            "Admitted rebuild delivers cancellation completion");
    QCoreApplication::processEvents();
    const auto &result = *observed->result;
    require(observed->checkpoints == QList{MigrationCheckpoint::before_begin} &&
                observed->completions == 1 && result.reason == MigrationReason::cancelled &&
                result.work.transaction == TransactionOutcome::not_started && !result.report &&
                !result.work.value,
            "One before_begin probe and one cancelled completion without a transaction or value");
    require(cancelled_main_bytes(path) == before, "Cancellation preserves main file contents");
    require_frameless_wal(path);
    require(!QFileInfo::exists(path + "-journal"), "Cancellation leaves no rollback journal");
    {
        auto replacement = f.reserve();
    }
    require_restored_owner(f.writer, f.settings);
}

// After a writer stops, the stopped store is exactly the authentic v22 predecessor.
void require_stopped_v22(const DisposableFile &file) {
    expect_rows(read_stopped(file, select_history, 24), expected_history(22),
                "The durable history is exactly v22");
    require(
        std::holds_alternative<V22PreOpenWitness>(inspect_v22_pre_open(file.path(), setup_profile)),
        "The stopped store authenticates as v22");
}

// r8 B7/B8: cancellation inside BEGIN IMMEDIATE, before a frozen statement,
// history or COMMIT, rolls back, restores the owner and leaves exact v22.
void cancel_in_transaction(Fixture &f, MigrationCheckpoint checkpoint, qsizetype statement = 0) {
    const auto path = f.file.path();
    const auto before = cancelled_main_bytes(path);
    auto seen = std::make_shared<QList<MigrationProgress>>();
    const auto result = collect_migration<MigrationResult>([&](auto done) {
        return enqueue_v23_rebuild(
            f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(), {},
            [seen, checkpoint, statement](const MigrationProgress &progress) {
                seen->append(progress);
                return progress.checkpoint == checkpoint &&
                       (checkpoint != MigrationCheckpoint::before_statement ||
                        progress.statement == statement);
            },
            std::move(done));
    });
    require(!seen->isEmpty() && seen->front().checkpoint == MigrationCheckpoint::before_begin &&
                seen->back().checkpoint == checkpoint && seen->back().version == 23 &&
                (checkpoint != MigrationCheckpoint::before_statement ||
                 seen->back().statement == statement),
            "The last probe is the requested v23 checkpoint");
    require(result.reason == MigrationReason::cancelled &&
                result.work.transaction == TransactionOutcome::rolled_back && !result.report &&
                !result.work.value,
            "Cancellation inside the transaction rolls back without a report or value");
    require(cancelled_main_bytes(path) == before && !QFileInfo::exists(path + "-journal"),
            "Rollback preserves main file contents and leaves no rollback journal");
    require_frameless_wal(path);
    {
        auto replacement = f.reserve();
    }
    require_restored_owner(f.writer, f.settings);
    shutdown_writer(f.writer);
    require_stopped_v22(f.file);
}

// r8 B7/B8: one lost COMMIT or ROLLBACK acknowledgement, armed while idle,
// is uncertain and retires the owner; normal reopen identifies the durable head.
void lost_acknowledgement(Fixture &f, bool commit) {
    using subathon::server::testing::SqliteWriterWorkAccess;
    using subathon::server::testing::WorkControlFault;
    require(SqliteWriterWorkAccess::inject_next_control_ack_loss(
                f.writer, commit ? WorkControlFault::lose_next_commit_ack
                                 : WorkControlFault::lose_next_rollback_ack) == StorageError::none,
            "Arm one acknowledgement loss on the idle writer");
    V23Cancellation cancel;
    if (!commit)
        cancel = [](const MigrationProgress &progress) {
            return progress.checkpoint == MigrationCheckpoint::before_commit;
        };
    const auto result = collect_migration<MigrationResult>([&](auto done) {
        return enqueue_v23_rebuild(f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(), {},
                                   std::move(cancel), std::move(done));
    });
    require(result.reason == MigrationReason::uncertain_outcome &&
                result.work.transaction == TransactionOutcome::outcome_unknown && !result.report &&
                !result.work.value,
            "A lost acknowledgement is uncertain, without a report or value");
    require_retired(f.writer);
    shutdown_writer(f.writer);
    SqliteWriter reopened;
    f.open(reopened);
    require_restored_owner(reopened, f.settings);
    shutdown_writer(reopened);
    if (commit)
        authenticate_stopped_v23(f.file);
    else
        require_stopped_v22(f.file);
}

void zero_budget(Fixture &f, V23RebuildBudget budget) {
    const auto before = f.file_state();
    struct Observation {
        int calls = 0;
        std::optional<MigrationResult> result;
    };
    auto observed = std::make_shared<Observation>();
    expect_admission(enqueue_v23_rebuild(f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(),
                                         budget, {},
                                         [observed](auto result) {
                                             ++observed->calls;
                                             observed->result = std::move(result);
                                         }),
                     {});
    require(QTest::qWaitFor([observed] { return observed->result.has_value(); }, 10000),
            "Explicit zero budget delivers the resource refusal");
    QCoreApplication::processEvents();
    const auto &result = *observed->result;
    require(observed->calls == 1 && result.reason == MigrationReason::resource_limit &&
                result.work.transaction == TransactionOutcome::not_started && !result.report &&
                !result.work.value,
            "Zero budget refuses before a transaction");
    f.require_unchanged(before);
    auto replacement = f.reserve();
}

// Frozen r8 staging is max(2 * 1024, 4, 8 * 128) = 2048 pages.
// The r3 schedule charges five donor and five post-staging extents.
constexpr std::uint64_t donor_pages = 1024;
constexpr std::uint64_t staged_extent = donor_pages + 2048;
constexpr std::uint64_t exact_scan_pages = 5 * donor_pages + 5 * staged_extent;
static_assert(staged_extent == 3072 && exact_scan_pages == 20'480);

void scan_budget(Fixture &f, bool exact_fit) {
    const QStorageInfo volume(QFileInfo(f.file.path()).absolutePath());
    require(volume.isValid() && volume.isReady() && volume.bytesAvailable() > 33'562'624,
            "Filesystem has headroom over the reviewed donor disk charge");
    // Reviewed disk and memory charges are 33,562,624 and 58,720,256 bytes.
    V23RebuildBudget budget{83'886'080, 184'549'376, exact_scan_pages};
    if (exact_fit) {
        commit_v23(f, budget);
        shutdown_writer(f.writer);
        authenticate_stopped_v23(f.file);
        expect_v23_inspection(f.file, MigrationReason::none);
        return;
    }

    budget.scan_pages = 20'479;
    require_restored_owner(f.writer, f.settings);
    const auto before = f.file_state();
    auto checkpoints = std::make_shared<QList<MigrationCheckpoint>>();
    auto completions = std::make_shared<QList<MigrationResult>>();
    expect_admission(enqueue_v23_rebuild(
                         f.witness, FakeOps02UpdateHoldIssuer::issue(), f.reserve(), budget,
                         [checkpoints](const MigrationProgress &progress) {
                             checkpoints->append(progress.checkpoint);
                             return true;
                         },
                         [completions](auto result) { completions->append(std::move(result)); }),
                     {});
    require(QTest::qWaitFor([completions] { return !completions->isEmpty(); }, 10000),
            "One page below the scan allowance completes");
    QCoreApplication::processEvents();
    const auto &result = completions->front();
    require(result.reason == MigrationReason::resource_limit,
            QString("Expected scan resource_limit (%1), got reason %2 after %3 checkpoint(s)")
                .arg(static_cast<int>(MigrationReason::resource_limit))
                .arg(static_cast<int>(result.reason))
                .arg(checkpoints->size()));
    require(completions->size() == 1 && checkpoints->isEmpty() &&
                result.work.transaction == TransactionOutcome::not_started && !result.report &&
                !result.work.value,
            "Scan refusal precedes the rebuild window and preserves empty transaction evidence");
    f.require_unchanged(before);
    {
        auto replacement = f.reserve();
    }
    require_restored_owner(f.writer, f.settings);
}

enum class OrdinaryCase { advance, changed_starts, changed_prefix, caller_id, inspect };

void ordinary_v23(Fixture &f, OrdinaryCase specimen) {
    auto manifest = compiled_successor();
    // Supply a structurally valid caller manifest. The projected schema stays
    // identical and the only v23 SQL is a read-only statement.
    const auto schema = manifest.steps.back().expected_schema;
    manifest.steps.append({23, "exact-valuation-parent-rebuild-v1", {"SELECT 1"}, schema});
    if (specimen == OrdinaryCase::caller_id)
        manifest.steps.back().id = "caller-owned-v23";
    manifest.supported_starting_versions.append(23);
    if (specimen == OrdinaryCase::changed_starts)
        manifest.supported_starting_versions.removeAt(1);
    if (specimen == OrdinaryCase::changed_prefix)
        manifest.steps[21].id = "caller-edited-v22";
    const auto mode =
        specimen == OrdinaryCase::inspect ? MigrationMode::inspect : MigrationMode::advance;
    auto command = request(mode, std::move(manifest));
    struct Observation {
        int probes = 0;
        int completions = 0;
    };
    auto observed = std::make_shared<Observation>();
    // An unexpected admission drains only this disposable writer job. Cancel
    // before BEGIN to prevent even a migration-history write.
    command.cancel = [observed](const auto &) {
        ++observed->probes;
        return true;
    };
    const auto before = f.file_state();
    const auto admission = SqliteMigrationRunner::enqueue(
        f.writer, std::move(command), [observed](auto) { ++observed->completions; });
    const bool drained = admission.error != StorageError::none ||
                         QTest::qWaitFor([observed] { return observed->completions > 0; }, 10000);
    QCoreApplication::processEvents();
    // Diagnose an admission regression at the admission boundary even if drain
    // also timed out or the unexpected job changed the disposable copy.
    if (admission.error == StorageError::none) {
        qCritical() << "Unexpected ordinary admission, drained:" << drained
                    << "probes:" << observed->probes << "completions:" << observed->completions
                    << "file unchanged:" << (f.file_state() == before)
                    << "journal exists:" << QFileInfo::exists(f.file.path() + "-journal");
    }
    expect_admission(admission, invalid);
    require(observed->probes == 0 && observed->completions == 0,
            "Ordinary refusal invokes neither cancellation nor completion");
    f.require_unchanged(before);
}

void exclusion(Fixture &f) {
    const WriteBatch batch{{"SELECT 1", {}}};
    struct Observation {
        int batches = 0;
        int bodies = 0;
        int work = 0;
        StorageError batch_error = StorageError::not_open;
        V23StoppedWriterLease during_work;
    };
    auto observed = std::make_shared<Observation>();
    auto batch_done = [observed](WriteResult result) {
        observed->batch_error = result.error;
        ++observed->batches;
    };
    auto body = [observed](SqliteWorkContext) {
        ++observed->bodies;
        return QVariant{};
    };
    auto work_done = [observed](SqliteWorkResult) { ++observed->work; };

    {
        auto lease = f.reserve();
        require(f.writer.enqueue(batch, batch_done) == StorageError::busy &&
                    f.writer.enqueue_work(body, work_done) == StorageError::busy &&
                    !ContributionReviewWriterAccess::acquire(f.writer),
                "Live reservation excludes batch, work and review");
        f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
        require(observed->batches == 0 && observed->bodies == 0 && observed->work == 0,
                "Blocked work never ran");
        require(f.writer.enqueue(batch, batch_done) == StorageError::busy,
                "Competing lease refusal preserves original reservation");
    }

    require(f.writer.enqueue(batch, batch_done) == StorageError::none,
            "Batch admitted after lease release");
    f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
    require(QTest::qWaitFor([observed] { return observed->batches == 1; }) &&
                observed->batch_error == StorageError::none,
            "Admitted batch drains once");

    require(f.writer.enqueue_work(
                [observed, body, &writer = f.writer](auto context) {
                    observed->during_work = V23RebuildAccess::acquire(writer);
                    return body(context);
                },
                work_done) == StorageError::none,
            "Work admitted after lease release");
    f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
    require(QTest::qWaitFor([observed] { return observed->work == 1; }) && observed->bodies == 1,
            "Admitted work drains once");
    f.reject(std::move(observed->during_work), FakeOps02UpdateHoldIssuer::issue(), invalid);

    require(ContributionReviewWriterAccess::acquire(f.writer),
            "Review admitted after lease release");
    f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
    ContributionReviewWriterAccess::release(f.writer);
    auto lease = f.reserve();
}

void idle_owner_work_exclusion(Fixture &f) {
    int bodies = 0;
    const auto work = [&](SqliteWorkContext context) {
        ++bodies;
        context.begin().commit();
        return QVariant{};
    };

    {
        auto lease = f.reserve();
        const auto refused = f.writer.run_idle_owner_work(work);
        require(refused.transaction == TransactionOutcome::not_started &&
                    refused.error == WorkError::protocol_error,
                QString("Live reservation must refuse idle owner work as not_started/protocol_error "
                        "(transaction=%1, error=%2, body calls=%3)")
                    .arg(static_cast<int>(refused.transaction))
                    .arg(static_cast<int>(refused.error))
                    .arg(bodies));
        require(bodies == 0, "Refused idle owner work never ran its body");
    }

    const auto admitted = f.writer.run_idle_owner_work(work);
    require(admitted.transaction == TransactionOutcome::committed &&
                admitted.error == WorkError::none && bodies == 1,
            "Idle owner work runs and commits once after lease release");
}
} // namespace

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    const auto args = application.arguments();
    if (args.size() != 2) {
        qCritical("Usage: server_storage_021_stage1_controls pinned-v22-1024.sqlite");
        return 1;
    }
    bool passed = true;
    constexpr auto max_pages = std::numeric_limits<std::uint64_t>::max();
    if (estimate_v23_fixture_scan_pages(donor_pages, staged_extent) != exact_scan_pages) {
        qCritical("Scan calculator must count the donor and successor passes");
        passed = false;
    }
    if (estimate_v23_fixture_scan_pages(0, max_pages / 5) != max_pages) {
        qCritical("Scan calculator must admit an exact UINT64_MAX result");
        passed = false;
    }
    if (estimate_v23_fixture_scan_pages(1, max_pages / 5).has_value()) {
        qCritical("Scan calculator must refuse when the sum overflows");
        passed = false;
    }
    const auto run = [&](const char *name, auto check, bool scan_control = false) {
        try {
            Fixture fixture(args[1], scan_control);
            check(fixture);
        } catch (const std::exception &failure) {
            qCritical().noquote() << name << failure.what();
            passed = false;
        }
    };

    run("both omitted", [](Fixture &f) {
        cancel_before_begin(f, f.reserve(), FakeOps02UpdateHoldIssuer::issue());
    });
    run("disk omitted", [](Fixture &f) {
        cancel_before_begin(f, f.reserve(), FakeOps02UpdateHoldIssuer::issue(), {{}, 184'549'376});
    });
    run("memory omitted", [](Fixture &f) {
        cancel_before_begin(f, f.reserve(), FakeOps02UpdateHoldIssuer::issue(), {83'886'080, {}});
    });
    run("disk compiled plus one", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid, {83'886'081, {}});
    });
    run("memory compiled plus one", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid, {{}, 184'549'377});
    });
    for (qsizetype statement = 1; statement <= 5; ++statement)
        run(qPrintable(QString("cancel before statement %1").arg(statement)),
            [statement](Fixture &f) {
                cancel_in_transaction(f, MigrationCheckpoint::before_statement, statement);
            });
    run("cancel before history",
        [](Fixture &f) { cancel_in_transaction(f, MigrationCheckpoint::before_history); });
    run("cancel before commit",
        [](Fixture &f) { cancel_in_transaction(f, MigrationCheckpoint::before_commit); });
    run("uncertain commit", [](Fixture &f) { lost_acknowledgement(f, true); });
    run("uncertain rollback", [](Fixture &f) { lost_acknowledgement(f, false); });
    run("zero disk", [](Fixture &f) { zero_budget(f, {0, {}}); });
    run("zero memory", [](Fixture &f) { zero_budget(f, {{}, 0}); });
    run("scan exact fit", [](Fixture &f) { scan_budget(f, true); }, true);
    run("scan one page less", [](Fixture &f) { scan_budget(f, false); }, true);
    run("invalid lease",
        [](Fixture &f) { f.reject({}, FakeOps02UpdateHoldIssuer::issue(), invalid); });
    run("moved lease", [](Fixture &f) {
        auto source = f.reserve();
        auto owner = std::move(source);
        f.reject(std::move(source), FakeOps02UpdateHoldIssuer::issue(), invalid);
        cancel_before_begin(f, std::move(owner), FakeOps02UpdateHoldIssuer::issue());
    });
    run("destroyed writer lease", [&](Fixture &f) {
        V23StoppedWriterLease stale;
        {
            Fixture owner(args[1]);
            stale = owner.reserve();
        }
        f.reject(std::move(stale), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("foreign thread", [](Fixture &f) {
        auto lease = f.reserve();
        const auto before = f.file_state();
        MigrationAdmission admission;
        auto calls = std::make_shared<int>(0);
        auto witness = f.witness;
        auto hold = FakeOps02UpdateHoldIssuer::issue();
        std::thread foreign([&] {
            admission = enqueue_v23_rebuild(std::move(witness), std::move(hold), std::move(lease),
                                            {}, {}, [calls](auto) { ++*calls; });
        });
        foreign.join();
        expect_admission(admission, invalid);
        QCoreApplication::processEvents();
        require(*calls == 0, "Foreign call delivers no completion");
        f.require_unchanged(before);
        auto replacement = f.reserve();
    });
    run("empty hold", [](Fixture &f) { f.reject(f.reserve(), {}, invalid); });
    run("moved hold", [](Fixture &f) {
        auto source = FakeOps02UpdateHoldIssuer::issue();
        auto owner = std::move(source);
        f.reject(f.reserve(), std::move(source), invalid);
        cancel_before_begin(f, f.reserve(), std::move(owner));
    });
    run("null completion", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(),
                 {StorageError::invalid_work, MigrationReason::none}, {}, true);
    });
    run("invalid authority precedes null completion",
        [](Fixture &f) { f.reject({}, FakeOps02UpdateHoldIssuer::issue(), invalid, {}, true); });
    run("null completion precedes over-ceiling budget", [](Fixture &f) {
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(),
                 {StorageError::invalid_work, MigrationReason::none}, {83'886'081, {}}, true);
    });
    run("tampered witness version", [](Fixture &f) {
        ++f.witness.version;
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("tampered witness prefix", [](Fixture &f) {
        // Keep the original digest width and change one byte.
        f.witness.prefix[0] = static_cast<char>(f.witness.prefix.at(0) ^ 1);
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("tampered witness projection count", [](Fixture &f) {
        ++f.witness.projection_objects;
        f.reject(f.reserve(), FakeOps02UpdateHoldIssuer::issue(), invalid);
    });
    run("ordinary exact v22 advance", [](Fixture &f) {
        expect_current(migrate(f.writer, request(MigrationMode::advance, compiled_successor())), 22,
                       0);
    });
    run("ordinary exact v22 inspect", [](Fixture &f) {
        expect_current(migrate(f.writer, request(MigrationMode::inspect, compiled_successor())), 22,
                       0);
    });
    run("ordinary v23 advance", [](Fixture &f) { ordinary_v23(f, OrdinaryCase::advance); });
    run("ordinary v23 advance with changed starts",
        [](Fixture &f) { ordinary_v23(f, OrdinaryCase::changed_starts); });
    run("ordinary v23 advance with changed prefix",
        [](Fixture &f) { ordinary_v23(f, OrdinaryCase::changed_prefix); });
    run("ordinary v23 advance with caller-chosen ID",
        [](Fixture &f) { ordinary_v23(f, OrdinaryCase::caller_id); });
    run("ordinary v23 inspect", [](Fixture &f) { ordinary_v23(f, OrdinaryCase::inspect); });
    run("mutual exclusion", exclusion);
    run("idle owner work exclusion", idle_owner_work_exclusion);
    run("shutdown revokes reservation", [](Fixture &f) {
        auto lease = f.reserve();
        auto stopped = std::make_shared<int>(0);
        require(f.writer.shutdown([stopped] { ++*stopped; }) == StorageError::none,
                "Shutdown remains available with a live reservation");
        auto while_stopping = V23RebuildAccess::acquire(f.writer);
        f.reject(std::move(lease), FakeOps02UpdateHoldIssuer::issue(), invalid);
        f.reject(std::move(while_stopping), FakeOps02UpdateHoldIssuer::issue(), invalid);
        f.reject(V23RebuildAccess::acquire(f.writer), FakeOps02UpdateHoldIssuer::issue(), invalid);
        require(QTest::qWaitFor([stopped] { return *stopped == 1; }), "Shutdown completed once");
    });
    run("normal v23 reopen", normal_v23_reopen);
    run("v23 inspection without a fixture profile", [](Fixture &f) {
        commit_and_stop_v23(f);
        const auto path = f.file.path();
        const auto before = f.file.seal();
        const auto missing = path + "/absent.sqlite";
        require(QFileInfo(path).isFile() && !QFileInfo::exists(missing),
                "The stopped main file cannot contain a child database");

        const auto ordinary = inspect_v23_pre_open(path, StorageLimits{});
        const auto absent = inspect_v23_pre_open(missing, StorageLimits{});
        const auto fixture_limits = inspect_v23_pre_open(path, setup_profile);
        require(f.file.seal() == before && !QFileInfo::exists(path + "-journal"),
                "Ordinary inspection leaves the stopped database unchanged");
        const auto *ordinary_reason = std::get_if<MigrationReason>(&ordinary);
        const auto *absent_reason = std::get_if<MigrationReason>(&absent);
        require(ordinary_reason && *ordinary_reason == MigrationReason::resource_limit &&
                    absent_reason && *absent_reason == MigrationReason::resource_limit,
                QString("Missing production limits must refuse before inspecting either path "
                        "(stopped database reason %1, absent path reason %2; -1 is an observation)")
                    .arg(ordinary_reason ? static_cast<int>(*ordinary_reason) : -1)
                    .arg(absent_reason ? static_cast<int>(*absent_reason) : -1));
        require(std::get_if<MigrationReason>(&fixture_limits) &&
                    std::get<MigrationReason>(fixture_limits) == MigrationReason::resource_limit,
                "Ordinary inspection refuses even with the fixture's limits");
    });
    run("private read-only v23 inspection", [](Fixture &f) {
        commit_and_stop_v23(f);
        expect_v23_inspection(f.file, MigrationReason::none);
    });
    for (const auto &[name, drift] : {std::pair{"digest drift", V23Drift::digest},
                                      {"projection drift", V23Drift::projection},
                                      {"unknown head", V23Drift::future}}) {
        const auto specimen = [](V23Drift kind, auto check) {
            return [kind, check](Fixture &f) {
                commit_and_stop_v23(f);
                DisposableFile altered;
                f.file.copy_to(altered);
                check(altered, prepare_v23_drift(altered, kind));
            };
        };
        // 872.17: the normal reopen's unknown head follows every sealed successor entry.
        const auto reopened = drift == V23Drift::future ? V23Drift::past_list : drift;
        run(qPrintable(QString("normal reopen: %1").arg(name)),
            specimen(reopened, refuse_v23_reopen));
        run(qPrintable(QString("private inspection: %1").arg(name)),
            specimen(drift, expect_v23_inspection));
    }
    run("v22 W1 valid-input control", [](Fixture &f) {
        w1_v22_positive(f);
        qInfo("Passed v22 W1 valid-input control");
    });
    run("v23 W1 staging refusal control", [](Fixture &f) {
        w1_refuses_v23(f);
        qInfo("Passed v23 W1 staging refusal control");
    });
    run("v23 port and reader controls", owning_port_controls);
#ifdef SUBATHON_RATES_015_V24
    v24_controls(run);
#endif
    return passed ? 0 : 1;
}
