// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_connection.hpp"
#include "sqlite_guarded_projection.hpp"
#include "sqlite_internal_receipts.hpp"
#include "sqlite_receipt_read.hpp"
#include <subathon/server/sqlite_retained_context.hpp>

#include <QStringList>
#include <QThread>
#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

namespace subathon::server {
namespace {
// Exact approved migration2 values; prefix1 is supplied by its immutable factory.
const std::array<QString, 4> migration_sql = {
    "CREATE TABLE subathon_receipt_allocator(singleton INTEGER PRIMARY KEY CHECK(typeof(singlet"
    "on)='integer' AND singleton=1), last_allocated BLOB CHECK(last_allocated IS NULL OR (typeo"
    "f(last_allocated)='blob' AND length(last_allocated)=8 AND last_allocated<>X'00000000000000"
    "00')))",
    "CREATE TABLE subathon_receipts(receipt_id BLOB NOT NULL PRIMARY KEY CHECK(typeof(receipt_i"
    "d)='blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000'), provider BLOB NOT"
    " NULL CHECK(typeof(provider)='blob' AND length(provider)>0), source_account BLOB NOT NULL "
    "CHECK(typeof(source_account)='blob' AND length(source_account)>0), identifier_namespace BL"
    "OB NOT NULL CHECK(typeof(identifier_namespace)='blob' AND length(identifier_namespace)>0),"
    " opaque_id BLOB NOT NULL CHECK(typeof(opaque_id)='blob' AND length(opaque_id)>0), event_ty"
    "pe BLOB NOT NULL CHECK(typeof(event_type)='blob'), schema_version INTEGER NOT NULL CHECK(t"
    "ypeof(schema_version)='integer' AND schema_version BETWEEN 0 AND 4294967295), source_times"
    "tamp_utc_ms INTEGER CHECK(source_timestamp_utc_ms IS NULL OR typeof(source_timestamp_utc_m"
    "s)='integer'), actor_id BLOB CHECK(actor_id IS NULL OR typeof(actor_id)='blob'), actor_dis"
    "play_name BLOB CHECK(actor_display_name IS NULL OR typeof(actor_display_name)='blob'), mon"
    "ey_original_decimal BLOB, money_currency BLOB CHECK((money_original_decimal IS NULL AND mo"
    "ney_currency IS NULL) OR (typeof(money_original_decimal)='blob' AND typeof(money_currency)"
    "='blob')), payment_namespace BLOB, payment_opaque_id BLOB CHECK((payment_namespace IS NULL"
    " AND payment_opaque_id IS NULL) OR (typeof(payment_namespace)='blob' AND typeof(payment_op"
    "aque_id)='blob')), activity_namespace BLOB, activity_opaque_id BLOB CHECK((activity_namesp"
    "ace IS NULL AND activity_opaque_id IS NULL) OR (typeof(activity_namespace)='blob' AND type"
    "of(activity_opaque_id)='blob')), server_timestamp_utc_ms INTEGER NOT NULL CHECK(typeof(ser"
    "ver_timestamp_utc_ms)='integer'), connection_ref BLOB NOT NULL CHECK(typeof(connection_ref"
    ")='blob'), configuration_ref BLOB NOT NULL CHECK(typeof(configuration_ref)='blob' AND leng"
    "th(configuration_ref)>0) REFERENCES subathon_retained_configurations(reference), modifier_"
    "context_ref BLOB NOT NULL CHECK(typeof(modifier_context_ref)='blob' AND length(modifier_co"
    "ntext_ref)>0) REFERENCES subathon_retained_contexts(reference), UNIQUE(provider,source_acc"
    "ount,identifier_namespace,opaque_id))",
    "CREATE TABLE subathon_receipt_attempts(receipt_id BLOB NOT NULL CHECK(typeof(receipt_id)='"
    "blob' AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000') REFERENCES subathon_re"
    "ceipts(receipt_id), ordinal INTEGER NOT NULL CHECK(typeof(ordinal)='integer' AND ordinal>0"
    "), event_type BLOB NOT NULL CHECK(typeof(event_type)='blob'), schema_version INTEGER NOT N"
    "ULL CHECK(typeof(schema_version)='integer' AND schema_version BETWEEN 0 AND 4294967295), s"
    "ource_timestamp_utc_ms INTEGER CHECK(source_timestamp_utc_ms IS NULL OR typeof(source_time"
    "stamp_utc_ms)='integer'), actor_id BLOB CHECK(actor_id IS NULL OR typeof(actor_id)='blob')"
    ", actor_display_name BLOB CHECK(actor_display_name IS NULL OR typeof(actor_display_name)='"
    "blob'), money_original_decimal BLOB, money_currency BLOB CHECK((money_original_decimal IS "
    "NULL AND money_currency IS NULL) OR (typeof(money_original_decimal)='blob' AND typeof(mone"
    "y_currency)='blob')), payment_namespace BLOB, payment_opaque_id BLOB CHECK((payment_namesp"
    "ace IS NULL AND payment_opaque_id IS NULL) OR (typeof(payment_namespace)='blob' AND typeof"
    "(payment_opaque_id)='blob')), activity_namespace BLOB, activity_opaque_id BLOB CHECK((acti"
    "vity_namespace IS NULL AND activity_opaque_id IS NULL) OR (typeof(activity_namespace)='blo"
    "b' AND typeof(activity_opaque_id)='blob')), server_timestamp_utc_ms INTEGER NOT NULL CHECK"
    "(typeof(server_timestamp_utc_ms)='integer'), connection_ref BLOB NOT NULL CHECK(typeof(con"
    "nection_ref)='blob'), configuration_ref BLOB NOT NULL CHECK(typeof(configuration_ref)='blo"
    "b' AND length(configuration_ref)>0) REFERENCES subathon_retained_configurations(reference)"
    ", modifier_context_ref BLOB NOT NULL CHECK(typeof(modifier_context_ref)='blob' AND length("
    "modifier_context_ref)>0) REFERENCES subathon_retained_contexts(reference), disposition INT"
    "EGER NOT NULL CHECK(typeof(disposition)='integer' AND disposition IN (0,1,2)), PRIMARY KEY"
    "(receipt_id,ordinal))",
    "INSERT INTO subathon_receipt_allocator(singleton,last_allocated) VALUES (1,NULL)",
};
const QStringList identity_columns{"provider", "source_account", "identifier_namespace",
                                   "opaque_id"};
const QStringList facts_columns{
    "event_type",         "schema_version",         "source_timestamp_utc_ms", "actor_id",
    "actor_display_name", "money_original_decimal", "money_currency",          "payment_namespace",
    "payment_opaque_id",  "activity_namespace",     "activity_opaque_id"};
const QStringList arrival_columns{"server_timestamp_utc_ms", "connection_ref", "configuration_ref",
                                  "modifier_context_ref"};
QStringList original_columns() {
    QStringList columns{"receipt_id"};
    columns.append(identity_columns);
    columns.append(facts_columns);
    columns.append(arrival_columns);
    return columns;
}
QStringList attempt_columns() {
    QStringList columns{"receipt_id", "ordinal"};
    columns.append(facts_columns);
    columns.append(arrival_columns);
    columns.append("disposition");
    return columns;
}
// STORAGE-025 C1 entries of the receipt column lists, in the lists' order.
struct FactsEntries {
    guarded_sql::Value event_type;
    guarded_sql::Scalar schema_version, source_timestamp_utc_ms;
    guarded_sql::Value actor_id, actor_display_name, money_original_decimal, money_currency;
    guarded_sql::Ref payment_namespace, payment_opaque_id, activity_namespace, activity_opaque_id;
};
FactsEntries facts_entries(guarded_sql::Projection &p) {
    FactsEntries e;
    e.event_type = p.value("event_type");
    e.schema_version = p.scalar("schema_version");
    e.source_timestamp_utc_ms = p.scalar("source_timestamp_utc_ms");
    e.actor_id = p.value("actor_id");
    e.actor_display_name = p.value("actor_display_name");
    e.money_original_decimal = p.value("money_original_decimal");
    e.money_currency = p.value("money_currency");
    e.payment_namespace = p.ref("payment_namespace");
    e.payment_opaque_id = p.ref("payment_opaque_id");
    e.activity_namespace = p.ref("activity_namespace");
    e.activity_opaque_id = p.ref("activity_opaque_id");
    return e;
}
struct ArrivalEntries {
    guarded_sql::Scalar server_timestamp_utc_ms;
    guarded_sql::Ref connection_ref, configuration_ref, modifier_context_ref;
};
ArrivalEntries arrival_entries(guarded_sql::Projection &p) {
    return {p.scalar("server_timestamp_utc_ms"), p.ref("connection_ref"),
            p.ref("configuration_ref"), p.ref("modifier_context_ref")};
}
struct OriginalEntries {
    guarded_sql::Id receipt_id;
    guarded_sql::Ref provider, source_account, identifier_namespace, opaque_id;
    FactsEntries facts;
    ArrivalEntries arrival;
};
OriginalEntries original_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    OriginalEntries e;
    e.receipt_id = p.id("receipt_id");
    e.provider = p.ref("provider");
    e.source_account = p.ref("source_account");
    e.identifier_namespace = p.ref("identifier_namespace");
    e.opaque_id = p.ref("opaque_id");
    e.facts = facts_entries(p);
    e.arrival = arrival_entries(p);
    GUARDED_SQL_EXPECT_COLUMNS(p, from, original_columns());
    return e;
}
struct AttemptEntries {
    guarded_sql::Id receipt_id;
    guarded_sql::Scalar ordinal;
    FactsEntries facts;
    ArrivalEntries arrival;
    guarded_sql::Scalar disposition;
};
AttemptEntries attempt_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    AttemptEntries e;
    e.receipt_id = p.id("receipt_id");
    e.ordinal = p.scalar("ordinal");
    e.facts = facts_entries(p);
    e.arrival = arrival_entries(p);
    e.disposition = p.scalar("disposition");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, attempt_columns());
    return e;
}
SqlStatement insertion(const QString &table, const QStringList &columns, QList<QVariant> values) {
    QStringList marks;
    for (qsizetype i = 0; i < columns.size(); ++i)
        marks.append("?");
    return {"INSERT INTO main." + table + "(" + columns.join(',') + ") VALUES (" + marks.join(',') +
                ")",
            std::move(values)};
}
[[noreturn]] void invalid(SqliteReceiptInputError error) { throw SqliteReceiptInputFailure(error); }
void validate_options(SqliteReceiptLimits limits) {
    if (limits.reference_bytes <= 0 || limits.value_bytes <= 0 || limits.attempts_per_find <= 0 ||
        limits.attempts_per_find == std::numeric_limits<qsizetype>::max() ||
        std::uintmax_t(limits.attempts_per_find) >=
            std::uintmax_t(std::numeric_limits<qint64>::max()) ||
        std::uintmax_t(limits.attempts_per_find) >= std::vector<core::ReceiptAttempt>{}.max_size())
        invalid(SqliteReceiptInputError::invalid_options);
}
bool bounded(const std::string &value, qsizetype limit, bool required = false) {
    return (!required || !value.empty()) && value.size() <= size_t(limit);
}
void validate_identity(const core::ReceiptIdentity &identity, SqliteReceiptLimits limits) {
    if (!bounded(identity.origin.provider, limits.reference_bytes, true) ||
        !bounded(identity.origin.source_account, limits.reference_bytes, true) ||
        !bounded(identity.identifier_namespace, limits.reference_bytes, true) ||
        !bounded(identity.opaque_id, limits.reference_bytes, true))
        invalid(SqliteReceiptInputError::invalid_identity);
}
// RULES-007 (#776) §3.3 (a): the reserved internal origin never enters through a connector or
// intake write path. Lookups by identity stay open, so internal receipts read back.
void refuse_reserved_origin(const core::ReceiptIdentity &identity) {
    if (identity.origin.provider == reserved_internal_provider)
        invalid(SqliteReceiptInputError::invalid_identity);
}
void validate_facts(const core::ReceiptFacts &facts, SqliteReceiptLimits limits) {
    const auto optional = [&](const std::optional<std::string> &value) {
        return !value || bounded(*value, limits.value_bytes);
    };
    const auto link = [&](const std::optional<core::ReceiptLinkReference> &value) {
        return !value || (bounded(value->identifier_namespace, limits.reference_bytes) &&
                          bounded(value->opaque_id, limits.reference_bytes));
    };
    if (!bounded(facts.event_type, limits.value_bytes) || !optional(facts.actor_id) ||
        !optional(facts.actor_display_name) ||
        (facts.money && (!bounded(facts.money->original_decimal, limits.value_bytes) ||
                         !bounded(facts.money->currency, limits.value_bytes))) ||
        !link(facts.payment_reference) || !link(facts.activity_reference))
        invalid(SqliteReceiptInputError::invalid_facts);
}
void validate_arrival(const core::ReceiptArrival &arrival, SqliteReceiptLimits limits) {
    if (!bounded(arrival.connection_ref, limits.reference_bytes) ||
        !bounded(arrival.configuration_ref, limits.reference_bytes, true) ||
        !bounded(arrival.modifier_context_ref, limits.reference_bytes, true))
        invalid(SqliteReceiptInputError::invalid_arrival);
}
QByteArray bytes(const std::string &value) {
    return value.empty() ? QByteArray("", 0) : QByteArray(value.data(), qsizetype(value.size()));
}
QList<QVariant> identity_values(const core::ReceiptIdentity &identity) {
    return {bytes(identity.origin.provider), bytes(identity.origin.source_account),
            bytes(identity.identifier_namespace), bytes(identity.opaque_id)};
}
QList<QVariant> facts_values(const core::ReceiptFacts &facts) {
    const auto optional = [](const std::optional<std::string> &value) {
        return value ? QVariant(bytes(*value)) : QVariant{};
    };
    return {
        bytes(facts.event_type),
        qint64(facts.schema_version),
        facts.source_timestamp_utc_ms ? QVariant(qint64(*facts.source_timestamp_utc_ms))
                                      : QVariant{},
        optional(facts.actor_id),
        optional(facts.actor_display_name),
        facts.money ? QVariant(bytes(facts.money->original_decimal)) : QVariant{},
        facts.money ? QVariant(bytes(facts.money->currency)) : QVariant{},
        facts.payment_reference ? QVariant(bytes(facts.payment_reference->identifier_namespace))
                                : QVariant{},
        facts.payment_reference ? QVariant(bytes(facts.payment_reference->opaque_id)) : QVariant{},
        facts.activity_reference ? QVariant(bytes(facts.activity_reference->identifier_namespace))
                                 : QVariant{},
        facts.activity_reference ? QVariant(bytes(facts.activity_reference->opaque_id))
                                 : QVariant{}};
}
QList<QVariant> arrival_values(const core::ReceiptArrival &arrival) {
    return {qint64(arrival.server_timestamp_utc_ms), bytes(arrival.connection_ref),
            bytes(arrival.configuration_ref), bytes(arrival.modifier_context_ref)};
}
void check_owner(QThread *owner) {
    if (QThread::currentThread() != owner)
        throw SqliteWorkFailure(WorkError::wrong_thread);
}
[[noreturn]] void map_work_failure(const SqliteWorkFailure &failure) {
    switch (failure.error()) {
    case WorkError::busy:
        throw SqliteReceiptStorageFailure(SqliteReceiptStorageReason::busy);
    case WorkError::sql_failure:
        throw SqliteReceiptStorageFailure(SqliteReceiptStorageReason::sql_failure);
    case WorkError::resource_limit:
        throw SqliteReceiptStorageFailure(SqliteReceiptStorageReason::resource_limit);
    case WorkError::result_limit:
        throw SqliteReceiptStorageFailure(SqliteReceiptStorageReason::result_limit);
    default:
        throw; // Actual capability/protocol/unknown categories are never manufactured or converted.
    }
}

class SqliteReceiptTransaction final : public ReceiptTransaction {
  public:
    SqliteReceiptTransaction(SqliteReceiptLimits limits, QThread *owner)
        : limits_(limits), owner_(owner) {}
    ~SqliteReceiptTransaction() override {
        if (owns_session_)
            (void)session_.cleanup();
    }
    void adopt(SqliteWorkSession session) noexcept {
        session_ = std::move(session);
        owns_session_ = true;
    }
    // Uses the caller's active session without owning it: no commit and no cleanup on
    // destruction. The caller's unit commits or rolls back the writes.
    void attach(SqliteWorkSession session) noexcept { session_ = std::move(session); }
    // RULES-007 §3.3: an internal receipt and its single attempt (ordinal 1, created), through
    // the allocator. An identity that already exists is returned as is, with no new attempt;
    // the chain owner decides whether it is bound to the same tuple.
    InternalReceiptWrite write_internal(const core::ReceiptIdentity &identity,
                                        const core::ReceiptFacts &facts,
                                        const core::ReceiptArrival &arrival) {
        if (identity.origin.provider != reserved_internal_provider ||
            (identity.identifier_namespace != internal_event_namespace &&
             identity.identifier_namespace != internal_release_namespace))
            invalid(SqliteReceiptInputError::invalid_identity);
        if (const auto prior = find_original(identity))
            return {InternalReceiptStatus::existing, prior->id};
        const auto receipt = create_original(identity, facts, arrival, true);
        append(receipt, {arrival, facts, core::ReceiptDisposition::created}, qint64{1}, true);
        return {InternalReceiptStatus::created, receipt};
    }
    std::optional<core::ReceiptRecord> find(const core::ReceiptIdentity &identity) override {
        return with_attempts(find_original(identity));
    }
    std::optional<core::ReceiptRecord> find_original(const core::ReceiptIdentity &identity) {
        validate_identity(identity, limits_);
        check_owner(owner_);
        auto record =
            original("provider=? AND source_account=? AND identifier_namespace=? AND opaque_id=?",
                     identity_values(identity));
        if (record && record->identity != identity)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        return record;
    }
    std::optional<ReceiptObservation> read_observation(const SqliteWorkSession &session,
                                                       core::ReceiptId receipt, qint64 ordinal) {
        session_ = session;
        const auto encoded = encode_receipt_uint64(receipt.value);
        auto record = original("receipt_id=?", {encoded});
        if (!record)
            return {};
        auto p = projection();
        const auto e = attempt_entries(p);
        const auto rows = execute(p.select("FROM main.subathon_receipt_attempts "
                                           "WHERE receipt_id=? AND ordinal=? LIMIT 2",
                                           {encoded, ordinal}));
        if (rows.isEmpty())
            return {};
        if (rows.size() != 1)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        auto attempt = decode_attempt(receipt, ordinal, rows.front(), e, false);
        // The original already verified these immutable references in this
        // writer turn. Only a distinct attempt needs another context lookup.
        if (attempt.arrival.configuration_ref != record->original_arrival.configuration_ref ||
            attempt.arrival.modifier_context_ref != record->original_arrival.modifier_context_ref)
            resolve(attempt.arrival, true);
        return ReceiptObservation{std::move(*record), std::move(attempt)};
    }
    std::optional<qint64> managed_ordinal(core::ReceiptId receipt) {
        check_owner(owner_);
        // Main projected `ordinal,typeof(ordinal)`; the guard adds only the length (C1).
        auto p = guarded_sql::Projection::bare(bounds(), 2);
        const auto ordinal = p.scalar_with_typeof("ordinal");
        const auto rows = execute(p.select("FROM main.subathon_receipt_attempts WHERE receipt_id=? "
                                           "ORDER BY ordinal LIMIT 1025",
                                           {encode_receipt_uint64(receipt.value)}));
        if (rows.isEmpty() || rows.size() >= 1024)
            return {};
        for (qsizetype i = 0; i < rows.size(); ++i) {
            const auto &row = rows[i];
            // Main's two cells; the added length companion follows them.
            if (row.size() != 3 || row[ordinal.type].toString() != "integer" ||
                row[ordinal.value].toLongLong() != i + 1)
                return {};
        }
        return rows.size() + 1;
    }
    bool prepare_extension(const ReceiptPreparation &preparation,
                           const core::ReceiptRecord *prior) {
        bool accepted = false;
        mutate([&] { accepted = preparation(session_, prior); });
        return accepted;
    }
    bool stage_extension(const ReceiptExtension &extension, core::ReceiptId receipt, qint64 ordinal,
                         core::ReceiptDisposition disposition) {
        bool accepted = false;
        mutate([&] { accepted = extension(session_, receipt, ordinal, disposition); });
        return accepted;
    }
    std::optional<core::ReceiptRecord> read_selected(SqliteWorkSession session,
                                                     core::ReceiptId key) {
        session_ = std::move(session);
        const auto encoded = encode_receipt_uint64(key.value);
        auto record = original("receipt_id=?", {encoded});
        if (!record)
            return {};
        auto p = projection();
        const auto e = attempt_entries(p);
        const auto rows = execute(p.select("FROM main.subathon_receipt_attempts "
                                           "WHERE receipt_id=? AND ordinal=1 LIMIT 2",
                                           {encoded}));
        if (rows.size() != 1)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        append_selected_attempts(*record, rows, e);
        return record;
    }
    std::optional<core::ReceiptRecord> with_attempts(std::optional<core::ReceiptRecord> record) {
        if (!record)
            return {};
        auto p = projection();
        const auto e = attempt_entries(p);
        const auto rows = execute(p.select(
            "FROM main.subathon_receipt_attempts WHERE receipt_id=? ORDER BY ordinal LIMIT ?",
            {encode_receipt_uint64(record->id.value), qint64(limits_.attempts_per_find + 1)}));
        if (rows.size() > limits_.attempts_per_find)
            fail(SqliteReceiptStorageReason::result_limit);
        if (rows.isEmpty() && !pending(record->id.value))
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        append_selected_attempts(*record, rows, e);
        return record;
    }
    core::ReceiptAttempt decode_attempt(core::ReceiptId receipt, qint64 ordinal, const SqlRow &row,
                                        const AttemptEntries &e, bool resolve_references = true) {
        shape(row, 18);
        if (id(row, e.receipt_id) != receipt.value || integer(row, e.ordinal) != ordinal)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        auto facts = read_facts(row, e.facts);
        auto arrival = read_arrival(row, e.arrival, resolve_references);
        const auto value = integer(row, e.disposition);
        core::ReceiptDisposition disposition;
        switch (value) {
        case 0:
            disposition = core::ReceiptDisposition::created;
            break;
        case 1:
            disposition = core::ReceiptDisposition::retry;
            break;
        case 2:
            disposition = core::ReceiptDisposition::conflict;
            break;
        default:
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        }
        return {std::move(arrival), std::move(facts), disposition};
    }
    ReceiptObservation decode_observation(core::ReceiptId receipt, qint64 ordinal,
                                          const SqlRow &original_row, const SqlRow &attempt_row) {
        // These rows come from the intake recovery's own triples in the lists' order.
        auto originals = projection();
        const auto original_e = original_entries(originals);
        auto attempts = projection();
        const auto attempt_e = attempt_entries(attempts);
        auto original = decode_original(original_row, original_e, false);
        if (original.id != receipt)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        return {std::move(original),
                decode_attempt(receipt, ordinal, attempt_row, attempt_e, false)};
    }
    void append_selected_attempts(core::ReceiptRecord &record, const SqlRows &rows,
                                  const AttemptEntries &e) {
        record.attempts.reserve(size_t(rows.size()));
        qint64 ordinal = 0;
        for (const auto &row : rows)
            record.attempts.push_back(decode_attempt(record.id, ++ordinal, row, e));
    }
    core::ReceiptId create(const core::ReceiptIdentity &identity, const core::ReceiptFacts &facts,
                           const core::ReceiptArrival &arrival) override {
        return create_original(identity, facts, arrival, false);
    }
    // `internal` only from write_internal: the reserved origin is admitted there alone.
    core::ReceiptId create_original(const core::ReceiptIdentity &identity,
                                    const core::ReceiptFacts &facts,
                                    const core::ReceiptArrival &arrival, bool internal) {
        validate_identity(identity, limits_);
        if (!internal)
            refuse_reserved_origin(identity);
        validate_facts(facts, limits_);
        validate_arrival(arrival, limits_);
        check_owner(owner_);
        resolve(arrival);
        const auto candidate = next_id();
        if (pending_.size() == pending_.max_size())
            throw std::length_error("Too many pending receipt originals");
        pending_.reserve(pending_.size() + 1);
        const auto encoded = encode_receipt_uint64(candidate);
        QList<QVariant> values{encoded};
        values.append(identity_values(identity));
        values.append(facts_values(facts));
        values.append(arrival_values(arrival));
        const auto insert = insertion("subathon_receipts", original_columns(), std::move(values));
        const SqlStatement update{
            "UPDATE main.subathon_receipt_allocator SET last_allocated=? WHERE singleton=1",
            {encoded}};
        // Reserve tracking and prepare BOTH statements before the first write.
        // After SQL, uint64 push into reserved storage cannot allocate. The guard
        // also covers exceptions crossing actual execute calls after a first write.
        mutate([&] {
            (void)execute(insert);
            (void)execute(update);
            pending_.push_back(candidate);
        });
        return {candidate};
    }
    void append_attempt(core::ReceiptId receipt, const core::ReceiptAttempt &attempt) override {
        append(receipt, attempt, std::nullopt);
    }
    void append(core::ReceiptId receipt, const core::ReceiptAttempt &attempt,
                std::optional<qint64> qualified_ordinal, bool internal = false) {
        if (receipt.value == 0)
            invalid(SqliteReceiptInputError::invalid_receipt_id);
        validate_facts(attempt.observed_facts, limits_);
        validate_arrival(attempt.arrival, limits_);
        int disposition;
        switch (attempt.disposition) {
        case core::ReceiptDisposition::created:
            disposition = 0;
            break;
        case core::ReceiptDisposition::retry:
            disposition = 1;
            break;
        case core::ReceiptDisposition::conflict:
            disposition = 2;
            break;
        default:
            invalid(SqliteReceiptInputError::invalid_disposition);
        }
        check_owner(owner_);
        const auto encoded = encode_receipt_uint64(receipt.value);
        const auto stored = original("receipt_id=?", {encoded});
        if (!stored)
            fail(SqliteReceiptStorageReason::missing_reference);
        if (stored->id != receipt)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        // §3.3 (a), I776A-1: no intake or connector attempt lands on an internal receipt, also
        // when an intake retry finds the existing receipt by identity.
        if (!internal)
            refuse_reserved_origin(stored->identity);
        else if (stored->identity.origin.provider != reserved_internal_provider)
            invalid(SqliteReceiptInputError::invalid_identity);
        const auto ordinal =
            qualified_ordinal ? *qualified_ordinal : next_ordinal(receipt.value, encoded);
        resolve(attempt.arrival);
        QList<QVariant> values{encoded, ordinal};
        values.append(facts_values(attempt.observed_facts));
        values.append(arrival_values(attempt.arrival));
        values.append(disposition);
        const auto insert =
            insertion("subathon_receipt_attempts", attempt_columns(), std::move(values));
        mutate([&] {
            (void)execute(insert);
            if (qualified_ordinal) {
                const auto changed = execute({"SELECT changes()", {}});
                if (changed.size() != 1 || changed.front().front().toLongLong() != 1)
                    fail(SqliteReceiptStorageReason::invalid_stored_data);
            }
            std::erase(pending_, receipt.value); // Trivial erase cannot allocate.
        });
    }
    void commit() override {
        check_owner(owner_);
        if (!pending_.empty()) {
            // A retained wrapper may outlive its work. Use actual rollback here,
            // so stale/terminal/unknown capabilities cannot become a false known
            // incomplete-receipt claim through cleanup's inactive no-op.
            session_.rollback();
            pending_.clear();
            throw SqliteReceiptStorageFailure(SqliteReceiptStorageReason::incomplete_receipt);
        }
        try {
            session_.commit();
        } catch (const SqliteWorkFailure &failure) {
            map_work_failure(failure);
        }
    }

  private:
    SqliteWorkSession session_;
    const SqliteReceiptLimits limits_;
    QThread *const owner_;
    bool owns_session_{false};
    std::vector<std::uint64_t> pending_;

    void cleanup() {
        const auto error = session_.cleanup();
        if (error != WorkError::none)
            throw SqliteWorkFailure(error);
        pending_.clear();
    }
    [[noreturn]] void fail(SqliteReceiptStorageReason reason) {
        cleanup();
        throw SqliteReceiptStorageFailure(reason);
    }
    template <class Operation> void mutate(Operation &&operation) {
        try {
            operation();
        } catch (const SqliteWorkFailure &) {
            throw;
        } catch (const SqliteReceiptStorageFailure &) {
            throw;
        } catch (...) {
            cleanup(); // A caught allocation failure must not leave an untracked write.
            throw;
        }
    }
    SqlRows execute(const SqlStatement &statement) {
        try {
            return session_.execute(statement);
        } catch (const SqliteWorkFailure &failure) {
            // These four known failures already established rollback in the writer;
            // no second control operation is needed to preserve its sticky outcome.
            switch (failure.error()) {
            case WorkError::busy:
            case WorkError::sql_failure:
            case WorkError::resource_limit:
            case WorkError::result_limit:
                pending_.clear();
                break;
            default:
                break;
            }
            map_work_failure(failure);
        }
    }
    bool pending(std::uint64_t value) const {
        return std::find(pending_.begin(), pending_.end(), value) != pending_.end();
    }
    guarded_sql::Bounds bounds() const {
        guarded_sql::Bounds b;
        b.reference = limits_.reference_bytes;
        b.value = limits_.value_bytes;
        return b;
    }
    guarded_sql::Projection projection() const {
        return guarded_sql::Projection::triples(bounds());
    }
    void shape(const SqlRow &row, qsizetype fields) {
        if (row.size() != fields * 3)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
    }
    // STORAGE-025 decoders take their entry and read its own cells (C1); presence
    // reads the typeof companion (C4).
    static bool type_at(const SqlRow &row, qsizetype cell, const char *expected) {
        return row[cell].metaType().id() == QMetaType::QString && row[cell].toString() == expected;
    }
    template <guarded_sql::Kind K> bool null(const SqlRow &row, guarded_sql::Entry<K> e) {
        if (!type_at(row, e.type, "null"))
            return false;
        if (!row[e.value].isNull() || !row[e.length].isNull())
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        return true;
    }
    template <guarded_sql::Kind K>
        requires(K == guarded_sql::Kind::scalar || K == guarded_sql::Kind::computed)
    qint64 integer(const SqlRow &row, guarded_sql::Entry<K> e) {
        const auto &value = row[e.value];
        if (!type_at(row, e.type, "integer") || (value.metaType().id() != QMetaType::Int &&
                                                 value.metaType().id() != QMetaType::LongLong))
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        return value.toLongLong();
    }
    // C4: type, then length and bound, before the value; a withheld value is never read.
    template <guarded_sql::Kind K>
        requires guarded_sql::blob_kind<K>
    std::string string(const SqlRow &row, guarded_sql::Entry<K> e, bool required = false) {
        const auto &value = row[e.value];
        const auto &length = row[e.length];
        if (!type_at(row, e.type, "blob") ||
            (length.metaType().id() != QMetaType::Int &&
             length.metaType().id() != QMetaType::LongLong) ||
            length.toLongLong() < 0)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        const auto size = length.toLongLong();
        if (required && size == 0)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        if (size > e.bound)
            fail(SqliteReceiptStorageReason::result_limit);
        if (!(size == 0 && value.isNull()) &&
            (value.metaType().id() != QMetaType::QByteArray || value.toByteArray().size() != size))
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        const auto data = value.toByteArray();
        return size == 0 ? std::string{} : std::string(data.constData(), size_t(data.size()));
    }
    std::uint64_t id(const SqlRow &row, guarded_sql::Id e) {
        // Wrong ID length is corruption, not a configured value bound.
        if (!type_at(row, e.type, "blob") || row[e.length].toLongLong() != 8)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        const auto raw = string(row, e, true);
        const auto decoded = decode_receipt_uint64(bytes(raw));
        if (decoded == 0)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        return decoded;
    }
    template <guarded_sql::Kind K>
    std::optional<std::string> optional_string(const SqlRow &row, guarded_sql::Entry<K> e) {
        return null(row, e) ? std::nullopt : std::optional<std::string>(string(row, e));
    }
    template <guarded_sql::Kind K>
    std::optional<std::pair<std::string, std::string>>
    group(const SqlRow &row, guarded_sql::Entry<K> a, guarded_sql::Entry<K> b) {
        const bool first = null(row, a), second = null(row, b);
        if (first != second)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        if (first)
            return std::nullopt;
        return std::pair{string(row, a), string(row, b)};
    }
    core::ReceiptFacts read_facts(const SqlRow &row, const FactsEntries &e) {
        core::ReceiptFacts facts;
        facts.event_type = string(row, e.event_type);
        const auto schema = integer(row, e.schema_version);
        if (schema < 0 || std::uint64_t(schema) > std::numeric_limits<std::uint32_t>::max())
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        facts.schema_version = std::uint32_t(schema);
        if (!null(row, e.source_timestamp_utc_ms))
            facts.source_timestamp_utc_ms = integer(row, e.source_timestamp_utc_ms);
        facts.actor_id = optional_string(row, e.actor_id);
        facts.actor_display_name = optional_string(row, e.actor_display_name);
        if (auto money = group(row, e.money_original_decimal, e.money_currency))
            facts.money = core::ReceiptMoney{std::move(money->first), std::move(money->second)};
        if (auto payment = group(row, e.payment_namespace, e.payment_opaque_id))
            facts.payment_reference =
                core::ReceiptLinkReference{std::move(payment->first), std::move(payment->second)};
        if (auto activity = group(row, e.activity_namespace, e.activity_opaque_id))
            facts.activity_reference =
                core::ReceiptLinkReference{std::move(activity->first), std::move(activity->second)};
        return facts;
    }
    core::ReceiptArrival read_arrival(const SqlRow &row, const ArrivalEntries &e,
                                      bool resolve_references = true) {
        core::ReceiptArrival arrival{
            integer(row, e.server_timestamp_utc_ms), string(row, e.connection_ref),
            string(row, e.configuration_ref, true), string(row, e.modifier_context_ref, true)};
        if (resolve_references)
            resolve(arrival, true);
        return arrival;
    }
    void resolve(const core::ReceiptArrival &arrival, bool stored = false) {
        try {
            const SqliteRetainedContextStore retained(
                session_, {limits_.reference_bytes, limits_.value_bytes});
            if (!retained.find({RetainedKind::configuration, arrival.configuration_ref}) ||
                !retained.find({RetainedKind::arrival_context, arrival.modifier_context_ref}))
                fail(stored ? SqliteReceiptStorageReason::invalid_stored_data
                            : SqliteReceiptStorageReason::missing_reference);
        } catch (const RetentionFailure &failure) {
            if (failure.error() == RetentionError::invalid_stored_data)
                throw SqliteReceiptStorageFailure(SqliteReceiptStorageReason::invalid_stored_data);
            if (failure.error() == RetentionError::result_limit)
                throw SqliteReceiptStorageFailure(SqliteReceiptStorageReason::result_limit);
            throw;
        } catch (const SqliteWorkFailure &failure) {
            map_work_failure(failure);
        }
    }
    std::optional<core::ReceiptRecord> original(const QString &where, QList<QVariant> bindings) {
        auto p = projection();
        const auto e = original_entries(p);
        const auto rows =
            execute(p.select("FROM main.subathon_receipts WHERE " + where, std::move(bindings)));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        return decode_original(rows.front(), e, true);
    }
    core::ReceiptRecord decode_original(const SqlRow &row, const OriginalEntries &e,
                                        bool resolve_references) {
        shape(row, 20);
        const core::ReceiptId receipt{id(row, e.receipt_id)};
        core::ReceiptIdentity identity{
            {string(row, e.provider, true), string(row, e.source_account, true)},
            string(row, e.identifier_namespace, true),
            string(row, e.opaque_id, true)};
        auto facts = read_facts(row, e.facts);
        auto arrival = read_arrival(row, e.arrival, resolve_references);
        return core::ReceiptRecord{
            receipt, std::move(identity), std::move(facts), std::move(arrival), {}};
    }
    std::uint64_t next_id() {
        auto allocator = projection();
        const auto singleton = allocator.scalar("singleton");
        const auto last_allocated = allocator.id("last_allocated");
        const auto rows = execute(allocator.select("FROM main.subathon_receipt_allocator"));
        if (rows.size() != 1)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        shape(rows.front(), 2);
        if (integer(rows.front(), singleton) != 1)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        const bool absent = null(rows.front(), last_allocated);
        const auto last = absent ? std::uint64_t(0) : id(rows.front(), last_allocated);
        auto top = projection();
        const auto receipt_id = top.id("receipt_id");
        const auto greatest =
            execute(top.select("FROM main.subathon_receipts ORDER BY receipt_id DESC LIMIT 1"));
        if (greatest.size() > 1 || absent != greatest.isEmpty())
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        if (!greatest.isEmpty()) {
            shape(greatest.front(), 1);
            if (id(greatest.front(), receipt_id) != last)
                fail(SqliteReceiptStorageReason::invalid_stored_data);
        }
        if (last == std::numeric_limits<std::uint64_t>::max())
            fail(SqliteReceiptStorageReason::allocator_exhausted);
        return last + 1;
    }
    qint64 next_ordinal(std::uint64_t receipt, const QByteArray &encoded) {
        // min()/max() of a stored column use the column's own kind (C1).
        auto p = projection();
        const auto total = p.computed("COUNT(*)");
        const auto first = p.scalar("MIN(ordinal)");
        const auto last = p.scalar("MAX(ordinal)");
        const auto bad =
            p.computed("COUNT(CASE WHEN typeof(ordinal)<>'integer' OR ordinal<=0 THEN 1 END)");
        const auto rows =
            execute(p.select("FROM main.subathon_receipt_attempts WHERE receipt_id=?", {encoded}));
        if (rows.size() != 1)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        const auto &row = rows.front();
        shape(row, 4);
        const auto count = integer(row, total);
        if (count < 0 || integer(row, bad) != 0)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        if (count == 0) {
            if (!null(row, first) || !null(row, last) || !pending(receipt))
                fail(SqliteReceiptStorageReason::invalid_stored_data);
            return 1;
        }
        const auto minimum = integer(row, first), maximum = integer(row, last);
        if (minimum != 1 || maximum != count)
            fail(SqliteReceiptStorageReason::invalid_stored_data);
        if (maximum == std::numeric_limits<qint64>::max())
            fail(SqliteReceiptStorageReason::attempt_order_exhausted);
        return maximum + 1;
    }
};
} // namespace

QByteArray encode_receipt_uint64(std::uint64_t value) {
    QByteArray encoded(8, '\0');
    for (unsigned i = 0; i < 8; ++i)
        encoded[qsizetype(i)] = char((value >> (8 * (7 - i))) & 0xff);
    return encoded;
}
std::uint64_t decode_receipt_uint64(const QByteArray &encoded) {
    if (encoded.isNull() || encoded.size() != 8)
        invalid(SqliteReceiptInputError::invalid_codec);
    std::uint64_t value = 0;
    for (const auto byte : encoded)
        value = (value << 8) | static_cast<unsigned char>(byte);
    return value;
}
MigrationManifest receipt_repository_manifest() {
    auto manifest = retained_context_manifest();
    MigrationStep step;
    step.version = 2;
    step.id = "identified-receipts-v1";
    for (const auto &sql : migration_sql)
        step.sql.append(sql);
    step.expected_schema = manifest.steps.front().expected_schema;
    step.expected_schema.append(
        {"table", "subathon_receipt_allocator", "subathon_receipt_allocator", migration_sql[0]});
    step.expected_schema.append(
        {"table", "subathon_receipts", "subathon_receipts", migration_sql[1]});
    step.expected_schema.append(
        {"table", "subathon_receipt_attempts", "subathon_receipt_attempts", migration_sql[2]});
    step.expected_schema.append({"index", "sqlite_autoindex_subathon_receipt_attempts_1",
                                 "subathon_receipt_attempts", std::nullopt});
    step.expected_schema.append(
        {"index", "sqlite_autoindex_subathon_receipts_1", "subathon_receipts", std::nullopt});
    step.expected_schema.append(
        {"index", "sqlite_autoindex_subathon_receipts_2", "subathon_receipts", std::nullopt});
    // These fixed approved object names are ASCII and unique by type/name.
    std::sort(step.expected_schema.begin(), step.expected_schema.end(),
              [](const auto &a, const auto &b) {
                  return a.type < b.type || (a.type == b.type && a.name < b.name);
              });
    manifest.steps.append(std::move(step));
    manifest.supported_starting_versions = {0, 1, 2};
    return manifest;
}
SqliteReceiptRepository::SqliteReceiptRepository(SqliteWorkContext context,
                                                 SqliteReceiptLimits limits)
    : capability_(std::move(context)), construction_thread_(QThread::currentThread()),
      limits_(limits) {}
SqliteReceiptRepository::SqliteReceiptRepository(AdoptActiveReceiptSessionTag,
                                                 SqliteWorkSession session,
                                                 SqliteReceiptLimits limits)
    : capability_(std::move(session)), construction_thread_(QThread::currentThread()),
      limits_(limits) {}
std::unique_ptr<ReceiptTransaction> SqliteReceiptRepository::begin() {
    validate_options(limits_);
    check_owner(construction_thread_);
    if (begun_)
        invalid(SqliteReceiptInputError::already_begun);
    // Allocation cannot strand a begun session or take adoption authority before
    // the wrapper exists. Attachment and the unique_ptr conversion cannot allocate.
    auto transaction = std::make_unique<SqliteReceiptTransaction>(limits_, construction_thread_);
    if (const auto *context = std::get_if<SqliteWorkContext>(&capability_)) {
        begun_ = true;
        try {
            transaction->adopt(context->begin());
        } catch (const SqliteWorkFailure &failure) {
            map_work_failure(failure);
        }
    } else {
        transaction->adopt(std::get<SqliteWorkSession>(capability_));
        begun_ = true;
    }
    return transaction;
}
std::optional<core::ReceiptRecord> read_receipt(const SqliteWorkSession &session,
                                                core::ReceiptId id) {
    SqliteReceiptTransaction reader({}, QThread::currentThread());
    return reader.read_selected(session, id);
}
std::optional<ReceiptObservation> read_receipt_observation(const SqliteWorkSession &session,
                                                           core::ReceiptId receipt,
                                                           qint64 ordinal) {
    if (receipt.value == 0 || ordinal <= 0)
        return {};
    SqliteReceiptTransaction reader({}, QThread::currentThread());
    return reader.read_observation(session, receipt, ordinal);
}

QStringList receipt_observation_columns(bool attempt) {
    return attempt ? attempt_columns() : original_columns();
}

ReceiptObservation decode_receipt_observation(core::ReceiptId receipt, qint64 ordinal,
                                              const SqlRow &original, const SqlRow &attempt) {
    SqliteReceiptTransaction decoder({}, QThread::currentThread());
    return decoder.decode_observation(receipt, ordinal, original, attempt);
}

std::array<SqlRow, 2> managed_receipt_projection(const core::ReceiptInput &input,
                                                 const core::ReceiptRecord *prior) {
    const auto id = encode_receipt_uint64(prior ? prior->id.value : 1);
    SqlRow original{id};
    original.append(identity_values(prior ? prior->identity : input.identity));
    original.append(facts_values(prior ? prior->original_facts : input.facts));
    original.append(arrival_values(prior ? prior->original_arrival : input.arrival));

    SqlRow attempt{id, 1}; // The ordinal's integer value has no bearing on its charge.
    attempt.append(facts_values(input.facts));
    attempt.append(arrival_values(input.arrival));
    attempt.append(0); // The disposition is likewise a fixed-width integer cell.
    return {std::move(original), std::move(attempt)};
}

bool preflight_managed_receipt_binds(const core::ReceiptInput &input, bool creates_receipt,
                                     qsizetype &remaining) {
    try {
        validate_facts(input.facts, {});
        validate_arrival(input.arrival, {});
    } catch (const SqliteReceiptInputFailure &) {
        return false;
    }
    const auto account = [&](const QList<QVariant> &values) {
        return std::all_of(values.begin(), values.end(), [&](const QVariant &value) {
            return detail::consume_value(remaining, value);
        });
    };
    const auto id = encode_receipt_uint64(1); // Every receipt ID has this width.
    const auto facts = facts_values(input.facts);
    const auto arrival = arrival_values(input.arrival);
    if (creates_receipt && (!account({id, id}) || !account(identity_values(input.identity)) ||
                            !account(facts) || !account(arrival)))
        return false;
    return account({id, 1, 0}) && account(facts) && account(arrival);
}

InternalReceiptWrite write_internal_receipt(const SqliteWorkSession &session,
                                            const core::ReceiptIdentity &identity,
                                            const core::ReceiptFacts &facts,
                                            const core::ReceiptArrival &arrival) {
    SqliteReceiptTransaction owner({}, QThread::currentThread());
    owner.attach(session);
    return owner.write_internal(identity, facts, arrival);
}

ManagedReceiptWrite write_managed_receipt(const SqliteWorkSession &session,
                                          const core::ReceiptInput &input,
                                          const ReceiptPreparation &preparation,
                                          const ReceiptExtension &extension) {
    refuse_reserved_origin(input.identity); // Before any read or extension work.
    SqliteReceiptTransaction owner({}, QThread::currentThread());
    owner.adopt(session);
    const auto prior = owner.find_original(input.identity);
    const auto ordinal = prior ? owner.managed_ordinal(prior->id) : std::optional<qint64>{1};
    if (!ordinal)
        return {ManagedReceiptStatus::ordinal_limit};
    if (!owner.prepare_extension(preparation, prior ? &*prior : nullptr))
        return {ManagedReceiptStatus::rolled_back};
    const auto receipt =
        prior ? prior->id : owner.create(input.identity, input.facts, input.arrival);
    const auto disposition = !prior ? core::ReceiptDisposition::created
                             : prior->original_facts == input.facts
                                 ? core::ReceiptDisposition::retry
                                 : core::ReceiptDisposition::conflict;
    owner.append(receipt, {input.arrival, input.facts, disposition}, ordinal);
    if (!owner.stage_extension(extension, receipt, *ordinal, disposition))
        return {ManagedReceiptStatus::rolled_back};
    owner.commit();
    return {ManagedReceiptStatus::committed, receipt, *ordinal};
}

} // namespace subathon::server
