// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_row_values_p.hpp"
#include "sqlite_migration_inspection.hpp"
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

ConditionEntries condition_entries(guarded_sql::Projection &p, const QString &prefix) {
    [[maybe_unused]] const auto from = p.size();
    ConditionEntries e;
    e.monetary = p.scalar(prefix + "monetary");
    e.original_decimal = p.value(prefix + "original_decimal");
    e.currency = p.value(prefix + "currency");
    e.resolution_ref = p.ref(prefix + "resolution_ref");
    e.missing_rate = p.scalar(prefix + "missing_rate");
    e.review = p.scalar(prefix + "review");
    e.evidence_policy = p.scalar(prefix + "evidence_policy");
    e.policy_ref = p.ref(prefix + "policy_ref");
    e.decision_choice = p.scalar(prefix + "decision_choice");
    e.decision_ref = p.ref(prefix + "decision_ref");
    e.decision_actor_ref = p.ref(prefix + "decision_actor_ref");
    e.application = p.scalar(prefix + "application");
    e.reversal = p.scalar(prefix + "reversal");
    e.settlement = p.scalar(prefix + "settlement");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, condition_columns, prefix);
    return e;
}

ActivityEntries activity_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    ActivityEntries e;
    e.provider = p.ref("activity_provider");
    e.source_account = p.ref("activity_source_account");
    e.identifier_namespace = p.ref("activity_namespace");
    e.id = p.ref("activity_id");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, activity_columns);
    return e;
}

ReceiptEntries receipt_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    ReceiptEntries e;
    e.receipt_id = p.id("receipt_id");
    e.provider = p.ref("provider");
    e.source_account = p.ref("source_account");
    e.identifier_namespace = p.ref("identifier_namespace");
    e.opaque_id = p.ref("opaque_id");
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
    e.server_timestamp_utc_ms = p.scalar("server_timestamp_utc_ms");
    e.connection_ref = p.ref("connection_ref");
    e.configuration_ref = p.ref("configuration_ref");
    e.modifier_context_ref = p.ref("modifier_context_ref");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, receipt_columns);
    return e;
}

ContributionEntries contribution_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    ContributionEntries e;
    e.contribution_id = p.id("contribution_id");
    e.original_receipt_id = p.id("original_receipt_id");
    e.activity = activity_entries(p);
    e.payment_evidence = p.scalar("payment_evidence");
    e.conditions = condition_entries(p);
    GUARDED_SQL_EXPECT_COLUMNS(p, from, contribution_columns());
    return e;
}

ObservationEntries observation_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    ObservationEntries e;
    e.receipt_id = p.id("receipt_id");
    e.contribution_id = p.id("contribution_id");
    e.kind = p.scalar("kind");
    e.evidence = p.scalar("evidence");
    e.activity = activity_entries(p);
    e.verification_ref = p.ref("verification_ref");
    e.support = condition_entries(p, "support_");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, observation_columns());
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
    const auto &s = c.settlement_admission;
    // Correction 1 and Clarification 1.1: the settlement admission's codes and references,
    // and never `clear` with refund_coverage_unverified.
    if (!enum_in(s.policy, 2) || !enum_in(s.reason, 1) || !bounded(s.policy_ref, reference_bytes) ||
        (s.review_decision && (!enum_in(s.review_decision->choice, 1) ||
                               !bounded(s.review_decision->decision_ref, reference_bytes) ||
                               !bounded(s.review_decision->actor_ref, reference_bytes))) ||
        (c.settlement == core::SettlementGate::clear &&
         s.reason == core::UnresolvedSettlementReason::refund_coverage_unverified))
        return false;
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

const QStringList settlement_columns{"policy",          "policy_ref",   "reason",
                                     "decision_choice", "decision_ref", "decision_actor_ref"};

SettlementEntries settlement_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    SettlementEntries e;
    e.policy = p.scalar("policy");
    e.policy_ref = p.ref("policy_ref");
    e.reason = p.scalar("reason");
    e.decision_choice = p.scalar("decision_choice");
    e.decision_ref = p.ref("decision_ref");
    e.decision_actor_ref = p.ref("decision_actor_ref");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, settlement_columns);
    return e;
}

bool default_settlement(const core::SettlementAdmission &a) {
    return a == core::SettlementAdmission{};
}

// The v26 side tables exist at exactly the heads {26, 27, 28, 29, 30, 31}.
// Each later entry retains them (#1387, #882, #963, #1470).
bool settlement_carriers(const SqliteWorkSession &session) {
    return detail::CatalogWriterAccess::verified_release(session) ||
           detail::CatalogWriterAccess::verified_v26(session) ||
           detail::CatalogWriterAccess::verified_v27(session) ||
           detail::CatalogWriterAccess::verified_v28(session) ||
           detail::CatalogWriterAccess::verified_v29(session) ||
           detail::CatalogWriterAccess::verified_v30(session) ||
           detail::CatalogWriterAccess::verified_v31(session) ||
           detail::CatalogWriterAccess::verified_v32(session) ||
           detail::CatalogWriterAccess::verified_v33(session) ||
           detail::CatalogWriterAccess::verified_v34(session) ||
           detail::CatalogWriterAccess::verified_v35(session) ||
           detail::CatalogWriterAccess::verified_v36(session) ||
           detail::CatalogWriterAccess::verified_v37(session) ||
           detail::CatalogWriterAccess::verified_v38(session);
}

void require_settlement_carrier(const SqliteWorkSession &session,
                                const core::SettlementAdmission &a) {
    if (!default_settlement(a) && !settlement_carriers(session))
        throw SqliteWorkFailure(WorkError::feature_not_implemented);
}

SqlStatement settlement_insertion(const QString &table, const QStringList &key_columns,
                                  QList<QVariant> key, const core::SettlementAdmission &a) {
    const auto &d = a.review_decision;
    key.append({int(a.policy), bytes(a.policy_ref), int(a.reason),
                d ? QVariant(int(d->choice)) : QVariant{},
                d ? QVariant(bytes(d->decision_ref)) : QVariant{},
                d ? QVariant(bytes(d->actor_ref)) : QVariant{}});
    return insertion(table, key_columns + settlement_columns, std::move(key));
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
