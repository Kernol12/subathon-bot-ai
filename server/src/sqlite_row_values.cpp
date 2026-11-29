// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_row_values_p.hpp"
#include <subathon/server/sqlite_retained_context.hpp>

namespace subathon::server::sqlite_row_values {
using namespace core;

const QStringList receipt_columns{"receipt_id",
                                  "provider",
                                  "source_account",
                                  "identifier_namespace",
                                  "opaque_id",
                                  "event_type",
                                  "schema_version",
                                  "source_timestamp_utc_ms",
                                  "actor_id",
                                  "actor_display_name",
                                  "money_original_decimal",
                                  "money_currency",
                                  "payment_namespace",
                                  "payment_opaque_id",
                                  "activity_namespace",
                                  "activity_opaque_id",
                                  "server_timestamp_utc_ms",
                                  "connection_ref",
                                  "configuration_ref",
                                  "modifier_context_ref"};

const QStringList condition_columns{"monetary",        "original_decimal",   "currency",
                                    "resolution_ref",  "missing_rate",       "review",
                                    "evidence_policy", "policy_ref",         "decision_choice",
                                    "decision_ref",    "decision_actor_ref", "application",
                                    "reversal",        "settlement"};

const QStringList activity_columns{"activity_provider", "activity_source_account",
                                   "activity_namespace", "activity_id"};

QStringList contribution_columns() {
    QStringList columns{"contribution_id", "original_receipt_id"};
    columns.append(activity_columns);
    columns.append("payment_evidence");
    columns.append(condition_columns);
    return columns;
}

QStringList observation_columns() {
    QStringList columns{"receipt_id", "contribution_id", "kind", "evidence"};
    columns.append(activity_columns);
    columns.append("verification_ref");
    for (const auto &column : condition_columns)
        columns.append("support_" + column);
    return columns;
}

QString projection(const QStringList &columns) {
    QStringList fields;
    for (const auto &column : columns) {
        fields.append(column);
        fields.append("typeof(" + column + ")");
        fields.append("length(" + column + ")");
    }
    return fields.join(',');
}

SqlStatement insertion(const QString &table, const QStringList &columns, QList<QVariant> values) {
    QStringList marks;
    for (qsizetype i = 0; i < columns.size(); ++i)
        marks.append("?");
    return {"INSERT INTO main." + table + "(" + columns.join(',') + ") VALUES (" + marks.join(',') +
                ")",
            std::move(values)};
}

QByteArray bytes(std::string_view value) {
    return value.empty() ? QByteArray("", 0) : QByteArray(value.data(), qsizetype(value.size()));
}

bool bounded(std::string_view v, qsizetype n, bool required) {
    return (!required || !v.empty()) && v.size() <= size_t(n);
}

QList<QVariant> condition_values(const core::ContributionConditions &c) {
    const auto &v = c.valuation;
    const auto &a = c.evidence_admission;
    return {int(v.monetary),
            v.original_money ? QVariant(bytes(v.original_money->original_decimal)) : QVariant{},
            v.original_money ? QVariant(bytes(v.original_money->currency)) : QVariant{},
            v.resolution_ref ? QVariant(bytes(*v.resolution_ref)) : QVariant{},
            int(v.missing_rate),
            int(c.review),
            int(a.policy),
            bytes(a.policy_ref),
            a.review_decision ? QVariant(int(a.review_decision->choice)) : QVariant{},
            a.review_decision ? QVariant(bytes(a.review_decision->decision_ref)) : QVariant{},
            a.review_decision ? QVariant(bytes(a.review_decision->actor_ref)) : QVariant{},
            int(c.application),
            int(c.reversal),
            int(c.settlement)};
}

bool valid_receipt_fields(const ContributionReceipt &receipt, qsizetype reference_bytes,
                          qsizetype value_bytes) {
    const auto &k = receipt.identity;
    const auto &f = receipt.facts;
    const auto &a = receipt.arrival;
    const auto optional = [&](const std::optional<std::string> &v) {
        return !v || bounded(*v, value_bytes);
    };
    const auto link = [&](const std::optional<core::ReceiptLinkReference> &v) {
        return !v || (bounded(v->identifier_namespace, reference_bytes) &&
                      bounded(v->opaque_id, reference_bytes));
    };
    return !(!bounded(k.origin.provider, reference_bytes, true) ||
             !bounded(k.origin.source_account, reference_bytes, true) ||
             !bounded(k.identifier_namespace, reference_bytes, true) ||
             !bounded(k.opaque_id, reference_bytes, true) || !bounded(f.event_type, value_bytes) ||
             !optional(f.actor_id) || !optional(f.actor_display_name) ||
             (f.money && (!bounded(f.money->original_decimal, value_bytes) ||
                          !bounded(f.money->currency, value_bytes))) ||
             !link(f.payment_reference) || !link(f.activity_reference) ||
             !bounded(a.connection_ref, reference_bytes) ||
             !bounded(a.configuration_ref, reference_bytes, true) ||
             !bounded(a.modifier_context_ref, reference_bytes, true));
}

template <class E> bool enum_in(E value, int maximum) {
    return int(value) >= 0 && int(value) <= maximum;
}

bool valid_conditions(const core::ContributionConditions &c, qsizetype reference_bytes,
                      qsizetype value_bytes) {
    const auto &v = c.valuation;
    const auto &a = c.evidence_admission;
    return !(!enum_in(c.review, 3) || !enum_in(a.policy, 2) || !enum_in(c.application, 1) ||
             !enum_in(c.reversal, 2) || !enum_in(c.settlement, 1) ||
             (v.original_money && (!bounded(v.original_money->original_decimal, value_bytes) ||
                                   !bounded(v.original_money->currency, value_bytes))) ||
             (v.resolution_ref && !bounded(*v.resolution_ref, reference_bytes)) ||
             !bounded(a.policy_ref, reference_bytes) ||
             (a.review_decision && (!enum_in(a.review_decision->choice, 1) ||
                                    !bounded(a.review_decision->decision_ref, reference_bytes) ||
                                    !bounded(a.review_decision->actor_ref, reference_bytes))));
}

bool arrival_refs_exist(const SqliteWorkSession &session, const core::ReceiptArrival &arrival,
                        qsizetype reference_bytes, qsizetype value_bytes) {
    const SqliteRetainedContextStore retained(session, {reference_bytes, value_bytes});
    return retained.find({RetainedKind::configuration, arrival.configuration_ref}) &&
           retained.find({RetainedKind::arrival_context, arrival.modifier_context_ref});
}

SqlRows execute_owning(SqliteWorkSession &session, const SqlStatement &s, bool &wrote,
                       void (*map_failure)(const SqliteWorkFailure &)) {
    try {
        return session.execute(s);
    } catch (const SqliteWorkFailure &e) {
        // These writer failures already rolled back. Clear the tracking flag
        // before the mapped exception can allocate.
        switch (e.error()) {
        case WorkError::busy:
        case WorkError::sql_failure:
        case WorkError::resource_limit:
        case WorkError::result_limit:
            wrote = false;
            break;
        default:
            break;
        }
        map_failure(e);
        throw;
    }
}

} // namespace subathon::server::sqlite_row_values
