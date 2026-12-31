// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/sqlite_writer.hpp>

#include "contribution_review_writer_access.hpp"
#include "intake_recovery_writer_access.hpp"
#include "keyed_recovery_writer_access.hpp"
#include "sqlite_connection.hpp"
#include "sqlite_guarded_projection.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_successor_catalog.hpp"
#include "sqlite_v22_catalog.hpp"
#include "sqlite_v23_rebuild.hpp"
#include "v23_executor/step_data.hpp"
#include <subathon/server/testing/sqlite_writer_work_faults.hpp>

#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QThread>
#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace subathon::server {
namespace detail {
bool allowed_governing_sql(QStringView sql);
}
namespace {
using detail::allowed_governing_sql;
using detail::ClockStatementLedger;
using detail::Connection;
using detail::consume;
using detail::consume_value;
using detail::control;
using detail::pragma_equals;
using detail::sql_error;

std::mutex writer_lease_mutex;
QSet<QString> writer_leases;
// Canonical paths whose writer ended in a latching outcome (sqlite-writer-v1 corrections 2, 6
// and 8): an uncertain work outcome, an old batch whose rollback is not established, or an
// uncertain v23 rebuild. A latched lease is never released in this process, and open() of
// that path returns restart_required. Only a process restart clears it.
QSet<QString> latched_leases;

// Existing files resolve symlinks; a new file resolves its existing parent first.
QString canonical_file(const QString &path) {
    const QFileInfo file(path);
    const QString existing = file.canonicalFilePath();
    if (!existing.isEmpty())
        return existing;
    const QString parent = file.dir().canonicalPath();
    return parent.isEmpty() ? QString{} : QDir(parent).filePath(file.fileName());
}

// C9: the writer needs SQLite 3.43.0 or later (octet_length in the C3 guards). The
// version comes from a private in-memory connection of the same QSQLITE driver, so a
// refusal touches no store file, sidecar or lease. Tests may raise the floor.
std::mutex sqlite_floor_mutex;
std::optional<detail::SqliteVersion> sqlite_floor_override;

bool sqlite_meets_floor() {
    detail::SqliteVersion floor{3, 43, 0};
    {
        const std::lock_guard lock(sqlite_floor_mutex);
        if (sqlite_floor_override)
            floor = *sqlite_floor_override;
    }
    Connection probe;
    if (!probe.open(":memory:", false))
        return false;
    QString version;
    {
        QSqlQuery query(probe.database());
        if (!query.exec("SELECT sqlite_version()") || !query.next())
            return false;
        version = query.value(0).toString();
    }
    const auto parts = version.split('.');
    if (parts.size() != 3)
        return false;
    int number[3]{};
    for (int i = 0; i < 3; ++i) {
        bool ok = false;
        number[i] = parts[i].toInt(&ok);
        if (!ok || number[i] < 0)
            return false;
    }
    return std::tie(number[0], number[1], number[2]) >=
           std::tie(floor.major, floor.minor, floor.patch);
}

// open()'s lease check: a latched path refuses before a held one.
StorageError take_writer_lease(const QString &path) {
    const std::lock_guard lock(writer_lease_mutex);
    if (latched_leases.contains(path))
        return StorageError::restart_required;
    if (writer_leases.contains(path))
        return StorageError::writer_already_open;
    writer_leases.insert(path);
    return StorageError::none;
}

// Called before the close that ends a latching outcome; the lease stays held after it.
// The recording must never leave the path unmarked (V1170I-5): noexcept turns any throw
// from the lock or the insert into std::terminate, so the process cannot continue unlatched.
// Allocation failure cannot be injected into QSet, so this is a code-review obligation.
void latch_writer_lease(const QString &path) noexcept {
    if (path.isEmpty())
        return;
    const std::lock_guard lock(writer_lease_mutex);
    latched_leases.insert(path);
}

// Every close, shutdown and destruction goes through here; a latched lease is kept.
void release_writer_lease(QString &path) {
    if (path.isEmpty())
        return;
    const std::lock_guard lock(writer_lease_mutex);
    if (!latched_leases.contains(path))
        writer_leases.remove(path);
    path.clear();
}

bool allowed_writer_sql(const QString &sql) {
    if (sql.contains(';'))
        return false;
    static const QRegularExpression command("^\\s*([A-Za-z]+)\\b");
    const auto match = command.match(sql);
    if (!match.hasMatch())
        return false;
    const QString verb = match.captured(1).toUpper();
    if (verb == "PRAGMA") {
        static const QRegularExpression diagnostic(
            "^\\s*PRAGMA\\s+(journal_mode|synchronous|foreign_keys|busy_timeout)\\s*$",
            QRegularExpression::CaseInsensitiveOption);
        return diagnostic.match(sql).hasMatch();
    }
    return verb == "SELECT" || verb == "WITH" || verb == "INSERT" || verb == "UPDATE" ||
           verb == "DELETE" || verb == "REPLACE" || verb == "CREATE" || verb == "DROP" ||
           verb == "ALTER";
}

// The recognized schema has no indirect path to either reserved table. Scan
// only the outer command and target, leaving the rest of SQL grammar to QSQLITE.
class WriterSqlTokens {
  public:
    explicit WriterSqlTokens(QStringView sql) : sql_(sql) { next(); }

    bool keyword(QLatin1StringView word) const { return name_ && quote_.isNull() && matches(word); }

    bool matches(QLatin1StringView word) const {
        if (!name_ || text_.size() != word.size())
            return false;
        for (qsizetype i = 0; i < text_.size(); ++i) {
            auto ch = text_[i].unicode();
            if (ch >= 'A' && ch <= 'Z')
                ch += 'a' - 'A';
            if (ch != word[i].unicode())
                return false;
        }
        return true;
    }

    bool name() const { return name_; }
    bool at_end() const { return !name_ && text_.isEmpty(); }

    bool take(QLatin1StringView word) {
        if (!keyword(word))
            return false;
        next();
        return true;
    }

    bool take(QChar punctuation) {
        if (name_ || text_.size() != 1 || text_.front() != punctuation)
            return false;
        next();
        return true;
    }

    bool group() {
        if (!take(u'('))
            return false;
        qsizetype depth = 1;
        while (!at_end()) {
            if (take(u')')) {
                if (--depth == 0)
                    return true;
            } else if (take(u'(')) {
                ++depth;
            } else {
                next();
            }
        }
        return false;
    }

    void next() {
        text_ = {};
        name_ = false;
        quote_ = {};
        for (;;) {
            if (sql_.isEmpty())
                return;
            const auto ch = sql_.front();
            if (starts_whitespace(ch)) {
                // SQLite accepts VT only after another character started the whitespace run.
                qsizetype width = 1;
                while (width < sql_.size() &&
                       (starts_whitespace(sql_[width]) || sql_[width] == u'\v'))
                    ++width;
                sql_.slice(width);
            } else if (ch == QChar::ByteOrderMark) {
                sql_.slice(1);
            } else if (sql_.startsWith(u"--")) {
                const auto end = sql_.indexOf(u'\n');
                sql_ = end < 0 ? QStringView{} : sql_.sliced(end + 1);
            } else if (sql_.size() > 2 && sql_.startsWith(u"/*")) {
                const auto end = sql_.indexOf(u"*/", 2);
                sql_ = end < 0 ? QStringView{} : sql_.sliced(end + 2);
            } else {
                break;
            }
        }

        const auto ch = sql_.front();
        if (ch == u'\'' || ch == u'"' || ch == u'`' || ch == u'[') {
            quote_ = ch;
            const QChar closing = ch == u'[' ? QChar(u']') : ch;
            qsizetype end = 1;
            while ((end = sql_.indexOf(closing, end)) >= 0) {
                if (ch == u'[' || end + 1 == sql_.size() || sql_[end + 1] != closing) {
                    text_ = sql_.sliced(1, end - 1);
                    sql_.slice(end + 1);
                    name_ = true;
                    return;
                }
                end += 2;
            }
            text_ = sql_.first(1);
            sql_ = {};
            return;
        }

        qsizetype width = 1;
        name_ = identifier_character(ch) && ch != u'$' && !(ch >= u'0' && ch <= u'9');
        if (name_) {
            while (width < sql_.size() && identifier_character(sql_[width]))
                ++width;
        }
        text_ = sql_.first(width);
        sql_.slice(width);
    }

  private:
    static bool starts_whitespace(QChar ch) {
        return ch == u' ' || ch == u'\t' || ch == u'\n' || ch == u'\r' || ch == u'\f';
    }

    static bool identifier_character(QChar ch) {
        const auto value = ch.unicode();
        return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
               (value >= '0' && value <= '9') || value == '_' || value == '$' || value >= 0x80;
    }

    QStringView sql_;
    QStringView text_;
    QChar quote_;
    bool name_{false};
};

bool skip_writer_ctes(WriterSqlTokens &tokens) {
    using namespace Qt::Literals::StringLiterals;
    tokens.take("recursive"_L1);
    do {
        if (!tokens.name())
            return false;
        tokens.next();
        if (!tokens.take("as"_L1) && (!tokens.group() || !tokens.take("as"_L1)))
            return false;
        if (tokens.take("not"_L1)) {
            if (!tokens.take("materialized"_L1))
                return false;
        } else {
            tokens.take("materialized"_L1);
        }
        if (!tokens.group())
            return false;
    } while (tokens.take(u','));
    return true;
}

enum class MutationVerb { insert, replace, update, erase };

std::optional<MutationVerb> take_mutation_verb(WriterSqlTokens &tokens) {
    using namespace Qt::Literals::StringLiterals;
    if (tokens.take("insert"_L1))
        return MutationVerb::insert;
    if (tokens.take("replace"_L1))
        return MutationVerb::replace;
    if (tokens.take("update"_L1))
        return MutationVerb::update;
    if (tokens.take("delete"_L1))
        return MutationVerb::erase;
    return std::nullopt;
}

bool valid_target_continuation(WriterSqlTokens &tokens, MutationVerb verb) {
    using namespace Qt::Literals::StringLiterals;
    if (tokens.take("as"_L1)) {
        if (!tokens.name())
            return false;
        tokens.next();
    }

    if (verb == MutationVerb::insert || verb == MutationVerb::replace) {
        if (tokens.take(u'(')) {
            do {
                if (!tokens.name())
                    return false;
                tokens.next();
            } while (tokens.take(u','));
            if (!tokens.take(u')'))
                return false;
        }
        if (tokens.take("default"_L1))
            return tokens.keyword("values"_L1);
        return tokens.keyword("values"_L1) || tokens.keyword("select"_L1) ||
               tokens.keyword("with"_L1);
    }

    if (tokens.take("indexed"_L1)) {
        if (!tokens.take("by"_L1) || !tokens.name())
            return false;
        tokens.next();
    } else if (tokens.take("not"_L1) && !tokens.take("indexed"_L1)) {
        return false;
    }
    if (verb == MutationVerb::update)
        return tokens.keyword("set"_L1);
    return tokens.at_end() || tokens.keyword("where"_L1) || tokens.keyword("returning"_L1) ||
           tokens.keyword("order"_L1) || tokens.keyword("limit"_L1);
}
} // namespace

bool detail::allowed_governing_sql(QStringView sql) {
    using namespace Qt::Literals::StringLiterals;
    // Embedded NUL is outside the tokenized interface and may truncate driver SQL.
    if (sql.contains(u'\0'))
        return false;
    WriterSqlTokens tokens(sql);
    if (tokens.take("with"_L1) && !skip_writer_ctes(tokens))
        return false;
    if (tokens.keyword("select"_L1) || tokens.keyword("pragma"_L1))
        return true;

    const auto verb = take_mutation_verb(tokens);
    if (!verb)
        return false;
    if ((*verb == MutationVerb::insert || *verb == MutationVerb::update) && tokens.take("or"_L1)) {
        if (!tokens.take("rollback"_L1) && !tokens.take("abort"_L1) && !tokens.take("replace"_L1) &&
            !tokens.take("fail"_L1) && !tokens.take("ignore"_L1))
            return false;
    }
    switch (*verb) {
    case MutationVerb::insert:
    case MutationVerb::replace:
        if (!tokens.take("into"_L1))
            return false;
        break;
    case MutationVerb::erase:
        if (!tokens.take("from"_L1))
            return false;
        break;
    case MutationVerb::update:
        break;
    }

    if (!tokens.name())
        return false;
    const auto reserved = [&] {
        return tokens.matches("subathon_catalog"_L1) ||
               tokens.matches("subathon_migration_history"_L1);
    };
    const bool main_schema = tokens.matches("main"_L1);
    bool reserved_target = reserved();
    tokens.next();
    if (tokens.take(u'.')) {
        if (!tokens.name())
            return false;
        reserved_target = main_schema && reserved();
        tokens.next();
    }
    return !reserved_target && valid_target_continuation(tokens, *verb);
}

namespace {
bool valid_limits(const StorageLimits &limits) {
    return limits.pending_batches > 0 && limits.statements_per_batch > 0 &&
           limits.statement_utf8_bytes > 0 && limits.bound_value_bytes > 0 &&
           limits.result_rows > 0 && limits.result_value_bytes > 0;
}

// #1252: one open() limit plus its own increment field. Empty when the field is negative, above
// its cap, or the sum exceeds the qsizetype maximum (refused, never saturated).
std::optional<qsizetype> add_increment(qsizetype limit, qsizetype increment, qsizetype cap) {
    if (increment < 0 || increment > cap ||
        limit > std::numeric_limits<qsizetype>::max() - increment)
        return std::nullopt;
    return limit + increment;
}

// #1252: the limits of one keyed-recovery work, sized as the open() limits plus the increment,
// each counter with its own field (keyed_recovery_writer_access.hpp). Pending-work count and
// statement width stay at the open() limits. Empty when any field is refused.
std::optional<StorageLimits> keyed_recovery_limits(StorageLimits limits,
                                                   const detail::RecoveryWorkIncrement &increment) {
    const auto &caps = detail::recovery_work_increment_caps;
    const auto statements =
        add_increment(limits.statements_per_batch, increment.statements, caps.statements);
    const auto bound = add_increment(limits.bound_value_bytes, increment.bound_value_bytes,
                                     caps.bound_value_bytes);
    const auto rows = add_increment(limits.result_rows, increment.result_rows, caps.result_rows);
    const auto result = add_increment(limits.result_value_bytes, increment.result_value_bytes,
                                      caps.result_value_bytes);
    if (!statements || !bound || !rows || !result)
        return std::nullopt;
    limits.statements_per_batch = *statements;
    limits.bound_value_bytes = *bound;
    limits.result_rows = *rows;
    limits.result_value_bytes = *result;
    return limits;
}

bool valid_batch(const WriteBatch &batch, const StorageLimits &limits, bool governing) {
    if (batch.isEmpty() || batch.size() > limits.statements_per_batch)
        return false;
    qsizetype remaining = limits.bound_value_bytes;
    for (const auto &statement : batch) {
        if (detail::accounted_utf8_bytes(statement) > limits.statement_utf8_bytes ||
            (!allowed_writer_sql(statement.sql) ||
             (governing && !allowed_governing_sql(statement.sql))))
            return false;
        for (const auto &value : statement.bindings)
            if (!consume_value(remaining, value))
                return false;
    }
    return true;
}

// The data/size constructors copy backing storage, including fromRawData views.
// Keep null buffers distinct from non-null empty buffers and preserve QVariant types.
template <typename Buffer> Buffer owned_buffer(const Buffer &value) {
    return value.isNull() ? Buffer{} : Buffer(value.constData(), value.size());
}

WriteBatch owned_batch(const WriteBatch &batch) {
    WriteBatch owned = batch;
    for (auto &statement : owned) {
        statement.sql = owned_buffer(statement.sql);
        for (auto &value : statement.bindings) {
            if (value.isNull())
                continue;
            if (value.metaType().id() == QMetaType::QString)
                value = owned_buffer(value.toString());
            else if (value.metaType().id() == QMetaType::QByteArray)
                value = owned_buffer(value.toByteArray());
        }
    }
    return owned;
}

// STORAGE-025 T1 observation hook (test-only). Inert while no observer is set.
std::mutex guard_observer_mutex;
std::atomic_bool guard_observer_set{false};
detail::GuardObservationAccess::Observer guard_observer;

void observe_guarded(const SqlStatement &statement) {
    if (!guard_observer_set.load(std::memory_order_acquire))
        return;
    const std::lock_guard lock(guard_observer_mutex);
    if (guard_observer)
        guard_observer({statement.sql, statement.sql.toUtf8().size(),
                        detail::accounted_utf8_bytes(statement), statement.guard->entries});
}

bool is_type(const QVariant &type, const char *expected) {
    return type.metaType().id() == QMetaType::QString && type.toString() == expected;
}

// C5: charges one fetched guarded row as main would. A withheld TEXT or BLOB value costs
// 8 B plus its stored byte length, as a fetched one does; added companions cost nothing.
// Where main's own projection already withheld the value (an existing guard, 750.30),
// main's cell was NULL, so the withheld value costs 8 B like any NULL cell.
bool charge_row(qsizetype &remaining, const SqlRow &row, const detail::SqlGuard &guard) {
    const qsizetype main_cells = std::min<qsizetype>(row.size(), guard.main_cells);
    QList<qsizetype> withheld_length(main_cells, -1);
    for (const auto &g : guard.guarded) {
        if (g.value >= main_cells || g.type >= row.size() || g.length >= row.size())
            return false;
        const auto &value = row[g.value], &type = row[g.type], &length = row[g.length];
        if (g.existing || !value.isNull() || !(is_type(type, "text") || is_type(type, "blob")))
            continue;
        const auto id = length.metaType().id();
        if ((id != QMetaType::Int && id != QMetaType::LongLong) || length.toLongLong() < 0)
            return false; // C3 always reports a TEXT or BLOB length; never reached.
        withheld_length[g.value] = length.toLongLong();
    }
    for (qsizetype cell = 0; cell < main_cells; ++cell) {
        if (withheld_length[cell] < 0
                ? !consume_value(remaining, row[cell])
                : !consume(remaining, 8) || !consume(remaining, withheld_length[cell]))
            return false;
    }
    return true;
}

struct ReviewSqlAllowance {
    qsizetype binding_cells;
    qsizetype result_cells;
    qsizetype binding_documents{2 * 1024 * 1024};
    qsizetype result_documents{2 * 1024 * 1024};
};

struct RetainedAuthorityAllowance {
    qsizetype attempts{detail::retained_authority_attempts};
    qsizetype rows{detail::retained_authority_rows};
    ReviewSqlAllowance sql{attempts * 32, rows * 104, 0, detail::retained_authority_documents};
};

struct ClockPreflightAttempt {
    ClockStatementLedger &ledger;
    qsizetype sql_bytes;
    qsizetype binding_bytes;
};

// Rows/bytes are shared across the whole writer batch; the reader passes its own
// row limit. A query failure or exceeded bound never publishes partial rows.
ReadResult statement_result(Connection &connection, const SqlStatement &statement,
                            qsizetype &remaining_rows, qsizetype &remaining_bytes,
                            ReviewSqlAllowance *review = nullptr,
                            RetainedAuthorityAllowance *authority = nullptr,
                            std::optional<ClockPreflightAttempt> clock = {}) {
    QSqlQuery query(connection.database());
    if (clock) {
        auto &ledger = clock->ledger;
        if (clock->sql_bytes > std::numeric_limits<qsizetype>::max() - ledger.total_sql)
            return {StorageError::result_limit, {}};
        ++ledger.attempts;
        ledger.peak_sql = std::max(ledger.peak_sql, clock->sql_bytes);
        ledger.total_sql += clock->sql_bytes;
        ledger.bindings += statement.bindings.size();
        ledger.binding_bytes += clock->binding_bytes;
    }
    const auto *guard = statement.guard.get();
    if (guard)
        observe_guarded(statement);
    if (!query.prepare(statement.sql))
        return {sql_error(query.lastError()), {}};
    for (const auto &value : statement.bindings)
        query.addBindValue(value);
    if (!query.exec())
        return {sql_error(query.lastError()), {}};
    SqlRows rows;
    while (query.next()) {
        if ((authority && !consume(authority->rows, 1)) || !consume(remaining_rows, 1))
            return {StorageError::result_limit, {}};
        SqlRow row;
        const int columns = query.record().count();
        // C5: only main's cells count; companions the guard added are excluded.
        const qsizetype counted = guard ? std::min<qsizetype>(columns, guard->main_cells) : columns;
        if ((authority && !consume(authority->sql.result_cells, counted)) ||
            (review && !consume(review->result_cells, counted)))
            return {StorageError::result_limit, {}};
        const auto before = remaining_bytes;
        if (!guard) {
            // As on main: charge each value before keeping it; stop at the first over budget.
            for (int column = 0; column < columns; ++column) {
                QVariant value = query.value(column);
                if (!consume_value(remaining_bytes, value))
                    return {StorageError::result_limit, {}};
                row.append(std::move(value));
            }
        } else {
            // A guarded row needs its companions to charge a withheld value (C5).
            for (int column = 0; column < columns; ++column)
                row.append(query.value(column));
            if (!charge_row(remaining_bytes, row, *guard))
                return {StorageError::result_limit, {}};
        }
        const auto excess = std::max(qsizetype{}, before - remaining_bytes - 18240);
        if ((authority && !consume(authority->sql.result_documents, excess)) ||
            (review && !consume(review->result_documents, excess)))
            return {StorageError::result_limit, {}};
        rows.append(std::move(row));
        if (clock) {
            // The ordinary writer budgets bound rows and bytes. Each admitted
            // cell costs at least eight bytes, bounding the cumulative cells too.
            ++clock->ledger.rows;
            clock->ledger.cells += counted;
            clock->ledger.result_bytes += before - remaining_bytes;
        }
    }
    if (query.lastError().isValid())
        return {sql_error(query.lastError()), {}};
    return {StorageError::none, std::move(rows)};
}

// A recognized protected head is 22, 23 or a successor entry (contract r5 L5).
// Every such head uses the governing SQL policy; only head 22 satisfies
// consumers that require the exact v22 catalog.
struct CatalogMode {
    qint32 head{0};
    MigrationReason refusal{MigrationReason::none};
    bool governing() const { return head != 0; }
};

QString catalog_text(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

MigrationReason recognition_error(StorageError error) {
    switch (error) {
    case StorageError::busy:
        return MigrationReason::busy;
    case StorageError::result_limit:
        return MigrationReason::resource_limit;
    default:
        return MigrationReason::sql_failure;
    }
}

// Recognition's fixed allowance: {attempts, SQL bytes, rows, cells, value bytes}.
constexpr std::array<qsizetype, 5> recognition_allowance{12, 1322, 634, 7334, 693858};

// `charge` receives the consumed allowance, read only by the STORAGE-035 testing friend.
CatalogMode inspect_writer_catalog(Connection &connection, std::array<qsizetype, 5> &charge) {
    qsizetype attempts = recognition_allowance[0];
    qsizetype sql_bytes = recognition_allowance[1];
    qsizetype rows = recognition_allowance[2];
    qsizetype values = recognition_allowance[4];
    // Reuse the statement executor with an independent fixed allowance.
    ReviewSqlAllowance allowance{0, recognition_allowance[3]};
    const auto record = qScopeGuard([&] {
        const auto &a = recognition_allowance;
        charge = {a[0] - attempts, a[1] - sql_bytes, a[2] - rows, a[3] - allowance.result_cells,
                  a[4] - values};
    });
    try {
        const auto run = [&](const QString &sql) {
            const auto size = sql.toUtf8().size();
            if (size > 187 || !consume(attempts, 1) || !consume(sql_bytes, size))
                throw MigrationFailure(MigrationReason::resource_limit);
            auto result = statement_result(connection, {sql, {}}, rows, values, &allowance);
            if (result.error != StorageError::none)
                throw MigrationFailure(recognition_error(result.error));
            return result.rows;
        };
        // Format 2 (#738) goes straight to the full inspection below, where only an empty store
        // gives head 0. These filters leave the stores below v22 to their owners.
        const auto &list = detail::sqlite_successor_catalog();
        const bool inherited = list.catalog_format == 1;
        if (inherited) {
            if (run("SELECT 1 FROM main.sqlite_schema WHERE name='subathon_catalog' "
                    "AND type='table'").isEmpty() ||
                run("SELECT 1 FROM main.sqlite_schema WHERE name='subathon_migration_history' "
                    "AND type='table'").isEmpty())
                return {};

            const auto &identity = detail::sqlite_v22_catalog();
            const auto first = run("SELECT version,migration_id,content_sha256 FROM "
                                   "main.subathon_migration_history WHERE version=1 LIMIT 2");
            const auto first_digest = QByteArray::fromHex(QByteArray::fromStdString(
                std::string(identity.steps.front().content_sha256_hex)));
            if (first.size() != 1 || !detail::integer_value(first.front()[0]) ||
                first.front()[0].toLongLong() != 1 ||
                first.front()[1].metaType().id() != QMetaType::QString ||
                first.front()[1].toString() != catalog_text(identity.steps.front().id) ||
                first.front()[2].metaType().id() != QMetaType::QByteArray ||
                first.front()[2].toByteArray() != first_digest)
                return {};

            // 834.17 leaves catalogs below the v22 boundary with their existing
            // owner checks. Count at most 22 rows on the same open snapshot. The
            // exact v23 successor shares the v22 prefix and is recognized below.
            const auto count = run("SELECT count(*) FROM (SELECT 1 FROM "
                                   "main.subathon_migration_history LIMIT 22)");
            if (count.size() != 1 || count.front().size() != 1 ||
                !detail::integer_value(count.front()[0]))
                throw MigrationFailure(MigrationReason::inspection_failed);
            if (count.front()[0].toLongLong() < 22)
                return {};
        }
        // L4/L6: the successor literals are checked once per process, and only
        // where the expected chain below would use them.
        static const bool successor_literals = detail::check_successor_literals(list);
        if (!successor_literals)
            throw MigrationFailure(MigrationReason::invalid_manifest);

        // Sealed identities only: v22 step digests and projection, then the
        // v23 step digest and its witnessed projection, then each successor
        // entry's literal ID, digest and projection. Earlier heads have no
        // projection here and therefore cannot match.
        static const auto expected = [&list, inherited] {
            MigrationManifest manifest;
            manifest.catalog_format = list.catalog_format;
            QList<QByteArray> hashes;
            const auto hash = [](std::string_view hex) {
                return QByteArray::fromHex(QByteArray::fromStdString(std::string(hex)));
            };
            const auto object = [](const auto &sealed) {
                return CatalogObject{catalog_text(sealed.type), catalog_text(sealed.name),
                                     catalog_text(sealed.table_name),
                                     sealed.sql ? std::optional{catalog_text(*sealed.sql)}
                                                : std::nullopt};
            };
            if (inherited) {
                for (const auto &step : detail::sqlite_v22_catalog().steps) {
                    const auto version = static_cast<qint32>(manifest.steps.size() + 1);
                    manifest.steps.append({version, catalog_text(step.id), {}, {}});
                    manifest.supported_starting_versions.append(version);
                    hashes.append(hash(step.content_sha256_hex));
                }
                for (const auto &sealed : detail::sqlite_v22_projection())
                    manifest.steps.back().expected_schema.append(object(sealed));
                const auto &v23 = detail::sqlite_v23_step_data();
                manifest.steps.append({v23.version, catalog_text(v23.id), {}, {}});
                manifest.supported_starting_versions.append(v23.version);
                hashes.append(hash(v23.step_sha256_hex));
                for (const auto &sealed : v23.projection)
                    manifest.steps.back().expected_schema.append(object(sealed));
            }
            for (const auto &entry : list.entries) {
                manifest.steps.append({entry.version, catalog_text(entry.id), {}, {}});
                manifest.supported_starting_versions.append(entry.version);
                hashes.append(hash(entry.step_sha256_hex));
                for (const auto &sealed : entry.projection)
                    manifest.steps.back().expected_schema.append(object(sealed));
            }
            return std::pair{std::move(manifest), std::move(hashes)};
        }();
        const auto query = [&](detail::ClockProbeQuery, const QString &sql) { return run(sql); };
        const auto head = detail::inspect_store(expected.first, expected.second, query);
        if (inherited && head < 22)
            return {};
        return {head, MigrationReason::none};
    } catch (const MigrationFailure &error) {
        return {0, error.reason()};
    }
}

template <typename Callback, typename... Arguments>
void complete(Callback &callback, Arguments &&...arguments) noexcept {
    try {
        callback(std::forward<Arguments>(arguments)...);
    } catch (...) {
        // The transaction result is already fixed; a caller exception cannot
        // unwind Qt dispatch, undo a commit or stop the remaining owned queue.
    }
}
} // namespace

namespace detail {
class CompiledMigrationSqlKey;

namespace {
enum class WorkPhase { not_started, active, committed, rolled_back, unknown };
}
enum class WorkControl { begin, commit, rollback };
struct WorkControlReply {
    StorageError error{StorageError::none};
    bool acknowledged{true};
};

// The executor alone keeps this state alive while its body runs. Public tickets
// are weak, and foreign calls inspect only immutable owner identity before return.
class SqliteWorkState final {
  public:
    SqliteWorkState(Connection &connection, StorageLimits limits,
                    std::function<WorkControlReply(WorkControl)> control,
                    std::function<void()> fail_close, qint32 verified_catalog_head,
                    std::optional<qint32> successor_head = std::nullopt)
        : owner_(QThread::currentThread()), connection_(&connection), control_(std::move(control)),
          fail_close_(std::move(fail_close)), limits_(limits),
          statements_left_(limits.statements_per_batch), bindings_left_(limits.bound_value_bytes),
          rows_left_(limits.result_rows), values_left_(limits.result_value_bytes),
          verified_catalog_head_(verified_catalog_head), successor_head_(successor_head),
          successor_next_(successor_head.value_or(0) + 1) {}

    bool on_owner() const noexcept { return QThread::currentThread() == owner_; }
    void require_live() const {
        if (!on_owner())
            throw SqliteWorkFailure(WorkError::wrong_thread);
        if (!valid_)
            throw SqliteWorkFailure(WorkError::stale_session);
    }
    void require_active() {
        require_live();
        if (phase_ != WorkPhase::active)
            fail(WorkError::session_closed);
    }
    qint32 verified_catalog_head() { require_active(); return verified_catalog_head_; }
    void verified_advance() { require_active(); verified_advance_ = true; }
    // Contradictory governed data: the writer's own SQL-failure path, so known
    // rollback settles {rolled_back, sql_failure} with no owner detail.
    [[noreturn]] void refuse_closure() {
        require_active();
        fail(WorkError::sql_failure);
    }
    // Governed counter exhaustion: the writer's own resource_limit path, known
    // rollback before any owner write.
    [[noreturn]] void refuse_limit() {
        require_active();
        fail(WorkError::resource_limit);
    }
#ifdef SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS
    // Acceptance-only W2–W4 writer variant: the storage error of the unit's
    // failed statement or control, whether its rollback was acknowledged, and
    // the connection it runs on. The ordinary writer object has neither.
    std::pair<StorageError, bool> settlement() const {
        require_live();
        return {failed_storage_, phase_ == WorkPhase::rolled_back};
    }
    const void *connection_identity() const {
        require_live();
        return connection_;
    }
#endif
    bool advanced() const { return verified_advance_ && phase_ == WorkPhase::committed; }

    // Successor sessions only (contract r5 §6): the admitted head, the drift and applied
    // flags read by the writer's disposition (§8), and the meter reading (A6).
    bool successor() const noexcept { return successor_head_.has_value(); }
    bool successor_applied() const noexcept { return successor_applied_; }
    bool successor_drift() const noexcept { return successor_drift_; }
    qint32 successor_head() {
        require_successor();
        return *successor_head_;
    }
    void mark_successor_drift() {
        require_successor();
        successor_drift_ = true;
    }
    void mark_successor_applied() {
        require_successor();
        successor_applied_ = true;
    }
    SuccessorMeterReading successor_reading() {
        require_successor();
        return {statements_left_, bindings_left_, rows_left_, values_left_,
                limits_.statement_utf8_bytes};
    }
    void begin() {
        require_live();
        if (begin_attempted_)
            fail(WorkError::protocol_error);
        begin_attempted_ = true;
        const auto reply = run_control(WorkControl::begin);
        if (!reply.acknowledged) {
            make_unknown();
            throw SqliteWorkFailure(WorkError::uncertain_outcome);
        }
        if (reply.error != StorageError::none) {
            remember(work_error(reply.error));
            throw SqliteWorkFailure(work_error(reply.error));
        }
        phase_ = WorkPhase::active;
    }
    void meter_review(bool row_unit) {
        require_active();
        const qsizetype ceiling = row_unit ? 512 : 768;
        statements_left_ = std::min(statements_left_, ceiling);
        rows_left_ = std::min(rows_left_, ceiling);
        bindings_left_ = std::min(bindings_left_, ceiling * 8448 + 2 * 1024 * 1024);
        values_left_ = std::min(values_left_, ceiling * 18240 + 2 * 1024 * 1024);
        review_.emplace(ReviewSqlAllowance{ceiling * 32, ceiling * 104});
    }

    StorageLimits intake_recovery_limits() {
        require_active();
        return limits_;
    }
    detail::IntakeRecoveryRemaining intake_recovery_remaining() {
        require_active();
        return {statements_left_, bindings_left_, rows_left_, values_left_};
    }

    detail::ReviewReadCost review_remaining() {
        require_active();
        return {statements_left_, rows_left_, review_->result_documents};
    }

    void preflight_result(qsizetype rows, qsizetype value_bytes) {
        require_active();
        if (rows < 0 || value_bytes < 0 || rows > rows_left_ || value_bytes > values_left_)
            fail(WorkError::result_limit);
    }

    void enter_retained_authority() {
        require_active();
        if (!review_ || in_retained_authority_)
            fail(WorkError::protocol_error);
        in_retained_authority_ = true;
    }
    void leave_retained_authority() noexcept { in_retained_authority_ = false; }

    SqlRows execute(const SqlStatement &statement, ClockStatementLedger *clock = nullptr) {
        return execute_metered(statement, clock, [&] {
            if (!allowed_writer_sql(statement.sql) ||
                (verified_catalog_head_ != 0 && !allowed_governing_sql(statement.sql)))
                fail(WorkError::invalid_statement);
        });
    }

  private:
    friend SqlRows execute_compiled_migration_sql(const CompiledMigrationSqlKey &,
                                                  const std::weak_ptr<SqliteWorkState> &ticket,
                                                  const QString &sql, const QString &compiled);
    friend SqlRows append_successor_history(const CompiledMigrationSqlKey &,
                                            const std::weak_ptr<SqliteWorkState> &ticket,
                                            qint32 ordinal);

    void require_successor() {
        require_active();
        if (!successor_head_)
            fail(WorkError::protocol_error);
    }

    template <typename CheckSql>
    SqlRows execute_metered(const SqlStatement &statement, ClockStatementLedger *clock,
                            CheckSql check_sql) {
        require_active();
        try {
            auto *authority = in_retained_authority_ ? &retained_authority_ : nullptr;
            if ((authority &&
                 (!consume(authority->attempts, 1) ||
                  !consume(authority->sql.binding_cells, statement.bindings.size()))) ||
                !consume(statements_left_, 1))
                fail(WorkError::resource_limit);
            // C5, 750.17: the guard's own SQL text is excluded from every width limit.
            const auto width = detail::accounted_utf8_bytes(statement);
            if (width > (review_ ? std::min(limits_.statement_utf8_bytes, qsizetype(65536))
                                 : limits_.statement_utf8_bytes) ||
                (review_ && !consume(review_->binding_cells, statement.bindings.size())))
                fail(WorkError::resource_limit);
            check_sql();
            const auto before = bindings_left_;
            for (const auto &value : statement.bindings) {
                if (!supported_value(value))
                    fail(WorkError::invalid_statement);
                if (!consume_value(bindings_left_, value))
                    fail(WorkError::resource_limit);
            }
            const auto excess = std::max(qsizetype{}, before - bindings_left_ - 8448);
            if ((authority && !consume(authority->sql.binding_documents, excess)) ||
                (review_ && !consume(review_->binding_documents, excess)))
                fail(WorkError::resource_limit);
            const auto snapshot = owned_batch({statement});
            const auto observation =
                clock ? std::optional{ClockPreflightAttempt{*clock, width, before - bindings_left_}}
                      : std::nullopt;
            auto result = statement_result(*connection_, snapshot.front(), rows_left_, values_left_,
                                           review_ ? &*review_ : nullptr, authority, observation);
            if (result.error != StorageError::none) {
                failed_storage_ = result.error;
                fail(work_error(result.error));
            }
            return std::move(result.rows);
        } catch (const SqliteWorkFailure &) {
            throw;
        } catch (...) {
            // A failure while validating/copying/fetching must not leave speculative
            // effects active even if trusted work catches its exception.
            fail(WorkError::work_exception);
        }
    }

  public:
    void commit() {
        require_active();
        const auto reply = run_control(WorkControl::commit);
        if (!reply.acknowledged) {
            make_unknown();
            throw SqliteWorkFailure(WorkError::uncertain_outcome);
        }
        if (reply.error != StorageError::none) {
            failed_storage_ = reply.error;
            fail(work_error(reply.error));
        }
        phase_ = WorkPhase::committed;
    }
    void rollback() {
        require_active();
        if (!rollback_active())
            throw SqliteWorkFailure(WorkError::uncertain_outcome);
    }
    WorkError cleanup() noexcept {
        if (!on_owner())
            return WorkError::wrong_thread;
        if (!valid_ || phase_ != WorkPhase::active)
            return WorkError::none;
        return rollback_active() ? WorkError::none : WorkError::uncertain_outcome;
    }
    SqliteWorkResult finish(bool body_exception, QVariant value) {
        const bool abandoned = phase_ == WorkPhase::active;
        if (abandoned)
            (void)rollback_active();
        WorkError error = first_error_;
        if (error == WorkError::none) {
            if (body_exception)
                error = WorkError::work_exception;
            else if (abandoned)
                error = WorkError::uncommitted;
            else if (phase_ == WorkPhase::rolled_back)
                error = WorkError::not_committed;
            else if (phase_ == WorkPhase::not_started)
                error = WorkError::missing_transaction;
        }
        SqliteWorkResult result{outcome(), error, std::nullopt};
        if (!body_exception && error == WorkError::none && phase_ == WorkPhase::committed)
            result.value = std::move(value);
        // Revoke before completion and before the next queued work can start.
        valid_ = false;
        connection_ = nullptr;
        control_ = {};
        fail_close_ = {};
        return result;
    }

  private:
    QThread *const owner_;
    Connection *connection_;
    std::function<WorkControlReply(WorkControl)> control_;
    std::function<void()> fail_close_;
    const StorageLimits limits_;
    qsizetype statements_left_, bindings_left_, rows_left_, values_left_;
    std::optional<ReviewSqlAllowance> review_;
    RetainedAuthorityAllowance retained_authority_;
    bool in_retained_authority_{};
    qint32 verified_catalog_head_;
    bool verified_advance_{};
    const std::optional<qint32> successor_head_;
    qint32 successor_next_;
    bool successor_applied_{};
    bool successor_drift_{};
    WorkPhase phase_{WorkPhase::not_started};
    WorkError first_error_{WorkError::none};
    StorageError failed_storage_{StorageError::none};
    bool valid_{true};
    bool begin_attempted_{false};

    static WorkError work_error(StorageError error) {
        if (error == StorageError::busy)
            return WorkError::busy;
        if (error == StorageError::result_limit)
            return WorkError::result_limit;
        return WorkError::sql_failure;
    }
    static bool supported_value(const QVariant &value) {
        // Use the same accepted types as the batch path, independently of a
        // work's remaining byte budget so type and limit errors stay distinct.
        qsizetype allowance = std::numeric_limits<qsizetype>::max();
        return consume_value(allowance, value);
    }
    void remember(WorkError error) noexcept {
        if (first_error_ == WorkError::none)
            first_error_ = error;
    }
    [[noreturn]] void fail(WorkError error) {
        remember(error);
        if (phase_ == WorkPhase::active && !rollback_active())
            error = WorkError::uncertain_outcome;
        throw SqliteWorkFailure(error);
    }
    WorkControlReply run_control(WorkControl operation) {
        try {
            return control_(operation);
        } catch (...) {
            // If control acknowledgement itself throws, its physical phase is
            // not proven. Fail closed rather than imply known rollback.
            make_unknown();
            throw SqliteWorkFailure(WorkError::uncertain_outcome);
        }
    }
    void make_unknown() noexcept {
        if (phase_ == WorkPhase::unknown)
            return;
        phase_ = WorkPhase::unknown;
        first_error_ = WorkError::uncertain_outcome;
        try {
            fail_close_();
        } catch (...) {
            // Connection close is best-effort under an exceptional runtime;
            // admission is already terminal and this capability stays revoked.
        }
    }
    bool rollback_active() noexcept {
        if (phase_ != WorkPhase::active)
            return true;
        try {
            const auto reply = run_control(WorkControl::rollback);
            if (reply.error == StorageError::none && reply.acknowledged) {
                phase_ = WorkPhase::rolled_back;
                return true;
            }
        } catch (...) {
            // run_control already recorded uncertainty; never repeat rollback.
        }
        make_unknown();
        return false;
    }
    TransactionOutcome outcome() const noexcept {
        switch (phase_) {
        case WorkPhase::committed:
            return TransactionOutcome::committed;
        case WorkPhase::rolled_back:
            return TransactionOutcome::rolled_back;
        case WorkPhase::unknown:
            return TransactionOutcome::outcome_unknown;
        default:
            return TransactionOutcome::not_started;
        }
    }
};
} // namespace detail

namespace {
std::shared_ptr<detail::SqliteWorkState>
live_work_state(const std::weak_ptr<detail::SqliteWorkState> &ticket) {
    auto state = ticket.lock();
    if (!state)
        throw SqliteWorkFailure(WorkError::stale_session);
    state->require_live();
    return state;
}
} // namespace

namespace detail {
// The executor presents its key, live ticket and sealed statement. No bindings.
SqlRows execute_compiled_migration_sql(const CompiledMigrationSqlKey &,
                                       const std::weak_ptr<SqliteWorkState> &ticket,
                                       const QString &sql, const QString &compiled) {
    auto state = live_work_state(ticket);
    return state->execute_metered({sql, {}}, nullptr, [&] {
        if (sql != compiled)
            state->fail(WorkError::invalid_statement);
    });
}

// A4 (V872-1): the metered history append of a successor session. Version, ID and digest come
// from the sealed leaf entry; the ordinal must be the next version above the admitted head.
// A fresh-store session (#1304 §8a FS5, admitted head 0) appends 1 ... N: v1-v22 from
// sqlite_v22_catalog(), v23 from sqlite_v23_step_data() and the entries from the leaf. In format 2
// every version is an entry.
// The ID is an SQLite string literal with every ' doubled; the text is concatenated, never
// rescanned by chained arg() calls. Ordinary SQL policy is not consulted and stays unchanged.
SqlRows append_successor_history(const CompiledMigrationSqlKey &,
                                 const std::weak_ptr<SqliteWorkState> &ticket, qint32 ordinal) {
    auto state = live_work_state(ticket);
    state->require_successor();
    const auto &v22 = sqlite_v22_catalog().steps;
    const auto &v23 = sqlite_v23_step_data();
    const auto &list = sqlite_successor_catalog();
    const qint32 inherited = list.catalog_format == 1 ? v23.version : 0;
    const qint32 first = *state->successor_head_ == 0 ? 1 : std::max(inherited, 1) + 1;
    if (ordinal != state->successor_next_ || ordinal < first ||
        ordinal - inherited > static_cast<qint32>(list.entries.size()))
        state->fail(WorkError::protocol_error);
    std::string_view literal_id, literal_digest;
    if (inherited != 0 && ordinal <= static_cast<qint32>(v22.size())) {
        const auto &step = v22[static_cast<std::size_t>(ordinal - 1)];
        literal_id = step.id;
        literal_digest = step.content_sha256_hex;
    } else if (ordinal == inherited) {
        literal_id = v23.id;
        literal_digest = v23.step_sha256_hex;
    } else {
        const auto &entry = list.entries[static_cast<std::size_t>(ordinal - inherited - 1)];
        literal_id = entry.id;
        literal_digest = entry.step_sha256_hex;
    }
    auto id = catalog_text(literal_id);
    id.replace(u'\'', QStringLiteral("''"));
    const QString sql = QStringLiteral("INSERT INTO main.subathon_migration_history"
                                       "(version,migration_id,content_sha256) VALUES (") +
                        QString::number(ordinal) + QStringLiteral(",'") + id +
                        QStringLiteral("',X'") + catalog_text(literal_digest) +
                        QStringLiteral("')");
    auto rows = state->execute_metered({sql, {}}, nullptr, [] {});
    ++state->successor_next_;
    return rows;
}
} // namespace detail

SqliteWorkSession SqliteWorkContext::begin() const {
    auto state = live_work_state(state_);
    state->begin();
    return SqliteWorkSession(state);
}
SqlRows SqliteWorkSession::execute(const SqlStatement &statement) const {
    return live_work_state(state_)->execute(statement);
}
void SqliteWorkSession::preflight_result(qsizetype rows, qsizetype value_bytes) const {
    live_work_state(state_)->preflight_result(rows, value_bytes);
}
SqlRows SqliteWorkSession::execute_clock_preflight(const SqlStatement &statement,
                                                    ClockStatementLedger &ledger) const {
    return live_work_state(state_)->execute(statement, &ledger);
}
void SqliteWorkSession::commit() const { live_work_state(state_)->commit(); }
void SqliteWorkSession::rollback() const { live_work_state(state_)->rollback(); }
WorkError SqliteWorkSession::cleanup() const noexcept {
    auto state = state_.lock();
    return state ? state->cleanup() : WorkError::none;
}

class SqliteWriter::Impl {
    friend class detail::V23RebuildAccess;
    friend class detail::ContributionReviewWriterAccess;
    friend class detail::IntakeRecoveryWriterAccess;
    friend class detail::CatalogWriterAccess;
    friend class detail::SuccessorAdvanceAccess;
    bool review_active_ = false;

  public:
    explicit Impl(SqliteWriter *writer) : writer_(writer), owner_(QThread::currentThread()) {}
    ~Impl() {
        Q_ASSERT(on_owner());
        close();
    }
    bool on_owner() const {
        return QThread::currentThread() == owner_ && writer_->thread() == owner_;
    }
    StorageError open(const QString &path, StorageLimits limits) {
        if (!on_owner())
            return StorageError::wrong_thread;
        if (stopping_)
            return StorageError::shutting_down;
        if (connection_.is_open())
            return StorageError::writer_already_open;
        if (path.isEmpty() || path == ":memory:" || !valid_limits(limits))
            return StorageError::invalid_options;
        if (!sqlite_meets_floor())
            return StorageError::open_failed;
        const QString canonical = canonical_file(path);
        if (canonical.isEmpty())
            return StorageError::open_failed;
        if (const auto leased = take_writer_lease(canonical); leased != StorageError::none)
            return leased;
        lease_ = canonical;
        if (!connection_.open(canonical, false) ||
            !pragma_equals(connection_, "PRAGMA journal_mode=WAL", QString("wal")) ||
            control(connection_, "PRAGMA synchronous=FULL") != StorageError::none ||
            control(connection_, "PRAGMA foreign_keys=ON") != StorageError::none ||
            !pragma_equals(connection_, "PRAGMA synchronous", 2) ||
            !pragma_equals(connection_, "PRAGMA foreign_keys", 1) ||
            !pragma_equals(connection_, "PRAGMA busy_timeout", 0)) {
            close();
            return StorageError::open_failed;
        }
        const auto begun = control(connection_, "BEGIN");
        recognition_charge_ = {};
        if (begun == StorageError::none) {
            catalog_ = inspect_writer_catalog(connection_, recognition_charge_);
            if (control(connection_, "ROLLBACK") != StorageError::none) {
                close();
                return StorageError::open_failed;
            }
        } else {
            catalog_ = {0, recognition_error(begun)};
        }
        limits_ = limits;
        return StorageError::none;
    }
    StorageError enqueue(const WriteBatch &batch, Completion completion) {
        if (!on_owner())
            return StorageError::wrong_thread;
        if (fenced())
            return StorageError::busy;
        if (stopping_)
            return StorageError::shutting_down;
        if (!connection_.is_open())
            return StorageError::not_open;
        if (catalog_.refusal != MigrationReason::none || !completion ||
            !valid_batch(batch, limits_, catalog_.governing()))
            return StorageError::invalid_batch;
        const auto outstanding = static_cast<qsizetype>(queue_.size()) + (active_ ? 1 : 0);
        if (outstanding >= limits_.pending_batches)
            return StorageError::queue_full;
        queue_.push_back({owned_batch(batch), std::move(completion), {}, {}});
        schedule();
        return StorageError::none;
    }
    // `increment` is set only by KeyedRecoveryWriterAccess::enqueue (#1252). Its check belongs to
    // the request validation, so a refused increment gives invalid_work before queue_full.
    StorageError enqueue_work(Work work, WorkCompletion completion, bool inspect = false,
                              detail::CatalogWriterAccess::DequeueCheck migration_check = {},
                              const detail::RecoveryWorkIncrement *increment = nullptr) {
        if (!on_owner())
            return StorageError::wrong_thread;
        if (fenced())
            return StorageError::busy;
        if (stopping_)
            return StorageError::shutting_down;
        if (!connection_.is_open())
            return StorageError::not_open;
        if ((!inspect && catalog_.refusal != MigrationReason::none) || !work || !completion)
            return StorageError::invalid_work;
        std::optional<StorageLimits> keyed_limits;
        if (increment) {
            keyed_limits = keyed_recovery_limits(limits_, *increment);
            if (!keyed_limits)
                return StorageError::invalid_work;
        }
        const auto outstanding = static_cast<qsizetype>(queue_.size()) + (active_ ? 1 : 0);
        if (outstanding >= limits_.pending_batches)
            return StorageError::queue_full;
        Pending pending{{}, {}, std::move(work), std::move(completion), std::move(migration_check)};
        pending.keyed_limits = keyed_limits;
        queue_.push_back(std::move(pending));
        schedule();
        return StorageError::none;
    }
    SqliteWorkResult run_idle_owner_work(const Work &work) {
        if (!on_owner())
            return {TransactionOutcome::not_started, WorkError::wrong_thread, {}};
        if (stopping_ || !connection_.is_open())
            return {TransactionOutcome::not_started, WorkError::writer_unavailable, {}};
        if (active_ || scheduled_ || !queue_.empty())
            return {TransactionOutcome::not_started, WorkError::busy, {}};
        if (!work)
            return {TransactionOutcome::not_started, WorkError::protocol_error, {}};
        if (catalog_.refusal != MigrationReason::none || fenced())
            return {TransactionOutcome::not_started, WorkError::protocol_error, {}};
        active_ = true;
        const auto finish = qScopeGuard([&] {
            active_ = false;
            if (!queue_.empty() || stopping_)
                schedule();
        });
        return execute_work(work);
    }
    StorageError inject_control_fault(testing::WorkControlFault fault) {
        if (!on_owner())
            return StorageError::wrong_thread;
        if (stopping_)
            return StorageError::shutting_down;
        if (!connection_.is_open())
            return StorageError::not_open;
        if (active_ || !queue_.empty() || control_fault_ ||
            (fault != testing::WorkControlFault::lose_next_commit_ack &&
             fault != testing::WorkControlFault::lose_next_rollback_ack &&
             fault != testing::WorkControlFault::lose_next_batch_rollback_ack))
            return StorageError::invalid_options;
        control_fault_ = fault;
        return StorageError::none;
    }
    StorageError shutdown(std::function<void()> completion) {
        if (!on_owner())
            return StorageError::wrong_thread;
        if (!completion)
            return StorageError::invalid_options;
        stopping_ = true;
        shutdown_completions_.push_back(std::move(completion));
        v23_generation_.reset();
        v23_reservation_.reset();
        schedule();
        return StorageError::none;
    }

  private:
    struct SuccessorFence {};
    struct Pending {
        WriteBatch batch;
        Completion completion;
        Work work;
        WorkCompletion work_completion;
        detail::CatalogWriterAccess::DequeueCheck migration_check{};
        // Private v23 maintenance. The pending entry owns the reservation, so
        // the fence stays closed until the job and its restoration finish.
        detail::V23OwnerJob v23_job{};
        std::shared_ptr<const detail::V23StoppedWriterLease::Reservation> v23_fence{};
        std::function<void()> v23_deliver{};
        // Successor advance (contract r5 §7): the pending entry owns the fence until it is
        // destroyed after its completion returns (F2), and records the admitted head and the
        // session allowance.
        std::shared_ptr<const SuccessorFence> successor_fence{};
        qint32 successor_head{};
        StorageLimits successor_limits{};
        // Keyed recovery work (#1252): the limits captured on admission. They size only this
        // entry's own SqliteWorkState; ordinary work keeps the open() limits.
        std::optional<StorageLimits> keyed_limits{};
    };
    // The fenced job's only view of the owned connection.
    class V23Port final : public detail::V23OwnerConnection {
      public:
        explicit V23Port(Impl &impl) : impl_(impl) {}
        ReadResult read(const QString &sql) override {
            if (!impl_.connection_.is_open())
                return {StorageError::sql_failure, {}};
            qsizetype rows = impl_.limits_.result_rows;
            qsizetype bytes = impl_.limits_.result_value_bytes;
            return statement_result(impl_.connection_, {sql, {}}, rows, bytes);
        }
        Control transaction(Transaction operation) override {
            if (!impl_.connection_.is_open())
                return {StorageError::sql_failure, true};
            const auto reply = impl_.work_control(
                operation == Transaction::begin    ? detail::WorkControl::begin
                : operation == Transaction::commit ? detail::WorkControl::commit
                                                   : detail::WorkControl::rollback);
            return {reply.error, reply.acknowledged};
        }
        QString path() const override { return impl_.lease_; }

      private:
        Impl &impl_;
    };
    SqliteWriter *writer_;
    QThread *const owner_;
    Connection connection_;
    QString lease_;
    StorageLimits limits_;
    CatalogMode catalog_;
    std::deque<Pending> queue_;
    std::vector<std::function<void()>> shutdown_completions_;
    bool stopping_{false};
    bool active_{false};
    bool scheduled_{false};
    std::optional<testing::WorkControlFault> control_fault_;
    std::shared_ptr<const detail::V23StoppedWriterLease::Generation> v23_generation_;
    std::weak_ptr<const detail::V23StoppedWriterLease::Reservation> v23_reservation_;
    // Separate from v23_reservation_: close() and shutdown() never clear it (F2).
    std::weak_ptr<const SuccessorFence> successor_fence_;
    std::array<qsizetype, 5> recognition_charge_{};

    bool fenced() const { return !v23_reservation_.expired() || !successor_fence_.expired(); }

    void close() {
        v23_generation_.reset();
        v23_reservation_.reset();
        connection_.close();
        catalog_ = {};
        release_writer_lease(lease_);
    }
    void schedule() {
        if (scheduled_ || active_)
            return;
        scheduled_ = true;
        QMetaObject::invokeMethod(writer_, [this] { dispatch(); }, Qt::QueuedConnection);
    }
    WriteResult execute(const WriteBatch &batch) {
        if (catalog_.refusal != MigrationReason::none)
            return {StorageError::invalid_batch, {}};
        if (!connection_.is_open())
            return {StorageError::sql_failure, {}};
        if (catalog_.governing() && !std::ranges::all_of(batch, [](const auto &statement) {
                return allowed_governing_sql(statement.sql);
            }))
            return {StorageError::invalid_batch, {}};
        auto error = control(connection_, "BEGIN IMMEDIATE");
        if (error != StorageError::none)
            return {error, {}};
        qsizetype rows = limits_.result_rows;
        qsizetype bytes = limits_.result_value_bytes;
        QList<SqlRows> results;
        for (const auto &statement : batch) {
            auto result = statement_result(connection_, statement, rows, bytes);
            if (result.error != StorageError::none) {
                error = result.error;
                break;
            }
            results.append(std::move(result.rows));
        }
        if (error == StorageError::none)
            error = control(connection_, "COMMIT");
        if (error != StorageError::none) {
            auto rolled_back = control(connection_, "ROLLBACK");
            // Test seam (sqlite_writer_work_faults.hpp): only an armed fault turns the
            // real successful ROLLBACK into one that is not established.
            if (rolled_back == StorageError::none && control_fault_ &&
                *control_fault_ == testing::WorkControlFault::lose_next_batch_rollback_ack) {
                control_fault_.reset();
                rolled_back = StorageError::sql_failure;
            }
            if (rolled_back != StorageError::none) {
                // Unknown transaction state cannot admit further writes. Already
                // admitted batches still receive an error through normal dispatch.
                // The path lease latches (sqlite-writer-v1 correction 3).
                stopping_ = true;
                latch_writer_lease(lease_);
                close();
            }
            return {error, {}};
        }
        return {StorageError::none, std::move(results)};
    }
    detail::WorkControlReply work_control(detail::WorkControl operation) {
        const QString sql = operation == detail::WorkControl::begin    ? "BEGIN IMMEDIATE"
                            : operation == detail::WorkControl::commit ? "COMMIT"
                                                                       : "ROLLBACK";
        const auto error = control(connection_, sql);
        if (error != StorageError::none)
            return {error, true};
        // The test seam sits after successful physical SQL but before its normal
        // acknowledgement reaches transaction-outcome classification. Old batch
        // controls never enter this path and cannot consume the pending fault.
        const bool lose_ack =
            control_fault_ &&
            ((operation == detail::WorkControl::commit &&
              *control_fault_ == testing::WorkControlFault::lose_next_commit_ack) ||
             (operation == detail::WorkControl::rollback &&
              *control_fault_ == testing::WorkControlFault::lose_next_rollback_ack));
        if (lose_ack)
            control_fault_.reset();
        return {StorageError::none, !lose_ack};
    }
    // The work's own meter is the successor allowance, a keyed work's captured limits (#1252)
    // or, for every other work, the open() limits.
    SqliteWorkResult execute_work(const Work &work, const Pending *successor = nullptr,
                                  const std::optional<StorageLimits> &keyed_limits = {}) {
        if (!connection_.is_open())
            return {TransactionOutcome::not_started, WorkError::writer_unavailable, std::nullopt};
        std::shared_ptr<detail::SqliteWorkState> state;
        try {
            state = std::make_shared<detail::SqliteWorkState>(
                connection_,
                successor ? successor->successor_limits : keyed_limits.value_or(limits_),
                [this](detail::WorkControl operation) { return work_control(operation); },
                // fail_close_: only make_unknown() calls it, for ordinary, successor and keyed work
                // alike, so every uncertain outcome latches the path lease (correction 6).
                [this] {
                    stopping_ = true;
                    latch_writer_lease(lease_);
                    close();
                },
                catalog_.head, successor ? std::optional{successor->successor_head} : std::nullopt);
        } catch (...) {
            // Nothing has begun (#1788): the unit ends like a body that throws before BEGIN, and
            // the writer stays healthy for the next item.
            return {TransactionOutcome::not_started, WorkError::work_exception, std::nullopt};
        }
        QVariant value;
        bool body_exception = false;
        try {
            value = work(SqliteWorkContext(state));
        } catch (...) {
            body_exception = true;
        }
        auto result = state->finish(body_exception, std::move(value));
        if (state->successor())
            settle_successor(*state, result);
        if (state->advanced()) {
            if (result.error == WorkError::none && result.value)
                catalog_ = {22, MigrationReason::none};
            else {
                stopping_ = true;
                close();
            }
        }
        return result;
    }
    // Contract r5 §8: the writer never holds a head that open-time recognition did not produce.
    // An outcome-unknown session has already stopped and closed through fail_close_.
    void settle_successor(const detail::SqliteWorkState &state, const SqliteWorkResult &result) {
        if (result.transaction == TransactionOutcome::committed) {
            if (result.error != WorkError::none || !result.value) {
                stopping_ = true;
                close();
            } else if (state.successor_applied()) {
                close(); // the owner reopens through the authenticated open()
            }
        } else if (result.transaction == TransactionOutcome::rolled_back &&
                   state.successor_drift()) {
            close(); // A3 drift: the reopen re-authenticates the changed file
        }
    }
    void dispatch() {
        Q_ASSERT(on_owner());
        scheduled_ = false;
        if (!queue_.empty()) {
            active_ = true;
            Pending pending = std::move(queue_.front());
            queue_.pop_front();
            if (pending.v23_job) {
                // A stop request or closed connection skips the job; its
                // completion then reports that the writer was unavailable.
                if (!stopping_ && connection_.is_open()) {
                    auto state = detail::V23OwnerState::retire;
                    try {
                        V23Port port(*this);
                        state = pending.v23_job(port);
                    } catch (...) {
                    }
                    // A latched retire does not start shutting down (correction 8): this
                    // object's own later open() reaches the lease check.
                    if (state == detail::V23OwnerState::committed_v23)
                        catalog_ = {23, MigrationReason::none};
                    else if (state == detail::V23OwnerState::retire)
                        close();
                    else if (state == detail::V23OwnerState::retire_latched) {
                        latch_writer_lease(lease_);
                        close();
                    }
                }
                pending.v23_fence.reset();
                active_ = false;
                if (!queue_.empty() || (stopping_ && !shutdown_completions_.empty()))
                    schedule();
                complete(pending.v23_deliver);
                return;
            }
            if (pending.work) {
                SqliteWorkResult result;
                if (pending.successor_fence) {
                    // F3: a stop requested before dispatch skips the advance.
                    if (stopping_ || !connection_.is_open())
                        result = {TransactionOutcome::not_started, WorkError::writer_unavailable,
                                  std::nullopt};
                    else
                        result = execute_work(pending.work, &pending);
                } else if (!pending.migration_check || pending.migration_check(catalog_.head)) {
                    result = execute_work(pending.work, nullptr, pending.keyed_limits);
                }
                active_ = false;
                if (!queue_.empty() || (stopping_ && !shutdown_completions_.empty()))
                    schedule();
                // Revoked work state and fixed outcome precede user code, which
                // may destroy this writer. No Impl access follows completion.
                complete(pending.work_completion, std::move(result));
            } else {
                WriteResult result = execute(pending.batch);
                active_ = false;
                if (!queue_.empty() || (stopping_ && !shutdown_completions_.empty()))
                    schedule();
                complete(pending.completion, std::move(result));
            }
            return;
        }
        if (stopping_) {
            close();
            auto completions = std::move(shutdown_completions_);
            shutdown_completions_.clear();
            for (auto &completion : completions)
                complete(completion);
        }
    }
};

MigrationAdmission detail::CatalogWriterAccess::enqueue(SqliteWriter &writer, MigrationMode mode,
                                                        bool governing_allowed,
                                                        SqliteWriter::Work work,
                                                        SqliteWriter::WorkCompletion completion,
                                                        DequeueCheck check) {
    auto &impl = *writer.impl_;
    if (impl.on_owner() && !impl.stopping_ && impl.connection_.is_open() &&
        mode == MigrationMode::advance && impl.catalog_.refusal != MigrationReason::none)
        return {StorageError::invalid_options, impl.catalog_.refusal};
    if (impl.on_owner() && !impl.stopping_ && impl.connection_.is_open() &&
        impl.catalog_.governing() && !governing_allowed)
        return {StorageError::invalid_options, MigrationReason::invalid_manifest};
    return {impl.enqueue_work(std::move(work), std::move(completion),
                              mode == MigrationMode::inspect, std::move(check)),
            MigrationReason::none};
}

void detail::CatalogWriterAccess::verified_advance(const SqliteWorkSession &session) {
    live_work_state(session.state_)->verified_advance();
}

bool detail::CatalogWriterAccess::verified_v22(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->verified_catalog_head() == 22 &&
           sqlite_successor_catalog().catalog_format == 1;
}

bool detail::CatalogWriterAccess::verified_v23(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->verified_catalog_head() == 23 &&
           sqlite_successor_catalog().catalog_format == 1;
}

namespace {
// A per-head successor witness (L5, 872.23). Recognition authenticated the store's history
// against the compiled list's entry at the verified head (L6), so the head is `identity` only
// when that entry carries exactly its literal ID and step digest. Fixture or other identities
// at the same version are not this head. No version of another format is (#738).
bool verified_entry(qint32 head, const detail::SuccessorIdentity &identity, qint32 format = 1) {
    const auto &list = detail::sqlite_successor_catalog();
    if (head != identity.version || list.catalog_format != format)
        return false;
    const auto entries = list.entries;
    const auto entry =
        std::ranges::find(entries, identity.version, &detail::SuccessorEntry::version);
    return entry != entries.end() && entry->id == identity.id &&
           entry->step_sha256_hex == identity.step_sha256_hex;
}
} // namespace

bool detail::CatalogWriterAccess::verified_v24(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          rates_v24_identity);
}

// RULES-007 (K19, 776.84): the verified head's list entry carries the ID and step digest of the
// production v25 entry or of the rules_007 fixture vN; the fixture identity can never match in a
// production build (K14, E36).
bool detail::CatalogWriterAccess::verified_rules007(const SqliteWorkSession &session) {
    const auto head = live_work_state(session.state_)->verified_catalog_head();
    return verified_entry(head, rules007_v25_identity) ||
           verified_entry(head, rules007_fixture_vn_identity);
}

// ACCT-012 (#1046, 1046.14): [65]'s exact v26 witness, the verified head's list entry carries
// the ID and step digest of acct012_v26_identity.
bool detail::CatalogWriterAccess::verified_v26(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          acct012_v26_identity);
}

// ACCESS-001a (#1387): the exact v27 witness, the verified head's list entry carries the ID and
// step digest of access001a_v27_identity.
bool detail::CatalogWriterAccess::verified_v27(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          access001a_v27_identity);
}

// API-882 (#882): the exact v28 witness, the verified head's list entry carries the ID and step
// digest of api882_v28_identity.
bool detail::CatalogWriterAccess::verified_v28(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          api882_v28_identity);
}

// #963: the exact v29 witness, the verified head's list entry carries the ID and step digest of
// twitch963_v29_identity.
bool detail::CatalogWriterAccess::verified_v29(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          twitch963_v29_identity);
}

bool detail::CatalogWriterAccess::verified_v30(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          rule_intake_v30_identity);
}

bool detail::CatalogWriterAccess::verified_v31(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          overlay_v31_identity);
}

bool detail::CatalogWriterAccess::verified_v32(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          scene_v32_identity);
}

bool detail::CatalogWriterAccess::verified_v33(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          history_v33_identity);
}

bool detail::CatalogWriterAccess::verified_v34(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          rate_state_v34_identity);
}

bool detail::CatalogWriterAccess::verified_v35(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          setup_sections_v35_identity);
}

bool detail::CatalogWriterAccess::verified_v36(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          restore_review_v36_identity);
}

bool detail::CatalogWriterAccess::verified_v37(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          timer_adjustments_v37_identity);
}

bool detail::CatalogWriterAccess::verified_v38(const SqliteWorkSession &session) {
    return verified_entry(live_work_state(session.state_)->verified_catalog_head(),
                          scene_publications_v38_identity);
}

const detail::SuccessorIdentity *
detail::CatalogWriterAccess::verified_release(const SqliteWorkSession &session) {
    const auto head = live_work_state(session.state_)->verified_catalog_head();
    const auto releases = sqlite_successor_catalog().releases;
    const auto match = std::ranges::find_if(releases, [head](const SuccessorIdentity &identity) {
        return verified_entry(head, identity, 2);
    });
    return match == releases.end() ? nullptr : &*match;
}

bool detail::CatalogWriterAccess::governing(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->verified_catalog_head() != 0;
}

SqlRows detail::CatalogWriterAccess::metered(const SqliteWorkSession &session,
                                             const SqlStatement &statement,
                                             ClockStatementLedger &ledger) {
    return session.execute_clock_preflight(statement, ledger);
}

void detail::CatalogWriterAccess::refuse_closure(const SqliteWorkSession &session) {
    live_work_state(session.state_)->refuse_closure();
}

void detail::CatalogWriterAccess::refuse_limit(const SqliteWorkSession &session) {
    live_work_state(session.state_)->refuse_limit();
}

#ifdef SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS
// Defined only in the acceptance-only W2–W4 writer variant (no ordinary symbol).
detail::CatalogWriterAccess::Settlement
detail::CatalogWriterAccess::settlement(const SqliteWorkSession &session) {
    const auto [failure, rolled_back] = live_work_state(session.state_)->settlement();
    return {failure, rolled_back};
}

const void *detail::CatalogWriterAccess::identity(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->connection_identity();
}

const void *detail::CatalogWriterAccess::identity(const SqliteWriter &writer) {
    return &writer.impl_->connection_;
}

bool detail::CatalogWriterAccess::idle(const SqliteWriter &writer) {
    const auto &impl = *writer.impl_;
    return impl.on_owner() && impl.connection_.is_open() && !impl.stopping_ && !impl.active_ &&
           impl.queue_.empty();
}
#endif

MigrationReason detail::CatalogWriterAccess::check_image(
    const QString &path, qint64 bytes, StorageLimits limits, const std::function<bool()> &opened,
    const std::function<bool(Connection &, const SqliteWorkSession &)> &body) {
    // Read-write: on a read-only connection integrity_check leaves out the CHECK rules and says ok.
    Connection connection;
    if (!sqlite_meets_floor() || !connection.open(path, false) || !opened())
        return MigrationReason::sql_failure;
    const auto number = [&](const QString &sql) {
        QSqlQuery query(connection.database());
        return query.exec(sql) && query.next() ? query.value(0).toLongLong() : 0;
    };
    if (control(connection, "PRAGMA query_only=ON") != StorageError::none ||
        control(connection, "PRAGMA trusted_schema=OFF") != StorageError::none ||
        control(connection, "PRAGMA temp_store=MEMORY") != StorageError::none ||
        !pragma_equals(connection, "PRAGMA query_only", 1) ||
        !pragma_equals(connection, "PRAGMA trusted_schema", 0) ||
        !pragma_equals(connection, "PRAGMA temp_store", 2))
        return MigrationReason::sql_failure;
    const auto pages = number("PRAGMA page_count"), size = number("PRAGMA page_size");
    if (pages <= 0 || size <= 0 || bytes % size != 0 || bytes / size != pages)
        return MigrationReason::catalog_mismatch;

    std::array<qsizetype, 5> charge{};
    const auto catalog = inspect_writer_catalog(connection, charge);
    if (catalog.refusal == MigrationReason::unsupported_catalog_format) {
        // #738: only a proved store of format 1 is another version. The limits are the allowance of
        // the advance (sqlite-successor-catalog-v1 K22).
        qsizetype rows = 824, values = 941'352;
        if (proved_format_1([&](ClockProbeQuery, const QString &sql) {
                auto result = statement_result(connection, {sql, {}}, rows, values);
                if (result.error != StorageError::none)
                    throw MigrationFailure(recognition_error(result.error));
                return std::move(result.rows);
            }))
            return MigrationReason::unsupported_version;
    }
    if (catalog.refusal != MigrationReason::none)
        return catalog.refusal;
    if (!catalog.governing())
        return MigrationReason::catalog_mismatch;
    const auto entries = sqlite_successor_catalog().entries;
    if (entries.empty() || catalog.head != entries.back().version)
        return MigrationReason::unsupported_version;

    const auto state = std::make_shared<SqliteWorkState>(
        connection, limits,
        [&](WorkControl operation) -> WorkControlReply {
            if (operation == WorkControl::commit)
                return {StorageError::sql_failure};
            return {control(connection, operation == WorkControl::begin ? "BEGIN" : "ROLLBACK")};
        },
        [&] { connection.close(); }, catalog.head);
    bool passed = false, failed = false;
    try {
        state->begin();
        passed = body(connection, SqliteWorkSession(state));
        state->rollback();
    } catch (...) {
        failed = true;
    }
    const auto result = state->finish(failed, {});
    return passed && result.transaction == TransactionOutcome::rolled_back &&
                   result.error == WorkError::not_committed
               ? MigrationReason::none
               : MigrationReason::catalog_mismatch;
}

MigrationAdmission detail::CatalogWriterAccess::successor_precheck(SqliteWriter &writer) {
    auto &impl = *writer.impl_;
    if (!impl.on_owner())
        return {StorageError::wrong_thread, MigrationReason::none};
    if (impl.fenced())
        return {StorageError::busy, MigrationReason::busy};
    if (impl.stopping_)
        return {StorageError::shutting_down, MigrationReason::none};
    if (!impl.connection_.is_open())
        return {StorageError::not_open, MigrationReason::none};
    if (impl.active_ || impl.scheduled_ || impl.review_active_ || !impl.queue_.empty())
        return {StorageError::busy, MigrationReason::busy};
    return {};
}

MigrationAdmission detail::CatalogWriterAccess::enqueue_successor(
    SqliteWriter &writer, StorageLimits session, SqliteWriter::Work work,
    SqliteWriter::WorkCompletion done, std::optional<StorageLimits> fresh) {
    if (const auto refused = successor_precheck(writer); refused.error != StorageError::none)
        return refused;
    auto &impl = *writer.impl_;
    if (impl.catalog_.refusal != MigrationReason::none)
        return {StorageError::invalid_options, impl.catalog_.refusal};
    const auto head = impl.catalog_.head;
    const auto entries = sqlite_successor_catalog().entries;
    // Format 2 compiles only with entries, the first of them version 1.
    const auto first =
        sqlite_successor_catalog().catalog_format == 1 ? sqlite_v23_step_data().version : 1;
    if (fresh) {
        // §8a FS2: head 0 runs the fresh store and the compiled head N verifies only. Every other
        // recognized head is a non-empty store, whose update stays with #855.
        const auto n = entries.empty() ? first : entries.back().version;
        if (head != 0 && head != n)
            return {StorageError::invalid_options, MigrationReason::feature_not_implemented};
        // FS6: the fresh allowance meters only the head-0 run; head N keeps §5's `session`.
        if (head == 0)
            session = *fresh;
    } else if (head != first &&
               std::ranges::none_of(entries, [head](const auto &e) { return e.version == head; })) {
        // L5: admitted heads are exactly {23} plus each entry version, in format 2 the entry
        // versions alone; v22 stays with #609's owner.
        return {StorageError::invalid_options, MigrationReason::unsupported_version};
    }
    if (!work || !done)
        return {StorageError::invalid_work, MigrationReason::none};
    // Pushed directly onto the empty queue, not through enqueue_work (K12).
    auto fence = std::make_shared<const SqliteWriter::Impl::SuccessorFence>();
    impl.successor_fence_ = fence;
    SqliteWriter::Impl::Pending pending{};
    pending.work = std::move(work);
    pending.work_completion = std::move(done);
    pending.successor_fence = std::move(fence);
    pending.successor_head = head;
    pending.successor_limits = session;
    impl.queue_.push_back(std::move(pending));
    impl.schedule();
    return {};
}

qint32 detail::CatalogWriterAccess::successor_head(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->successor_head();
}

void detail::CatalogWriterAccess::successor_drift(const SqliteWorkSession &session) {
    live_work_state(session.state_)->mark_successor_drift();
}

void detail::CatalogWriterAccess::successor_applied(const SqliteWorkSession &session) {
    live_work_state(session.state_)->mark_successor_applied();
}

detail::SuccessorMeterReading
detail::CatalogWriterAccess::successor_reading(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->successor_reading();
}

std::array<qsizetype, 5>
detail::SuccessorAdvanceAccess::recognition_charge(const SqliteWriter &writer) {
    return writer.impl_->recognition_charge_;
}

SqliteWriter::SqliteWriter(QObject *parent)
    : QObject(parent), impl_(std::make_unique<Impl>(this)) {}
SqliteWriter::~SqliteWriter() = default;

detail::V23StoppedWriterLease detail::V23RebuildAccess::acquire(SqliteWriter &writer) {
    auto &impl = *writer.impl_;
    if (!impl.on_owner() || !impl.connection_.is_open() || impl.stopping_ || impl.active_ ||
        impl.scheduled_ || impl.review_active_ || !impl.queue_.empty() || impl.fenced())
        return {};

    V23StoppedWriterLease lease;
    // The reservation allocation identifies this one-shot lease within this
    // open generation. Closing invalidates the generation before SQL teardown.
    if (!impl.v23_generation_)
        impl.v23_generation_ =
            std::make_shared<const V23StoppedWriterLease::Generation>(&writer, impl.owner_);
    lease.reservation_ = std::make_shared<const V23StoppedWriterLease::Reservation>();
    lease.generation_ = impl.v23_generation_;
    lease.owner_ = impl.owner_;
    impl.v23_reservation_ = lease.reservation_;
    return lease;
}

StorageError detail::V23RebuildAccess::submit(V23StoppedWriterLease lease, V23OwnerJob job,
                                              std::function<void()> deliver) {
    const auto generation = lease.generation_.lock();
    if (!generation || !lease.reservation_ || !job || !deliver)
        return StorageError::invalid_options;
    auto &impl = *generation->writer->impl_;
    // Only the live reservation of this open generation may queue the job,
    // and only while nothing else is queued or running.
    if (!impl.on_owner() || impl.v23_generation_ != generation ||
        impl.v23_reservation_.lock() != lease.reservation_ || impl.stopping_ ||
        !impl.connection_.is_open() || impl.active_ || !impl.queue_.empty())
        return StorageError::invalid_options;
    impl.queue_.push_back(
        {{}, {}, {}, {}, {}, std::move(job), std::move(lease.reservation_), std::move(deliver)});
    impl.schedule();
    return StorageError::none;
}

std::optional<StorageLimits>
detail::IntakeRecoveryWriterAccess::limits(const SqliteWriter &writer) {
    if (!writer.impl_->on_owner() || !writer.impl_->connection_.is_open())
        return {};
    return writer.impl_->limits_;
}

StorageLimits detail::IntakeRecoveryWriterAccess::limits(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->intake_recovery_limits();
}

detail::IntakeRecoveryRemaining
detail::IntakeRecoveryWriterAccess::remaining(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->intake_recovery_remaining();
}

// #1252: admitted through the ordinary work admission, so the refusals, the shared FIFO, the
// dispatch and the completion timing are those of enqueue_work. Only the captured limits differ.
StorageError detail::KeyedRecoveryWriterAccess::enqueue(SqliteWriter &writer,
                                                        RecoveryWorkIncrement increment,
                                                        SqliteWriter::Work work,
                                                        SqliteWriter::WorkCompletion completion) {
    return writer.impl_->enqueue_work(std::move(work), std::move(completion), false, {},
                                      &increment);
}

StorageLimits detail::ContributionReviewWriterAccess::limits(const SqliteWriter &writer) {
    return writer.impl_->on_owner() ? writer.impl_->limits_ : StorageLimits{};
}

bool detail::ContributionReviewWriterAccess::acquire(SqliteWriter &writer) {
    auto &impl = *writer.impl_;
    if (!impl.on_owner() || impl.review_active_ || impl.fenced())
        return false;
    impl.review_active_ = true;
    return true;
}

void detail::ContributionReviewWriterAccess::release(SqliteWriter &writer) noexcept {
    writer.impl_->review_active_ = false;
}

void detail::ContributionReviewWriterAccess::meter(const SqliteWorkSession &session,
                                                   bool row_unit) {
    live_work_state(session.state_)->meter_review(row_unit);
}
detail::ReviewReadCost
detail::ContributionReviewWriterAccess::remaining(const SqliteWorkSession &session) {
    return live_work_state(session.state_)->review_remaining();
}

detail::ContributionReviewWriterAccess::RetainedAuthorityScope::RetainedAuthorityScope(
    std::shared_ptr<SqliteWorkState> state)
    : state_(std::move(state)) {
    state_->enter_retained_authority();
}

detail::ContributionReviewWriterAccess::RetainedAuthorityScope::~RetainedAuthorityScope() {
    state_->leave_retained_authority();
}

void detail::ContributionReviewWriterAccess::RetainedAuthorityScope::verify() const {
    // A callback that caught a failed read cannot supply a decision after
    // the writer has already rolled back the work.
    state_->require_active();
}

detail::ContributionReviewWriterAccess::RetainedAuthorityScope
detail::ContributionReviewWriterAccess::retained_authority(const SqliteWorkSession &session) {
    return RetainedAuthorityScope(live_work_state(session.state_));
}

StorageError SqliteWriter::open(const QString &path, StorageLimits limits) {
    return impl_->open(path, limits);
}
StorageError SqliteWriter::enqueue(const WriteBatch &batch, Completion completion) {
    return impl_->enqueue(batch, std::move(completion));
}
StorageError SqliteWriter::enqueue_work(Work work, WorkCompletion completion) {
    return impl_->enqueue_work(std::move(work), std::move(completion));
}
SqliteWorkResult SqliteWriter::run_idle_owner_work(const Work &work) {
    return impl_->run_idle_owner_work(work);
}
StorageError testing::SqliteWriterWorkAccess::inject_next_control_ack_loss(SqliteWriter &writer,
                                                                           WorkControlFault fault) {
    return writer.impl_->inject_control_fault(fault);
}
StorageError SqliteWriter::shutdown(std::function<void()> completion) {
    return impl_->shutdown(std::move(completion));
}

class SqliteReader::Impl {
  public:
    ~Impl() { Q_ASSERT(on_owner()); }
    bool on_owner() const { return QThread::currentThread() == owner_; }
    StorageError open(const QString &path) {
        if (!on_owner())
            return StorageError::wrong_thread;
        if (connection_.is_open())
            return StorageError::writer_already_open;
        if (path.isEmpty() || path == ":memory:")
            return StorageError::invalid_options;
        if (!connection_.open(path, true) ||
            control(connection_, "PRAGMA query_only=ON") != StorageError::none ||
            !pragma_equals(connection_, "PRAGMA query_only", 1)) {
            connection_.close();
            return StorageError::open_failed;
        }
        return StorageError::none;
    }
    ReadResult read(const SqlStatement &statement, qsizetype max_rows) {
        if (!on_owner())
            return {StorageError::wrong_thread, {}};
        if (!connection_.is_open())
            return {StorageError::not_open, {}};
        if (max_rows <= 0)
            return {StorageError::invalid_options, {}};
        qsizetype bytes = std::numeric_limits<qsizetype>::max();
        return statement_result(connection_, statement, max_rows, bytes);
    }
    StorageError close() {
        if (!on_owner())
            return StorageError::wrong_thread;
        connection_.close();
        return StorageError::none;
    }

  private:
    QThread *const owner_{QThread::currentThread()};
    Connection connection_;
};

SqliteReader::SqliteReader() : impl_(std::make_unique<Impl>()) {}
SqliteReader::~SqliteReader() = default;
StorageError SqliteReader::open(const QString &path) { return impl_->open(path); }
ReadResult SqliteReader::read(const SqlStatement &statement, qsizetype max_rows) {
    return impl_->read(statement, max_rows);
}
StorageError SqliteReader::close() { return impl_->close(); }

void detail::GuardObservationAccess::observe(Observer observer) {
    const std::lock_guard lock(guard_observer_mutex);
    guard_observer = std::move(observer);
    guard_observer_set.store(bool(guard_observer), std::memory_order_release);
}
void detail::SqliteFloorAccess::set(std::optional<SqliteVersion> floor) {
    const std::lock_guard lock(sqlite_floor_mutex);
    sqlite_floor_override = floor;
}
} // namespace subathon::server
