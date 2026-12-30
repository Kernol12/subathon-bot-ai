// SPDX-License-Identifier: GPL-3.0-or-later
#include "live_clock_store.hpp"
#include "program.hpp"
#include "restore.hpp"
#include "setup_sections.hpp"
#include "sqlite_catalog_inspection.hpp"
#include "sqlite_connection.hpp"
#include "sqlite_successor_catalog.hpp"

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <QSqlRecord>
#include <cerrno>
#include <sodium.h>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <sys/stat.h>

namespace subathon::server::program {
namespace {
struct Arguments {
    QString file, database;
    std::string installation;
    QString runtime;
};

using Values = QMap<QString, QString>;
std::optional<Values> read_values(const QStringList &args) {
    if (args.size() != 8 && args.size() != 10)
        return {};
    Values values;
    for (qsizetype i = 0; i < args.size(); i += 2) {
        const auto &value = args[i + 1];
        if (value.isEmpty() || value.contains(QChar::Null) || value.startsWith("--"))
            return {};
        values.insert(args[i], value);
    }
    if (args.size() == 10 && !values.contains("--credential-key"))
        return {};
    return values;
}

std::optional<Arguments> parse(const Values &values) {
    const auto file = values.value("--configuration");
    const QFileInfo db(values.value("--database"));
    const QFileInfo runtime(values.value("--runtime-directory"));
    const auto id = values.value("--installation").toStdString();
    if (file.isEmpty() || id.empty() || id.size() > AccountSessionStoreLimits{}.reference_bytes ||
        db.fileName().isEmpty() || db.filePath() == ":memory:" || !db.dir().exists() ||
        (db.exists() && (!db.isFile() || db == QFileInfo(file))) || !runtime.isDir() ||
        !runtime.isWritable())
        return {};
    return Arguments{file, db.absoluteFilePath(), id, runtime.absoluteFilePath()};
}

// storage-007-restore-v1 §1: what the folder alone refuses, before anything is opened.
const char *refused_folder(const QString &database) {
    if (database.isEmpty())
        return nullptr;
    const QFileInfo store(database);
    switch (restore_folder(database).kind) {
    case RestoreFolder::Kind::unfinished:
        return restore_unfinished;
    case RestoreFolder::Kind::restored: // Nothing is ever created there.
        return store.isFile() && store.size() > 0 ? nullptr : restore_wrong_folder;
    case RestoreFolder::Kind::ordinary:
        break;
    }
    return nullptr;
}

// §6: why this store is not served. Null: it has never been restored, or its decision is proved.
// `waits`: nobody has decided yet, so a restricted start may serve it.
const char *refused_restore(const SqliteWorkSession &session, const RestoreFolder &folder,
                            const std::string &installation, bool &waits) {
    const auto newest = newest_restore(session);
    if (folder.kind == RestoreFolder::Kind::ordinary && !newest)
        return nullptr;
    const auto stored = SqliteAccountSessionUnit(session, {}).read_installation(installation);
    if (folder.kind != RestoreFolder::Kind::restored || !newest ||
        newest->restore_ref != folder.restore_ref || newest->contradicts_itself() ||
        !std::holds_alternative<StoredInstallationFacts>(stored))
        return restore_wrong_folder;
    waits = !newest->decided;
    return restore_decided(session, folder.restore_ref) ? nullptr : restore_waiting;
}

// storage-008-upgrade-v1: a store that this program proves to be of another version.
struct OtherVersion {
    const char *line; // It names no path.
    MigrationReason reason;
};

// Whether the main file is the whole store, without WAL frames. Absent: there is any journal, the
// main file is empty, or a file is unsafe or cannot be judged.
std::optional<bool> stands_alone(const QByteArray &store) {
    bool alone = true;
    for (const std::string_view end : {"", "-journal", "-wal", "-shm"}) {
        struct stat info{};
        if (::lstat((store + end.data()).constData(), &info) != 0) {
            if (errno != ENOENT || end.empty())
                return {};
            continue;
        }
        if (!S_ISREG(info.st_mode) || end == "-journal" || (end.empty() && info.st_size == 0))
            return {};
        if (end == "-wal" && info.st_size != 0)
            alone = false;
    }
    return alone;
}

// Inside the read transaction of other_version(), within the sealed allowance of one session. It
// throws or returns nothing if the version is ours or nothing is proved.
std::optional<OtherVersion> proved_version(detail::Connection &db,
                                           const detail::CompiledSuccessorCatalog &catalog) {
    auto left = catalog.allowance;
    const auto need = [](bool passed, MigrationReason otherwise) {
        if (!passed)
            throw MigrationFailure(otherwise);
    };
    const auto read = [&](const QString &sql) {
        need(detail::consume(left.statements, 1) &&
                 sql.toUtf8().size() <= left.statement_utf8_bytes,
             MigrationReason::resource_limit);
        QSqlQuery query(db.database());
        query.setForwardOnly(true);
        need(query.exec(sql), MigrationReason::inspection_failed);
        SqlRows rows;
        const int columns = query.record().count();
        while (query.next()) {
            need(detail::consume(left.result_rows, 1), MigrationReason::resource_limit);
            SqlRow row;
            for (int column = 0; column < columns; ++column) {
                row.append(query.value(column));
                need(detail::consume_value(left.result_value_bytes, row.back()),
                     MigrationReason::resource_limit);
            }
            rows.append(std::move(row));
        }
        need(!query.lastError().isValid(), MigrationReason::inspection_failed);
        return rows;
    };
    const auto newest = read("SELECT version FROM main.subathon_migration_history ORDER BY version "
                             "DESC LIMIT 1");
    if (newest.size() != 1 || !detail::integer_value(newest[0][0]))
        return {};
    const auto found = newest[0][0].toLongLong();
    const auto ours = catalog.manifest.steps.size();
    if (found == ours)
        return {};
    try {
        const auto proved = detail::inspect_store(
            catalog.manifest, catalog.hashes,
            [&](detail::ClockProbeQuery, const auto &sql) { return read(sql); });
        if (proved == found && found > 0 && found < ours)
            return OtherVersion{"This database needs its matching older server.",
                                MigrationReason::feature_not_implemented};
    } catch (const MigrationFailure &failure) {
        // The first row beyond ours is well formed, and every row before it is ours.
        if (failure.reason() == MigrationReason::unsupported_version && found > ours)
            return OtherVersion{"This database needs a newer server.", failure.reason()};
    }
    return {};
}

// Under the store lock and before the writer opens the store. It never writes to the database or
// its WAL and creates neither: the ordinary read, which could create a WAL, needs one with frames.
// Its connection is closed when it returns. Without a result, also if nothing could be read, the
// start goes on with all its own checks.
std::optional<OtherVersion> other_version(const QString &database) {
    const auto path = QFileInfo(database).canonicalFilePath();
    const auto *catalog =
        std::get_if<detail::CompiledSuccessorCatalog>(&detail::compiled_successor_catalog());
    const auto store = QFile::encodeName(path);
    const auto alone = stands_alone(store);
    if (!catalog || !alone)
        return {};
    detail::Connection db;
    if (!(*alone ? db.open_immutable(path) : db.open(path, true)))
        return {};
    for (const auto &[setting, value] : // MEMORY is 2.
         {std::pair{"PRAGMA query_only", 1},
          {"PRAGMA trusted_schema", 0},
          {"PRAGMA temp_store", 2}})
        if (detail::control(db, QString("%1=%2").arg(setting).arg(value)) != StorageError::none ||
            !detail::pragma_equals(db, setting, value))
            return {};
    if (detail::control(db, "BEGIN DEFERRED") != StorageError::none)
        return {};
    std::optional<OtherVersion> other;
    try {
        other = proved_version(db, *catalog);
    } catch (...) { // Nothing is proved.
    }
    if (detail::control(db, "ROLLBACK") != StorageError::none)
        return {};
    db.close();
    // An immutable read sees no WAL that has appeared meanwhile.
    if (*alone && stands_alone(store) != alone)
        return {};
    return other;
}

std::string fresh_ref() {
    std::string ref(32, '\0');
    randombytes_buf(ref.data(), ref.size());
    return ref;
}

bool committed(const SqliteWorkResult &work) {
    return work.transaction == TransactionOutcome::committed && work.error == WorkError::none &&
           work.value.has_value();
}

bool retained(const SqliteWorkSession &session, const ServerFileConfiguration &file) {
    SqliteRetainedContextStore store(session);
    auto matches = [&](const std::string &ref, const QByteArray &bytes) {
        auto doc = store.find({RetainedKind::configuration, ref});
        return doc && !doc->configuration && doc->document == bytes;
    };
    return matches(file.configuration_ref, file.rules_document) &&
           matches(file.file_ref, file.file_document);
}
} // namespace

void Program::start(QStringList arguments, std::function<void(Startup)> done) {
    if (started_ || stopping_)
        return done({});
    started_ = true;
    completion_ = std::move(done);
    const auto values = read_values(arguments);
    if (values) {
        if (const auto *line = refused_folder(values->value("--database"))) {
            startup_.operator_reason = line; // main.cpp adds store.refused.
            return finish(Status::store_refused);
        }
    }
    auto args = values ? parse(*values) : std::nullopt;
    if (!args)
        return finish(Status::invalid_arguments);
    auto resolved = read_server_file(args->file);
    if (auto *error = std::get_if<ServerFileUnresolved>(&resolved)) {
        startup_.file_error = error->refusal;
        startup_.file_fault = server_file_fault(*error);
        return finish(Status::invalid_file);
    }
    file_.emplace(std::get<ServerFileConfiguration>(std::move(resolved)));
    database_ = args->database;
    installation_ = std::move(args->installation);
    runtime_ = args->runtime;
    if (sodium_init() < 0)
        return finish(Status::unavailable);
    open_store(false);
}

void Program::open_store(bool verifying) {
    // #1872: another server or a pre-upgrade backup may hold the store. A fresh store opens twice
    // under one lock.
    if (!verifying) {
        const auto lock = store_lock_.acquire(database_);
        if (lock != StoreLockResult::taken) {
            qCritical("%s", store_lock_refusal(lock)); // main.cpp adds store.refused.
            return finish(Status::store_refused);
        }
    }
    // Every refusal from here to bind() means that this folder does not hold its restored copy.
    const bool restored = restore_folder(database_).kind == RestoreFolder::Kind::restored;
    if (restored)
        startup_.operator_reason = restore_wrong_folder;
    if (const auto other = verifying ? std::optional<OtherVersion>() : other_version(database_)) {
        startup_.transaction = TransactionOutcome::rolled_back;
        startup_.reason = other->reason;
        if (!restored)
            startup_.operator_reason = other->line; // main.cpp adds store.refused.
        return finish(Status::store_refused);
    }
    if (writer_.open(database_, limits_) != StorageError::none)
        return finish(Status::store_refused);

    auto completed = [this, verifying](MigrationResult result) {
        // The fresh-store fence still owns the writer through this callback.
        QMetaObject::invokeMethod(
            &writer_,
            [this, verifying, result = std::move(result)]() mutable {
                migrated(std::move(result), verifying);
            },
            Qt::QueuedConnection);
    };
    // The sealed entry verifies at N. If the path now points at an empty store,
    // cancel and roll back before the first migration step instead of creating it again.
    // Nothing is created in the folder of a restored copy either.
    auto cancel = [keep = verifying || restored](const MigrationProgress &progress) {
        return keep && progress.checkpoint == MigrationCheckpoint::before_statement;
    };
    const auto admission = !verifying && fresh_store_
                               ? fresh_store_(writer_, completed)
                               : detail::enqueue_fresh_store(writer_, cancel, completed);
    if (admission.error != StorageError::none) {
        startup_.reason = admission.reason;
        finish(Status::store_refused);
    }
}

void Program::migrated(MigrationResult result, bool verifying) {
    startup_.transaction = result.work.transaction;
    startup_.reason = result.reason;
    if (stopping_ || !committed(result.work) || result.reason != MigrationReason::none ||
        !result.report)
        return finish(Status::store_refused);
    const auto &catalog =
        std::get<detail::CompiledSuccessorCatalog>(detail::compiled_successor_catalog());
    const auto target = catalog.manifest.steps.size();
    const auto &report = *result.report;
    if (report.state != CatalogState::current || report.version != target ||
        report.target_version != target ||
        (report.applied != 0 && (verifying || report.applied != target))) {
        startup_.reason = MigrationReason::catalog_mismatch;
        return finish(Status::store_refused);
    }
    if (verifying)
        return bind(true);
    startup_.report = report;
    if (!report.applied)
        return bind(false);

    // A successful fresh application closed the connection.
    open_store(true);
}

void Program::bind(bool fresh) {
    bool bound = false, waits = false;
    const auto folder = restore_folder(database_);
    auto status = Status::store_refused;
    std::optional<ServerFileConfiguration> effective;
    BackupSettings backups;
    auto work = writer_.run_idle_owner_work([&](SqliteWorkContext context) -> QVariant {
        auto session = context.begin();
        const auto *line = refused_restore(session, folder, installation_, waits);
        if (line && !(waits && restricted_)) {
            startup_.operator_reason = line;
            return {};
        }
        AccountSessionReadScope scope;
        randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
        SqliteAccountSessionUnit accounts(session, scope);
        // A previous process may have stopped after migration but before this commit.
        // Never seed an identity on that restart, even if the installation table is empty.
        if (fresh && accounts.insert_installation({{installation_, fresh_ref()}, fresh_ref()}) !=
                         LifecycleWriteResult::staged)
            return {};
        const auto identity = accounts.read_installation(installation_);
        if (auto *failure = std::get_if<AccountSessionReadFailure>(&identity)) {
            if (!fresh && *failure == AccountSessionReadFailure::missing)
                status = Status::installation_missing;
        } else if (const auto saved = read_saved_sections(session, installation_)) {
            // #1682, #1774, #1834, #1817: a damaged section keeps store_refused. Sound sections
            // that do not fit the file are the file's fault.
            auto applied =
                apply_saved_sections(*file_, saved->timer.document, saved->rules.document,
                                     saved->milestones.document, saved->streamelements.document);
            if (auto *unfit = std::get_if<SavedSectionsUnfit>(&applied)) {
                status = Status::invalid_file;
                startup_.file_error = unfit->fault.refusal;
                startup_.file_fault =
                    std::string(unfit->section) + ": " + server_file_fault(unfit->fault);
            } else if (auto *file = std::get_if<ServerFileConfiguration>(&applied)) {
                status = Status::ready;
                effective.emplace(std::move(*file));
                backups = saved->backups;
            }
        }
        if (effective) {
            if (auto head = SqliteApplicationBundleStore(session).read_state()) {
                if (auto mismatch = server_file_policy_check(*effective, head->configuration_ref)) {
                    status = Status::configuration_changed;
                    startup_.operator_reason = mismatch->reason_ref;
                    startup_.message_id = "configuration.changed_after_start";
                } else {
                    bound = retained(session, *effective);
                }
            } else if (effective->milestones.targets.size() > 64) {
                // #1781: a new event cannot start with more. A started one goes on as before.
                status = Status::invalid_file;
                startup_.file_error = ServerFileRefusal::resource_limit;
                startup_.file_fault = "resource_limit at milestones.targets, at most 64 milestones";
            }
        }
        // #1877: a clock that the review cannot show keeps the line of open_store().
        if (waits && status == Status::ready &&
            detail::LiveClockStore::saved(session, installation_, effective->timer.timer_ref,
                                          {effective->configuration_ref, effective->timer.config})
                    .has_value() != bound)
            return {};
        session.commit();
        return 1;
    });
    if (!committed(work))
        return finish(Status::store_refused);
    if (status != Status::ready)
        return finish(status);
    file_.emplace(std::move(*effective));
    backups_ = backups;
    startup_.operator_reason.clear(); // The line of open_store() for a restored copy.
    if (waits)
        return restricted_(
            Waiting{installation_, folder.restore_ref, *file_, writer_,
                    [this](std::function<void()> drained) { stop(std::move(drained)); }, runtime_,
                    database_},
            [this](bool proceed) {
                finish(!proceed    ? Status::unavailable
                       : stopping_ ? Status::stopped
                                   : Status::restricted);
            });
    // #1467 (Q4 = B): the production entry activates the Host before clock entry.
    if (auto activate = std::exchange(activate_, {}))
        return activate(Bound{installation_, runtime_, *file_, writer_,
                              [this](std::function<void()> drained) { stop(std::move(drained)); },
                              *this, database_},
                        [this, bound](bool proceed) {
                            if (!proceed)
                                return finish(Status::unavailable);
                            if (stopping_)
                                return finish(Status::stopped);
                            enter(bound);
                        });
    enter(bound);
}

void Program::enter(bool bound) {
    bound_ = bound;
    clock_ = std::make_unique<detail::LiveClock>(
        writer_,
        detail::LiveClockPorts{sampler_, entropy_, scheduler_,
                               [this](const std::string &ref) { return live_config(ref); }});
    clock_->enter();
    await_entry();
}
} // namespace subathon::server::program
