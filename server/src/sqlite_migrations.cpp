// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"
#include "sqlite_v22_catalog.hpp"

#include <QCryptographicHash>
#include <QSet>
#include <algorithm>
#include <limits>
#include <memory>
#include <utility>

namespace subathon::server {
namespace {
using detail::add_size;
using detail::encoded_objects;
using detail::invalid_manifest;
using detail::reserved_objects;
using detail::store_identity;
using detail::strict_utf8;
using detail::utf8_size;
using detail::valid_id;

const QString post_empty =
    "SELECT CASE WHEN NOT EXISTS(SELECT 1 FROM main.subathon_clock_checkpoint) AND "
    "NOT EXISTS(SELECT 1 FROM main.subathon_clock_evidence) THEN 1 ELSE 0 END";

const QString legacy_guard =
    "WITH checked AS (SELECT CASE WHEN h.singleton IS NULL THEN CASE WHEN EXISTS(SELECT 1 FROM "
    "main.subathon_app_states) THEN 4 ELSE 0 END WHEN typeof(h.singleton)='integer' AND "
    "h.singleton=1 AND typeof(h.token)='blob' AND length(h.token) BETWEEN 1 AND 4096 AND "
    "typeof(s.format_ref)='blob' AND length(s.format_ref) BETWEEN 1 AND 4096 AND "
    "typeof(s.document)='blob' AND length(s.document)<=262144 AND "
    "typeof(s.configuration_ref)='blob' AND length(s.configuration_ref) BETWEEN 1 AND 4096 AND "
    "typeof(c.reference)='blob' AND typeof(c.document)='blob' AND typeof(s.lifecycle)='integer' "
    "AND "
    "s.lifecycle BETWEEN 0 AND 2 AND typeof(s.phase)='integer' AND s.phase IN (0,1) AND "
    "typeof(s.main_remaining_ms)='integer' AND s.main_remaining_ms>=0 AND "
    "typeof(s.grace_remaining_ms)='integer' AND s.grace_remaining_ms>=0 AND "
    "typeof(s.awaiting_confirmation)='integer' AND s.awaiting_confirmation IN (0,1) AND "
    "(s.phase<>1 "
    "OR (s.main_remaining_ms=0 AND s.awaiting_confirmation=0)) AND (s.awaiting_confirmation=0 OR "
    "(s.lifecycle=1 AND s.phase=0 AND s.main_remaining_ms=0)) AND typeof(s.time_debt_ms)='integer' "
    "AND s.time_debt_ms>=0 AND typeof(s.balance_count)='integer' AND s.balance_count>=0 THEN "
    "s.lifecycle+1 ELSE 4 END AS status,h.token,s.configuration_ref FROM (SELECT 1 AS anchor) LEFT "
    "JOIN main.subathon_app_head h ON 1=1 LEFT JOIN main.subathon_app_states s ON s.token=h.token "
    "LEFT JOIN main.subathon_retained_configurations c ON c.reference=s.configuration_ref) SELECT "
    "status,CASE WHEN status BETWEEN 1 AND 3 THEN token END,CASE WHEN status BETWEEN 1 AND 3 THEN "
    "configuration_ref END FROM checked LIMIT 2";

void add_frame_size(qsizetype &total, qsizetype bytes) {
    qsizetype digits = 1;
    for (auto length = bytes; length >= 10; length /= 10)
        ++digits;
    add_size(total, digits);
    add_size(total, 1);
    add_size(total, bytes);
}

// Preflight is pure and precedes completion/writer admission checks. Hashes and
// sorted expectations are derived from the immutable owned request, never storage.
QList<QByteArray> preflight(MigrationRequest &request, qint32 catalog_format = 1) {
    const auto &limits = request.limits;
    auto &manifest = request.manifest;
    const auto count = manifest.steps.size();
    if ((request.mode != MigrationMode::inspect && request.mode != MigrationMode::advance) ||
        limits.versions <= 0 || limits.id_bytes <= 0 || limits.schema_objects <= 0 ||
        limits.manifest_utf8_bytes <= 0 || manifest.catalog_format != catalog_format ||
        manifest.store_identity != store_identity || count < 1 || count > limits.versions ||
        count > std::numeric_limits<qint32>::max())
        invalid_manifest();
    if (manifest.supported_starting_versions.isEmpty() ||
        manifest.supported_starting_versions.front() != 0 ||
        manifest.supported_starting_versions.back() != count)
        invalid_manifest();
    qint32 previous = -1;
    for (const auto version : manifest.supported_starting_versions) {
        if (version <= previous || version < 0 || version > count)
            invalid_manifest();
        previous = version;
    }
    QSet<QString> ids;
    QList<QByteArray> hashes;
    qsizetype payload_bytes = 0;
    const auto reserved = reserved_objects();
    for (qsizetype i = 0; i < count; ++i) {
        auto &step = manifest.steps[i];
        if (step.version != i + 1 || !valid_id(step.id, limits.id_bytes) || ids.contains(step.id) ||
            step.expected_schema.size() > limits.schema_objects)
            invalid_manifest();
        ids.insert(step.id);
        for (const auto &sql : step.sql)
            add_size(payload_bytes, utf8_size(sql));
        for (const auto &object : step.expected_schema) {
            add_size(payload_bytes, utf8_size(object.type));
            add_size(payload_bytes, utf8_size(object.name));
            add_size(payload_bytes, utf8_size(object.table_name));
            if (object.sql)
                add_size(payload_bytes, utf8_size(*object.sql));
        }
        if (payload_bytes > limits.manifest_utf8_bytes)
            invalid_manifest();
        const auto objects = encoded_objects(step.expected_schema);
        step.expected_schema.clear();
        for (const auto &entry : objects) {
            if (!step.expected_schema.isEmpty() && step.expected_schema.back() == entry.object)
                invalid_manifest();
            step.expected_schema.append(entry.object);
            for (const auto &required : reserved)
                if (entry.object.name == required.name && entry.object != required)
                    invalid_manifest();
        }
        for (const auto &required : reserved)
            if (!step.expected_schema.contains(required))
                invalid_manifest();
        hashes.append(migration_content_sha256(step));
    }
    return hashes;
}

// Preflight binds each canonical step's SQL, ID and projection to its digest.
bool canonical_v22(const MigrationManifest &manifest, const QList<QByteArray> &hashes) {
    const auto &head = detail::sqlite_v22_catalog();
    const auto count = static_cast<qsizetype>(head.steps.size());
    if (manifest.catalog_format != head.format ||
        manifest.store_identity != QLatin1StringView(head.store.data(), head.store.size()) ||
        hashes.size() != count || manifest.supported_starting_versions.size() != count + 1)
        return false;
    for (qsizetype i = 0; i < count; ++i) {
        const auto hex = head.steps[static_cast<std::size_t>(i)].content_sha256_hex;
        if (manifest.supported_starting_versions[i + 1] != i + 1 ||
            hashes[i] != QByteArray::fromHex(QByteArray::fromRawData(
                             hex.data(), static_cast<qsizetype>(hex.size()))))
            return false;
    }
    return true;
}

struct GuardedAdvance {
    detail::ClockPreOpenWitness witness;
    const MigrationManifest compiled_manifest;
    detail::ClockAdvanceRefusal refusal{detail::ClockAdvanceRefusal::none};
    std::optional<detail::ClockProbeQuery> terminal{};
    detail::ClockStatementLedger ledger{};
};

// Contract r5 §6: the successor guard, separate from the clock guard. Its hooks are reached
// only through the testing friend (A6).
struct SuccessorGuard {
    std::function<void(detail::SuccessorMeterReading)> at_before_commit;
    std::function<void()> after_commit;
    bool fresh{false}; // #1304 §8a: the fresh-store run, admitted at head 0 or N
};

struct RequestState {
    std::optional<GuardedAdvance> guard;
    std::optional<SuccessorGuard> successor;
    MigrationReason reason{MigrationReason::none};
    bool inspect_current_only{false};
    std::optional<MigrationReport> report;
    void remember(MigrationReason value) noexcept {
        if (reason == MigrationReason::none)
            reason = value;
    }
};

MigrationReason work_reason(WorkError error, MigrationReason sql_reason) {
    switch (error) {
    case WorkError::none:
        return MigrationReason::none;
    case WorkError::busy:
        return MigrationReason::busy;
    case WorkError::resource_limit:
    case WorkError::result_limit:
        return MigrationReason::resource_limit;
    case WorkError::uncertain_outcome:
        return MigrationReason::uncertain_outcome;
    case WorkError::writer_unavailable:
        return MigrationReason::writer_unavailable;
    default:
        return sql_reason;
    }
}

// The runner's ordinary MigrationResult from the work outcome and the recorded reason.
SqliteWriter::WorkCompletion migration_completion(std::shared_ptr<RequestState> state,
                                                  SqliteMigrationRunner::Completion completion) {
    return [state = std::move(state), completion = std::move(completion)](SqliteWorkResult work) {
        auto reason = state->reason;
        if (work.transaction == TransactionOutcome::outcome_unknown ||
            work.error == WorkError::uncertain_outcome)
            reason = MigrationReason::uncertain_outcome;
        else if (reason == MigrationReason::none && work.error != WorkError::none)
            reason = work_reason(work.error, MigrationReason::sql_failure);
        std::optional<MigrationReport> report;
        if (reason == MigrationReason::none && work.transaction == TransactionOutcome::committed &&
            work.error == WorkError::none && work.value)
            report = state->report;
        completion({std::move(work), reason, std::move(report)});
    };
}

} // namespace

namespace detail {
QList<QByteArray> migration_preflight(MigrationRequest &request, qint32 catalog_format) {
    return preflight(request, catalog_format);
}

// Only the migration executor can construct the key required by the writer bridge.
class CompiledMigrationSqlKey final {
    friend class MigrationExecution;

    // This type requires explicit construction and destruction by its owner.
    CompiledMigrationSqlKey() noexcept {}
    ~CompiledMigrationSqlKey() noexcept {}
    CompiledMigrationSqlKey(const CompiledMigrationSqlKey &) = delete;
    CompiledMigrationSqlKey &operator=(const CompiledMigrationSqlKey &) = delete;
};

SqlRows execute_compiled_migration_sql(const CompiledMigrationSqlKey &,
                                       const std::weak_ptr<SqliteWorkState> &ticket,
                                       const QString &sql, const QString &compiled);
SqlRows append_successor_history(const CompiledMigrationSqlKey &,
                                 const std::weak_ptr<SqliteWorkState> &ticket, qint32 ordinal);

// This executor owns no connection. Every observation and change is charged to
// the existing session, including raw/type verification and repeated final checks.
class MigrationExecution final {
    auto catalog_query() {
        return [this](ClockProbeQuery, const QString &sql) {
            return execute(sql, {}, MigrationReason::inspection_failed);
        };
    }

  public:
    static MigrationAdmission enqueue(SqliteWriter &writer, const MigrationRequest &request,
                                      const QList<QByteArray> &hashes,
                                      const std::shared_ptr<RequestState> &state,
                                      SqliteWriter::Work work,
                                      SqliteWriter::WorkCompletion completion) {
        const auto mode = request.mode;
        const bool generic_advance = mode == MigrationMode::advance && !state->guard;
        const bool governing_allowed = !generic_advance || canonical_v22(request.manifest, hashes);
        CatalogWriterAccess::DequeueCheck check;
        if (generic_advance) {
            // A generic advance on a protected head only inspects that head.
            // Its target is at most v22, so the v23 head refuses before SQL.
            check = [state, governing_allowed](qint32 head) noexcept {
                if (head == 0)
                    return true;
                if (!governing_allowed) {
                    state->remember(MigrationReason::invalid_manifest);
                    return false;
                }
                if (head != static_cast<qint32>(detail::sqlite_v22_catalog().steps.size())) {
                    state->remember(MigrationReason::unsupported_version);
                    return false;
                }
                state->inspect_current_only = true;
                return true;
            };
        }
        return CatalogWriterAccess::enqueue(writer, mode, governing_allowed, std::move(work),
                                            std::move(completion), std::move(check));
    }

    // Contract r5 §7: steps 1-4 (writer precheck), 5 (the list compiles), then 6-8 and the
    // fenced push in the writer, all in this one owner-thread call.
    static MigrationAdmission enqueue_successor(SqliteWriter &writer,
                                                const CompiledSuccessorCatalog *(*compile)(),
                                                std::shared_ptr<RequestState> state,
                                                V23Cancellation cancel,
                                                SqliteMigrationRunner::Completion completion) {
        if (const auto refused = CatalogWriterAccess::successor_precheck(writer);
            refused.error != StorageError::none)
            return refused;
        const bool fresh = state->successor->fresh;
        const auto *compiled = compile();
        // §8a FS6: a list without a sealed fresh allowance does not compile for the fresh run.
        if (!compiled || (fresh && !compiled->fresh))
            return {StorageError::invalid_options, MigrationReason::invalid_manifest};
        const auto input = std::make_shared<const Input>(
            Input{{MigrationMode::advance, compiled->manifest, compiled->limits, std::move(cancel)},
                  compiled->hashes});
        // §5: the sealed allowance replaces the open() StorageLimits; no bound values. The fresh
        // run's head-0 meter is its own sealed allowance plus bootstrap's bound header row (FS6);
        // at head N the fresh entry's verify-only session keeps §5's allowance.
        const auto limits = [](const SuccessorAllowance &a, qsizetype bindings) {
            return StorageLimits{.pending_batches = 1,
                                 .statements_per_batch = a.statements,
                                 .statement_utf8_bytes = a.statement_utf8_bytes,
                                 .bound_value_bytes = bindings,
                                 .result_rows = a.result_rows,
                                 .result_value_bytes = a.result_value_bytes};
        };
        return CatalogWriterAccess::enqueue_successor(
            writer, limits(compiled->allowance, 0),
            [input, state](SqliteWorkContext context) {
                return MigrationExecution(input->request, input->hashes, *state).run(context);
            },
            completion ? migration_completion(state, std::move(completion))
                       : SqliteWriter::WorkCompletion{},
            fresh ? std::optional{limits(*compiled->fresh, bootstrap_bindings())} : std::nullopt);
    }

    struct Input {
        MigrationRequest request;
        QList<QByteArray> hashes;
    };

    MigrationExecution(const MigrationRequest &request, const QList<QByteArray> &hashes,
                       RequestState &state)
        : request_(request), hashes_(hashes), state_(state) {}

    QVariant run(SqliteWorkContext context) {
        try {
            probe(MigrationCheckpoint::before_begin, 0, 0);
            session_ = context.begin();
            const auto old_version =
                state_.successor ? inspect_successor_head()
                : state_.guard   ? inspect_guarded_predecessor(*state_.guard)
                                 : inspect_store(request_.manifest, hashes_, catalog_query());
            const auto target = static_cast<qint32>(request_.manifest.steps.size());
            if (state_.inspect_current_only && old_version != target)
                throw MigrationFailure(MigrationReason::catalog_mismatch);
            qint32 final_version = old_version;
            qsizetype applied = 0;
            if (state_.successor && state_.successor->fresh && old_version == 0) {
                applied = fresh_store();
                final_version = target;
            } else if (request_.mode == MigrationMode::advance && !state_.inspect_current_only) {
                const auto *compiled = state_.guard       ? &state_.guard->compiled_manifest
                                       : state_.successor ? &request_.manifest
                                                          : nullptr;
                if (old_version == 0)
                    bootstrap();
                for (qsizetype i = old_version; i < request_.manifest.steps.size(); ++i) {
                    const auto &step = request_.manifest.steps[i];
                    for (qsizetype statement = 0; statement < step.sql.size(); ++statement) {
                        probe(MigrationCheckpoint::before_statement, step.version, statement + 1);
                        const auto &sql = step.sql[statement];
                        execute_migration_sql(sql,
                                              compiled ? compiled->steps[i].sql[statement] : sql);
                    }
                    probe(MigrationCheckpoint::before_history, step.version, step.sql.size());
                    if (state_.successor) {
                        append_successor(step.version);
                    } else {
                        verify_catalog_schema(read_catalog_schema(catalog_query()),
                                              step.expected_schema);
                        (void)execute("INSERT INTO main.subathon_migration_history"
                                      "(version,migration_id,content_sha256) VALUES (?,?,?)",
                                      {step.version, step.id, hashes_[i]},
                                      MigrationReason::sql_failure);
                    }
                    ++applied;
                }
                final_version = static_cast<qint32>(request_.manifest.steps.size());
            }
            if (inspect_store(request_.manifest, hashes_, catalog_query()) != final_version)
                throw MigrationFailure(MigrationReason::catalog_mismatch);
            if (state_.guard && applied != 0)
                verify_empty_checkpoint();
            if (state_.successor && applied != 0)
                CatalogWriterAccess::successor_applied(session_); // A5
            probe(MigrationCheckpoint::before_commit, final_version, 0);
            if (state_.guard && applied != 0)
                CatalogWriterAccess::verified_advance(session_);
            if (state_.successor && state_.successor->at_before_commit)
                state_.successor->at_before_commit(
                    CatalogWriterAccess::successor_reading(session_));
            session_.commit();
            if (state_.successor && state_.successor->after_commit)
                state_.successor->after_commit(); // a throw ends committed with work_exception
            MigrationReport report{final_version == 0       ? CatalogState::fresh
                                   : final_version < target ? CatalogState::upgrade_required
                                                            : CatalogState::current,
                                   final_version, target, applied};
            state_.report = report;
            return QVariantList{static_cast<int>(report.state), report.version,
                                report.target_version, static_cast<qlonglong>(report.applied)};
        } catch (const MigrationFailure &error) {
            state_.remember(error.reason());
            (void)session_.cleanup();
            throw;
        } catch (const SqliteWorkFailure &error) {
            state_.remember(work_reason(error.error(), MigrationReason::sql_failure));
            (void)session_.cleanup();
            throw;
        } catch (...) {
            (void)session_.cleanup();
            throw;
        }
    }

  private:
    const MigrationRequest &request_;
    const QList<QByteArray> &hashes_;
    RequestState &state_;
    SqliteWorkSession session_;

    qint32 inspect_guarded_predecessor(GuardedAdvance &guard) {
        const ClockInspectionQuery inspect = [this, &guard](ClockProbeQuery kind, const QString &sql) {
            guard.terminal = kind;
            try {
                return session_.execute_clock_preflight({sql, {}}, guard.ledger);
            } catch (const SqliteWorkFailure &error) {
                state_.remember(work_reason(error.error(), MigrationReason::inspection_failed));
                throw;
            }
        };
        const auto version = inspect_store(request_.manifest, hashes_, inspect);

        // A verified successor is already beyond the admitted predecessor range.
        // It does not use the legacy projection.
        if (version > clock_predecessor_version) {
            guard.refusal = ClockAdvanceRefusal::changed_basis;
        } else {
            const auto current = read_clock_predecessor(version, inspect);
            if (current.predecessor == ClockPredecessor::active)
                guard.refusal = ClockAdvanceRefusal::active;
            else if (current != guard.witness)
                guard.refusal = ClockAdvanceRefusal::changed_basis;
        }
        if (guard.refusal != ClockAdvanceRefusal::none)
            throw MigrationFailure(MigrationReason::catalog_mismatch);
        return version;
    }

    // §8a FS5: bootstrap, every compiled statement of v1-vN in version order, then one literal
    // history append per version. No schema read between steps: the final inspection binds the
    // whole projection and every digest. Returns the number of versions applied.
    qsizetype fresh_store() {
        bootstrap();
        const auto &steps = request_.manifest.steps;
        for (const auto &step : steps)
            for (qsizetype statement = 0; statement < step.sql.size(); ++statement) {
                probe(MigrationCheckpoint::before_statement, step.version, statement + 1);
                execute_migration_sql(step.sql[statement], step.sql[statement]);
            }
        for (const auto &step : steps) {
            probe(MigrationCheckpoint::before_history, step.version, step.sql.size());
            append_successor(step.version);
        }
        return steps.size();
    }

    // A3: one head comparison, the first act after begin() and before any statement, schema
    // read, append or bootstrap. A different head, or a catalog-content refusal of this first
    // inspection, sets the drift flag; a work error does not. For the fresh run (§8a FS4) an
    // authenticated head 1 ... N-1 refuses feature_not_implemented.
    qint32 inspect_successor_head() {
        const auto admitted = CatalogWriterAccess::successor_head(session_);
        qint32 head = 0;
        try {
            head = inspect_store(request_.manifest, hashes_, catalog_query());
        } catch (const MigrationFailure &failure) {
            switch (failure.reason()) {
            case MigrationReason::foreign_store:
            case MigrationReason::catalog_mismatch:
            case MigrationReason::unsupported_catalog_format:
            case MigrationReason::unsupported_version:
            case MigrationReason::unsupported_encoding:
            case MigrationReason::schema_mismatch:
            case MigrationReason::integrity_failed:
                CatalogWriterAccess::successor_drift(session_);
                break;
            default:
                break;
            }
            throw;
        }
        if (head != admitted) {
            CatalogWriterAccess::successor_drift(session_);
            const auto first =
                request_.manifest.catalog_format == 1
                    ? static_cast<qint32>(detail::sqlite_v22_catalog().steps.size()) + 1
                    : 1;
            if (state_.successor->fresh && head > 0 && head < request_.manifest.steps.size())
                throw MigrationFailure(MigrationReason::feature_not_implemented);
            throw MigrationFailure(head < first ? MigrationReason::unsupported_version
                                                : MigrationReason::catalog_mismatch);
        }
        return head;
    }
    void append_successor(qint32 version) {
        try {
            (void)append_successor_history(CompiledMigrationSqlKey{}, session_.state_, version);
        } catch (const SqliteWorkFailure &error) {
            state_.remember(work_reason(error.error(), MigrationReason::sql_failure));
            throw;
        }
    }
    void probe(MigrationCheckpoint checkpoint, qint32 version, qsizetype statement) {
        if (!request_.cancel)
            return;
        bool cancelled;
        try {
            cancelled = request_.cancel({checkpoint, version, statement});
        } catch (...) {
            throw MigrationFailure(MigrationReason::callback_failure);
        }
        if (cancelled)
            throw MigrationFailure(MigrationReason::cancelled);
    }
    SqlRows execute(const QString &sql, const QList<QVariant> &bindings,
                    MigrationReason sql_reason) {
        try {
            return session_.execute({sql, bindings});
        } catch (const SqliteWorkFailure &error) {
            state_.remember(work_reason(error.error(), sql_reason));
            throw;
        }
    }
    void execute_migration_sql(const QString &sql, const QString &compiled) {
        if (state_.guard || state_.successor)
            (void)execute_compiled_migration_sql(CompiledMigrationSqlKey{}, session_.state_, sql,
                                                 compiled);
        else
            (void)execute(sql, {}, MigrationReason::sql_failure);
    }
    void verify_empty_checkpoint() {
        const auto rows = execute(post_empty, {}, MigrationReason::inspection_failed);
        if (rows.size() != 1 || rows.front().size() != 1)
            throw MigrationFailure(MigrationReason::catalog_mismatch);
        const auto &empty = rows.front().front();
        if (empty.isNull() || !integer_value(empty) || empty.toLongLong() != 1)
            throw MigrationFailure(MigrationReason::catalog_mismatch);
    }
    // The header row binds {1, format, store identity}: 8 + 8 + (8 + UTF-8 bytes) (consume_value).
    static qsizetype bootstrap_bindings() { return 8 + 8 + 8 + utf8_size(store_identity); }
    void bootstrap() {
        execute_migration_sql(header_ddl, header_ddl);
        execute_migration_sql(history_ddl, history_ddl);
        (void)execute("INSERT INTO main.subathon_catalog"
                      "(singleton,catalog_format,store_identity) VALUES (?,?,?)",
                      {1, request_.manifest.catalog_format, store_identity},
                      MigrationReason::sql_failure);
    }
};
} // namespace detail

detail::ClockPreOpenWitness detail::read_clock_predecessor(qint32 version,
                                                           const ClockInspectionQuery &execute) {
    // The verified prefixes before version 5 have no legacy application head.
    if (version < 5)
        return {version, ClockPredecessor::blank, {}, {}};
    if (version > clock_predecessor_version)
        throw MigrationFailure(MigrationReason::unsupported_version);

    const auto rows = execute(ClockProbeQuery::legacy_guard, legacy_guard);
    if (rows.size() != 1 || rows.front().size() != 3)
        throw MigrationFailure(MigrationReason::catalog_mismatch);
    const auto &row = rows.front();
    const auto type = row[0].metaType().id();
    if (row[0].isNull() || (type != QMetaType::Int && type != QMetaType::LongLong))
        throw MigrationFailure(MigrationReason::catalog_mismatch);
    const auto status = row[0].toLongLong();
    if (status == 0 && row[1].isNull() && row[2].isNull())
        return {version, ClockPredecessor::no_head, {}, {}};
    constexpr ClockPredecessor lifecycle[]{ClockPredecessor::ready, ClockPredecessor::active,
                                           ClockPredecessor::finished};
    if (status < 1 || status > 3 || row[1].metaType().id() != QMetaType::QByteArray ||
        row[2].metaType().id() != QMetaType::QByteArray)
        throw MigrationFailure(MigrationReason::catalog_mismatch);
    auto token = row[1].toByteArray();
    auto configuration = row[2].toByteArray();
    if (token.isEmpty() || token.size() > 4096 || configuration.isEmpty() ||
        configuration.size() > 4096)
        throw MigrationFailure(MigrationReason::catalog_mismatch);
    return {version, lifecycle[status - 1], std::move(token), std::move(configuration)};
}

qint32 detail::inspect_clock_predecessor_catalog(MigrationManifest manifest,
                                                 const ClockInspectionQuery &execute) {
    if (manifest.steps.isEmpty())
        invalid_manifest();
    const auto schema_objects = manifest.steps.back().expected_schema.size();
    MigrationRequest request{MigrationMode::inspect, std::move(manifest),
                             {.schema_objects = schema_objects}, {}};
    const auto hashes = preflight(request);
    return inspect_store(request.manifest, hashes, execute);
}

QByteArray canonical_migration_payload(const MigrationStep &step) {
    if (step.version < 1)
        invalid_manifest();
    // Validate all text and calculate the complete frame before allocating its
    // UTF-8 fields, sorting keys or payload. No length multiplication can wrap.
    qsizetype size = 0;
    add_frame_size(size, sizeof("migration-catalog-v1") - 1);
    add_frame_size(size, QByteArray::number(step.version).size());
    add_frame_size(size, utf8_size(step.id));
    add_frame_size(size, QByteArray::number(step.sql.size()).size());
    for (const auto &sql : step.sql)
        add_frame_size(size, utf8_size(sql));
    add_frame_size(size, QByteArray::number(step.expected_schema.size()).size());
    for (const auto &object : step.expected_schema) {
        add_frame_size(size, utf8_size(object.type));
        add_frame_size(size, utf8_size(object.name));
        add_frame_size(size, utf8_size(object.table_name));
        add_frame_size(size, 1);
        if (object.sql)
            add_frame_size(size, utf8_size(*object.sql));
    }
    QList<QByteArray> fields{"migration-catalog-v1", QByteArray::number(step.version),
                             strict_utf8(step.id), QByteArray::number(step.sql.size())};
    for (const auto &sql : step.sql)
        fields.append(strict_utf8(sql));
    fields.append(QByteArray::number(step.expected_schema.size()));
    for (const auto &entry : encoded_objects(step.expected_schema)) {
        for (size_t i = 0; i < 4; ++i)
            fields.append(entry.fields[i]);
        if (entry.object.sql)
            fields.append(entry.fields[4]);
    }
    QByteArray payload;
    payload.reserve(size);
    for (const auto &field : fields) {
        payload.append(QByteArray::number(field.size()));
        payload.append(':');
        payload.append(field);
    }
    return payload;
}
QByteArray migration_content_sha256(const MigrationStep &step) {
    return QCryptographicHash::hash(canonical_migration_payload(step), QCryptographicHash::Sha256);
}

namespace {
MigrationAdmission enqueue_migration(SqliteWriter &writer, MigrationRequest request,
                                     SqliteMigrationRunner::Completion completion,
                                     std::shared_ptr<RequestState> state = {}) {
    QList<QByteArray> hashes;
    try {
        hashes = preflight(request);
    } catch (const MigrationFailure &) {
        return {StorageError::invalid_options, MigrationReason::invalid_manifest};
    }
    if (!completion)
        return {StorageError::invalid_work, MigrationReason::none};
    if (!state)
        state = std::make_shared<RequestState>();
    struct Input {
        MigrationRequest request;
        QList<QByteArray> hashes;
    };
    const auto input = std::make_shared<const Input>(Input{std::move(request), std::move(hashes)});
    return detail::MigrationExecution::enqueue(
        writer, input->request, input->hashes, state,
        [input, state](SqliteWorkContext context) {
            return detail::MigrationExecution(input->request, input->hashes, *state).run(context);
        },
        migration_completion(state, std::move(completion)));
}
} // namespace

MigrationAdmission SqliteMigrationRunner::enqueue(SqliteWriter &writer, MigrationRequest request,
                                                  Completion completion) {
    // Versions beyond the protected v22 prefix are reserved for the private
    // compiled owners, the v23 rebuild and the successor list. Refuse caller
    // manifests before validation or SQL.
    if (request.manifest.steps.size() >
        static_cast<qsizetype>(detail::sqlite_v22_catalog().steps.size()))
        return {StorageError::invalid_options, MigrationReason::invalid_manifest};
    return enqueue_migration(writer, std::move(request), std::move(completion));
}

MigrationAdmission detail::ClockAdvanceExecution::enqueue(SqliteWriter &writer,
                                                          MigrationRequest request,
                                                          ClockPreOpenWitness witness,
                                                          ClockAdvanceCompletion completion) {
    if (!completion)
        return enqueue_migration(writer, std::move(request), {});
    auto state = std::make_shared<RequestState>();
    // The binding has replaced the supplied manifest with the exact compiled
    // values. Keep these for per-ordinal comparison after runner preflight.
    state->guard.emplace(GuardedAdvance{std::move(witness), request.manifest});
    auto finish = [state, completion = std::move(completion)](MigrationResult result) {
        const auto &guard = *state->guard;
        completion({std::move(result), guard.refusal, guard.terminal,
                    guard.terminal ? std::optional{guard.ledger} : std::nullopt});
    };
    return enqueue_migration(writer, std::move(request), std::move(finish), std::move(state));
}

MigrationAdmission detail::SuccessorAdvanceExecution::enqueue(
    SqliteWriter &writer, const CompiledSuccessorCatalog *(*compiled)(),
    std::function<bool(const MigrationProgress &)> cancel,
    std::function<void(MigrationResult)> completion,
    std::function<void(SuccessorMeterReading)> at_before_commit,
    std::function<void()> after_commit) {
    auto state = std::make_shared<RequestState>();
    state->successor.emplace(SuccessorGuard{std::move(at_before_commit), std::move(after_commit)});
    return MigrationExecution::enqueue_successor(writer, compiled, std::move(state),
                                                 std::move(cancel), std::move(completion));
}

MigrationAdmission detail::SuccessorAdvanceExecution::enqueue_fresh(
    SqliteWriter &writer, const CompiledSuccessorCatalog *(*compiled)(),
    std::function<bool(const MigrationProgress &)> cancel,
    std::function<void(MigrationResult)> completion,
    std::function<void(SuccessorMeterReading)> at_before_commit,
    std::function<void()> after_commit) {
    auto state = std::make_shared<RequestState>();
    state->successor.emplace(
        SuccessorGuard{std::move(at_before_commit), std::move(after_commit), true});
    return MigrationExecution::enqueue_successor(writer, compiled, std::move(state),
                                                 std::move(cancel), std::move(completion));
}

} // namespace subathon::server
