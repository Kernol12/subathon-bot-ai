// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_connector_intake_holds.hpp"

#include "sqlite_connector_intake_private.hpp"
#include "sqlite_migration_inspection.hpp"

#include <QCryptographicHash>
#include <subathon/core/exact_decimal.hpp>
#include <subathon/server/sqlite_receipts.hpp>

namespace subathon::server::connector_intake::holds {
namespace {

constexpr qsizetype raw_amount_limit = 262144; // H7
constexpr qsizetype head_bytes = 512;          // H5 storage bound
constexpr qint64 stream_holds = 256;           // H7
constexpr qint64 installation_holds = 1024;    // H7

QByteArray blob(const std::string &value) {
    return QByteArray(value.data(), static_cast<qsizetype>(value.size()));
}

// The exact-decimal-v1 l.46 grammar over every byte (H4 step 2).
bool grammatical(QByteArrayView token) {
    qsizetype i = 0;
    const auto digit = [&](qsizetype at) {
        return at < token.size() && token[at] >= '0' && token[at] <= '9';
    };
    const auto digits = [&] {
        if (!digit(i))
            return false;
        while (digit(i))
            ++i;
        return true;
    };
    if (i < token.size() && token[i] == '-')
        ++i;
    if (i < token.size() && token[i] == '0')
        ++i;
    else if (!(i < token.size() && token[i] >= '1' && token[i] <= '9') || !digits())
        return false;
    if (i < token.size() && token[i] == '.' && (++i, !digits()))
        return false;
    if (i < token.size() && (token[i] == 'e' || token[i] == 'E')) {
        ++i;
        if (i < token.size() && (token[i] == '+' || token[i] == '-'))
            ++i;
        if (!digits())
            return false;
    }
    return i == token.size();
}

QList<QVariant> key_values(const Scope &scope, const QByteArray &key) {
    auto values = detail::scope_bindings(scope);
    values.append(key);
    return values;
}

QList<QVariant> identity_values(const core::ReceiptIdentity &identity) {
    return {blob(identity.origin.provider), blob(identity.origin.source_account),
            blob(identity.identifier_namespace), blob(identity.opaque_id)};
}

QList<QVariant> payment_key(const core::ReceiptOrigin &origin,
                            const core::ReceiptLinkReference &payment) {
    return {blob(origin.provider), blob(origin.source_account), blob(payment.identifier_namespace),
            blob(payment.opaque_id)};
}

bool registered(const SqliteWorkSession &session, const QList<QVariant> &key) {
    return !session
                .execute({"SELECT 1 FROM main.subathon_intake_payment_keys INDEXED BY "
                          "sqlite_autoindex_subathon_intake_payment_keys_1 WHERE "
                          "origin_provider=? AND origin_account=? AND payment_namespace=? AND "
                          "payment_opaque_id=? LIMIT 1",
                          key})
                .isEmpty();
}

// The held reason-1 rows of a stream and of the installation, each read only up to one past
// its cap through subathon_intake_hold_budget.
bool cap_available(const SqliteWorkSession &session, const Scope &scope) {
    const auto stream = session.execute(
        {"SELECT count(*) FROM (SELECT 1 FROM main.subathon_intake_holds INDEXED BY "
         "subathon_intake_hold_budget WHERE installation=? AND provider=? AND account=? AND "
         "stream=? AND reason=1 LIMIT 257)",
         detail::scope_bindings(scope)});
    if (stream.front().front().toLongLong() >= stream_holds)
        return false;
    const auto installation = session.execute(
        {"SELECT count(*) FROM (SELECT 1 FROM main.subathon_intake_holds INDEXED BY "
         "subathon_intake_hold_budget WHERE installation=? AND reason=1 LIMIT 1025)",
         {scope.installation}});
    return installation.front().front().toLongLong() < installation_holds;
}

bool bounded_ref(const std::string &value) {
    return !value.empty() && value.size() <= static_cast<size_t>(detail::reference_limit);
}

} // namespace

bool available(const SqliteWorkSession &session) {
    return server::detail::CatalogWriterAccess::verified_release(session) ||
           server::detail::CatalogWriterAccess::verified_v28(session) ||
           server::detail::CatalogWriterAccess::verified_v29(session) ||
           server::detail::CatalogWriterAccess::verified_v30(session) ||
           server::detail::CatalogWriterAccess::verified_v31(session) ||
           server::detail::CatalogWriterAccess::verified_v32(session) ||
           server::detail::CatalogWriterAccess::verified_v33(session) ||
           server::detail::CatalogWriterAccess::verified_v34(session) ||
           server::detail::CatalogWriterAccess::verified_v35(session) ||
           server::detail::CatalogWriterAccess::verified_v36(session) ||
           server::detail::CatalogWriterAccess::verified_v37(session) ||
           server::detail::CatalogWriterAccess::verified_v38(session);
}

Amount classify(const QByteArray &token) {
    if (token.size() > raw_amount_limit)
        return Amount::too_long;
    if (token.size() > qsizetype(core::maximum_decimal_bytes))
        return grammatical(token) ? Amount::overflow : Amount::malformed;
    try {
        (void)core::parse_decimal(token.toStdString());
    } catch (const std::length_error &) {
        return Amount::overflow;
    } catch (const std::invalid_argument &) {
        // No overflow: the ordinary path refuses or keeps it as today (H4 step 3).
    }
    return Amount::ordinary;
}

AtKey overflow_at(const SqliteWorkSession &session, const Scope &scope, const QByteArray &key,
                  const Overflow *candidate) {
    const auto rows = session.execute(
        {"SELECT origin_provider,origin_account,identifier_namespace,opaque_id,payment_namespace,"
         "payment_opaque_id,currency,amount_length,amount_sha256 FROM main.subathon_intake_holds "
         "INDEXED BY sqlite_autoindex_subathon_intake_holds_1 WHERE installation=? AND "
         "provider=? AND account=? AND stream=? AND intake_ref=? AND reason=1 LIMIT 1",
         key_values(scope, key)});
    if (rows.isEmpty())
        return AtKey::free;
    if (!candidate)
        return AtKey::other;
    const auto &r = rows.front();
    const auto &c = *candidate;
    const QVariant payment_namespace =
        c.payment ? QVariant(blob(c.payment->identifier_namespace)) : QVariant();
    const QVariant payment_id = c.payment ? QVariant(blob(c.payment->opaque_id)) : QVariant();
    const bool same =
        SqlRow{r[0], r[1], r[2], r[3]} == SqlRow(identity_values(c.identity)) &&
        r[4].isNull() == !c.payment && r[5].isNull() == !c.payment &&
        (!c.payment || (r[4] == payment_namespace && r[5] == payment_id)) &&
        r[6].toByteArray() == c.currency && r[7].toLongLong() == c.amount.size() &&
        r[8].toByteArray() == QCryptographicHash::hash(c.amount, QCryptographicHash::Sha256);
    return same ? AtKey::same : AtKey::other;
}

bool entry_at(const SqliteWorkSession &session, const Scope &scope, const QByteArray &key) {
    return !session
                .execute({"SELECT 1 FROM main.subathon_intake_entries INDEXED BY "
                          "sqlite_autoindex_subathon_intake_entries_1 WHERE installation=? AND "
                          "provider=? AND account=? AND stream=? AND intake_ref=? LIMIT 1",
                          key_values(scope, key)})
                .isEmpty();
}

bool identity_held(const SqliteWorkSession &session, const core::ReceiptIdentity &identity) {
    return !session
                .execute({"SELECT 1 FROM main.subathon_intake_holds INDEXED BY "
                          "subathon_intake_hold_identity WHERE origin_provider=? AND "
                          "origin_account=? AND identifier_namespace=? AND opaque_id=? AND "
                          "reason=1 LIMIT 1",
                          identity_values(identity)})
                .isEmpty();
}

bool received(const SqliteWorkSession &session, const core::ReceiptIdentity &identity) {
    return !session
                .execute({"SELECT 1 FROM main.subathon_receipts INDEXED BY "
                          "sqlite_autoindex_subathon_receipts_2 WHERE provider=? AND "
                          "source_account=? AND identifier_namespace=? AND opaque_id=? LIMIT 1",
                          identity_values(identity)})
                .isEmpty();
}

bool repeated(const SqliteWorkSession &session, core::ReceiptId receipt) {
    return !session
                .execute({"SELECT 1 FROM main.subathon_intake_holds INDEXED BY "
                          "sqlite_autoindex_subathon_intake_holds_2 WHERE receipt_id=? LIMIT 1",
                          {encode_receipt_uint64(receipt.value)}})
                .isEmpty();
}

bool register_receipt(const SqliteWorkSession &session, const Scope &scope, const QByteArray &key,
                      core::ReceiptId receipt, const core::ReceiptOrigin &origin,
                      const core::ReceiptLinkReference &payment) {
    const auto id = encode_receipt_uint64(receipt.value);
    auto values = payment_key(origin, payment);
    if (!registered(session, values)) {
        values.append(id);
        (void)session.execute({"INSERT INTO main.subathon_intake_payment_keys(origin_provider,"
                               "origin_account,payment_namespace,payment_opaque_id,receipt_id) "
                               "VALUES(?,?,?,?,?)",
                               values});
        detail::require_changed_one(session);
        return false;
    }
    auto row = key_values(scope, key);
    row.append(id);
    (void)session.execute({"INSERT INTO main.subathon_intake_holds(installation,provider,account,"
                           "stream,intake_ref,reason,receipt_id) VALUES(?,?,?,?,?,0,?)",
                           row});
    detail::require_changed_one(session);
    return true;
}

Write write_overflow(const SqliteWorkSession &session, const Scope &scope, const QByteArray &key,
                     const Overflow &overflow) {
    const auto &arrival = overflow.arrival;
    const auto &identity = overflow.identity;
    const auto &payment = overflow.payment;
    // Every reason-1 field within its §4 bound (H7: "every reason-1 field is length-bounded").
    if (!detail::bounded(key, detail::reference_limit) ||
        !detail::bounded(overflow.currency, detail::reference_limit) ||
        !bounded_ref(identity.origin.provider) || !bounded_ref(identity.origin.source_account) ||
        !bounded_ref(identity.identifier_namespace) || !bounded_ref(identity.opaque_id) ||
        (payment &&
         (!bounded_ref(payment->identifier_namespace) || !bounded_ref(payment->opaque_id))) ||
        arrival.connection_ref.size() > static_cast<size_t>(detail::reference_limit))
        return Write::limit;
    const SqliteRetainedContextStore retained(session);
    if (!bounded_ref(arrival.configuration_ref) || !bounded_ref(arrival.modifier_context_ref) ||
        !retained.find({RetainedKind::configuration, arrival.configuration_ref}) ||
        !retained.find({RetainedKind::arrival_context, arrival.modifier_context_ref}))
        return Write::conflict;
    if (!cap_available(session, scope))
        return Write::full;
    auto row = key_values(scope, key);
    row.append(identity_values(identity));
    row.append({payment ? QVariant(blob(payment->identifier_namespace)) : QVariant(),
                payment ? QVariant(blob(payment->opaque_id)) : QVariant(),
                qint64(arrival.server_timestamp_utc_ms), blob(arrival.connection_ref),
                blob(arrival.configuration_ref), blob(arrival.modifier_context_ref),
                overflow.currency, qint64(overflow.amount.size()),
                overflow.amount.first(std::min(overflow.amount.size(), head_bytes)),
                QCryptographicHash::hash(overflow.amount, QCryptographicHash::Sha256)});
    (void)session.execute(
        {"INSERT INTO main.subathon_intake_holds(installation,provider,account,stream,intake_ref,"
         "reason,origin_provider,origin_account,identifier_namespace,opaque_id,payment_namespace,"
         "payment_opaque_id,arrival_ms,connection_ref,configuration_ref,modifier_context_ref,"
         "currency,amount_length,amount_head,amount_sha256) "
         "VALUES(?,?,?,?,?,1,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
         row});
    detail::require_changed_one(session);
    if (payment) {
        auto values = payment_key(identity.origin, *payment);
        if (!registered(session, values)) {
            values.append(key_values(scope, key));
            (void)session.execute(
                {"INSERT INTO main.subathon_intake_payment_keys(origin_provider,origin_account,"
                 "payment_namespace,payment_opaque_id,installation,provider,account,stream,"
                 "intake_ref) VALUES(?,?,?,?,?,?,?,?,?)",
                 values});
            detail::require_changed_one(session);
        }
    }
    return Write::held;
}

} // namespace subathon::server::connector_intake::holds
