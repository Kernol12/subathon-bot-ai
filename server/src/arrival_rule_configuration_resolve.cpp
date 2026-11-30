// SPDX-License-Identifier: GPL-3.0-or-later
// API-036 (#944) resolver: the RuleConfiguration that was in force when a receipt
// arrived. Contract r5 rule 4 with notes K01-K03 of tests PR #958.
#include <subathon/server/arrival_rule_configuration.hpp>

#include "sqlite_receipt_read.hpp"

#include <subathon/server/sqlite_retained_context.hpp>

namespace subathon::server {
namespace {
constexpr qsizetype receipt_reference_limit = SqliteReceiptLimits{}.reference_bytes;

// Stored-data refusals settle the unit first, as the stores do; an uncertain
// cleanup outranks the local error.
template <class Failure>
[[noreturn]] void stored_failure(const SqliteWorkSession &session, const Failure &failure) {
    const auto cleanup = session.cleanup();
    if (cleanup != WorkError::none)
        throw SqliteWorkFailure(cleanup);
    throw failure;
}
[[noreturn]] void invalid_receipt(const SqliteWorkSession &session) {
    stored_failure(session,
                   SqliteReceiptStorageFailure(SqliteReceiptStorageReason::invalid_stored_data));
}
[[noreturn]] void invalid_retained(const SqliteWorkSession &session) {
    stored_failure(session, RetentionFailure(RetentionError::invalid_stored_data));
}

// K02 step 1: the original arrival's configuration_ref from subathon_receipts, never
// a later attempt's. A wrongly typed or sized value is a malformed receipt row (K01).
std::optional<QByteArray> original_configuration_ref(const SqliteWorkSession &session,
                                                     core::ReceiptId receipt) {
    const auto rows = session.execute(
        {"SELECT CASE WHEN typeof(configuration_ref)='blob' AND "
         "length(configuration_ref) BETWEEN 1 AND ? THEN configuration_ref END "
         "FROM main.subathon_receipts WHERE receipt_id=? LIMIT 2",
         {receipt_reference_limit, encode_receipt_uint64(receipt.value)}});
    if (rows.isEmpty())
        return std::nullopt;
    if (rows.size() != 1 || rows.front().size() != 1 ||
        rows.front().front().metaType().id() != QMetaType::QByteArray ||
        rows.front().front().toByteArray().isEmpty())
        invalid_receipt(session);
    return rows.front().front().toByteArray();
}

// K02 step 2: the guarded retained read. Type, length and the first four bytes are
// selected in SQL; the document itself only when it is a BLOB within the limit, so
// no unbounded value is fetched and the writer's result budget is never tripped.
// Returns nullopt for a document that is not RCF1 (not_recorded).
std::optional<core::RuleConfiguration> recorded_configuration(const SqliteWorkSession &session,
                                                              const QByteArray &reference) {
    const auto limit = rule_configuration_document_limit();
    const auto rows = session.execute(
        {"SELECT typeof(document),"
         "CASE WHEN typeof(document)='blob' THEN length(document) END,"
         "CASE WHEN typeof(document)='blob' THEN substr(document,1,4) END,"
         "CASE WHEN typeof(document)='blob' AND length(document)<=? THEN document END "
         "FROM main.subathon_retained_configurations WHERE reference=? LIMIT 2",
         {limit, reference}});
    if (rows.size() != 1 || rows.front().size() != 4) // Dangling or duplicated row.
        invalid_retained(session);
    const auto &row = rows.front();
    if (row[0].metaType().id() != QMetaType::QString || row[0].toString() != "blob")
        invalid_retained(session);
    if (row[2].toByteArray() != "RCF1")
        return std::nullopt;
    const auto length = row[1].toLongLong();
    if (length > limit || row[3].metaType().id() != QMetaType::QByteArray ||
        row[3].toByteArray().size() != length)
        invalid_retained(session);
    try {
        auto configuration = decode_rule_configuration(row[3].toByteArray());
        if (QByteArray::fromStdString(configuration.data().configuration_ref) != reference)
            invalid_retained(session);
        return configuration;
    } catch (const RuleConfigurationCodecFailure &) {
        invalid_retained(session);
    }
}
} // namespace

// Call order K02 (944.17): (1) the receipt's own original configuration_ref,
// (2) the guarded retained read and RCF1 checks, (3) only then the shipped receipt
// read, on every non-throwing path, so a malformed receipt row surfaces its own
// SqliteReceiptStorageFailure (K01). For a non-RCF1 document, step 3's fetch is the
// shipped reader's existing bounded behaviour (K03).
ArrivalRuleConfiguration resolve_arrival_rule_configuration(const SqliteWorkSession &session,
                                                            core::ReceiptId receipt) {
    const auto reference = original_configuration_ref(session, receipt);
    const auto configuration =
        reference ? recorded_configuration(session, *reference) : std::nullopt;
    const auto observation = read_receipt_observation(session, receipt, 1);
    if (!reference)
        return {ArrivalRuleConfigurationStatus::missing_receipt, std::nullopt};
    if (!observation ||
        QByteArray::fromStdString(observation->original.original_arrival.configuration_ref) !=
            *reference)
        invalid_receipt(session);
    if (!configuration)
        return {ArrivalRuleConfigurationStatus::not_recorded, std::nullopt};
    return {ArrivalRuleConfigurationStatus::resolved, configuration};
}
} // namespace subathon::server
