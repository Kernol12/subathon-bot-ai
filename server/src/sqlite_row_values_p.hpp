// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sqlite_guarded_projection.hpp"
#include <QStringList>
#include <limits>
#include <string_view>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_writer.hpp>

namespace subathon::server::sqlite_row_values {

extern const QStringList receipt_columns;
extern const QStringList condition_columns;
extern const QStringList activity_columns;

QStringList contribution_columns();
QStringList observation_columns();

// STORAGE-025 C1 entries of the shared column groups, in the column lists' order.
struct ConditionEntries {
    guarded_sql::Scalar monetary;
    guarded_sql::Value original_decimal, currency;
    guarded_sql::Ref resolution_ref;
    guarded_sql::Scalar missing_rate, review, evidence_policy;
    guarded_sql::Ref policy_ref;
    guarded_sql::Scalar decision_choice;
    guarded_sql::Ref decision_ref, decision_actor_ref;
    guarded_sql::Scalar application, reversal, settlement;
};
ConditionEntries condition_entries(guarded_sql::Projection &p, const QString &prefix = {});
struct ActivityEntries {
    guarded_sql::Ref provider, source_account, identifier_namespace, id;
};
ActivityEntries activity_entries(guarded_sql::Projection &p);
struct ReceiptEntries {
    guarded_sql::Id receipt_id;
    guarded_sql::Ref provider, source_account, identifier_namespace, opaque_id;
    guarded_sql::Value event_type;
    guarded_sql::Scalar schema_version, source_timestamp_utc_ms;
    guarded_sql::Value actor_id, actor_display_name, money_original_decimal, money_currency;
    guarded_sql::Ref payment_namespace, payment_opaque_id, activity_namespace, activity_opaque_id;
    guarded_sql::Scalar server_timestamp_utc_ms;
    guarded_sql::Ref connection_ref, configuration_ref, modifier_context_ref;
};
ReceiptEntries receipt_entries(guarded_sql::Projection &p);
struct ContributionEntries {
    guarded_sql::Id contribution_id, original_receipt_id;
    ActivityEntries activity;
    guarded_sql::Scalar payment_evidence;
    ConditionEntries conditions;
};
ContributionEntries contribution_entries(guarded_sql::Projection &p);
struct ObservationEntries {
    guarded_sql::Id receipt_id, contribution_id;
    guarded_sql::Scalar kind, evidence;
    ActivityEntries activity;
    guarded_sql::Ref verification_ref;
    ConditionEntries support;
};
ObservationEntries observation_entries(guarded_sql::Projection &p);
SqlStatement insertion(const QString &table, const QStringList &columns, QList<QVariant> values);
QByteArray bytes(std::string_view value);
bool bounded(std::string_view v, qsizetype n, bool required = false);
QList<QVariant> condition_values(const core::ContributionConditions &c);

bool valid_receipt_fields(const ContributionReceipt &receipt, qsizetype reference_bytes,
                          qsizetype value_bytes);
bool valid_conditions(const core::ContributionConditions &c, qsizetype reference_bytes,
                      qsizetype value_bytes);
// C1046-L (sqlite-contributions-v1.md, catalog step v26): one settlement side table per SQL
// carrier, keyed by its parent row. A row exists only for a non-default admission; no row reads
// as the legacy default.
extern const QStringList settlement_columns;
struct SettlementEntries {
    guarded_sql::Scalar policy;
    guarded_sql::Ref policy_ref;
    guarded_sql::Scalar reason, decision_choice;
    guarded_sql::Ref decision_ref, decision_actor_ref;
};
SettlementEntries settlement_entries(guarded_sql::Projection &p);
bool default_settlement(const core::SettlementAdmission &a);
// True when this session's verified head carries the side tables (ACCT-012's v26 witness; a
// later step that keeps them appends its own witness here). Costs no SQL.
bool settlement_carriers(const SqliteWorkSession &session);
// C1046-L2: below v26 a carrier write with a non-default admission throws
// SqliteWorkFailure(feature_not_implemented) before any write; the default writes as today.
void require_settlement_carrier(const SqliteWorkSession &session,
                                const core::SettlementAdmission &a);
// The side-row insertion for a non-default admission, keyed by `key` (columns and values).
SqlStatement settlement_insertion(const QString &table, const QStringList &key_columns,
                                  QList<QVariant> key, const core::SettlementAdmission &a);

bool arrival_refs_exist(const SqliteWorkSession &session, const core::ReceiptArrival &arrival,
                        qsizetype reference_bytes, qsizetype value_bytes);
SqlRows execute_owning(SqliteWorkSession &session, const SqlStatement &s, bool &wrote,
                       void (*map_failure)(const SqliteWorkFailure &));

// All columns in a strict projection are encoded as value/type/length triples.
// The reader's failure policy retains ownership of rollback and error mapping.
template <class Reader, class Reason> class RowReader {
  protected:
    Reader &self() { return static_cast<Reader &>(*this); }
    const auto &limits() { return self().limits_; }

  public:
    void shape(const SqlRow &row, qsizetype count) {
        if (row.size() != count * 3)
            self().fail(Reason::invalid_stored_data);
    }

    // STORAGE-025 entry decoders (C1): each reads the cells its entry emitted
    // (value, typeof, length) and the bound its SQL literal carries.
    guarded_sql::Bounds bounds() {
        guarded_sql::Bounds b;
        b.reference = limits().reference_bytes;
        b.value = limits().value_bytes;
        if constexpr (requires { limits().component_bytes; })
            b.component = limits().component_bytes;
        return b;
    }
    template <guarded_sql::Kind K>
    bool type(const SqlRow &row, guarded_sql::Entry<K> e, const char *expected) const {
        return type_at(row, e.type, expected);
    }
    template <guarded_sql::Kind K>
        requires guarded_sql::blob_kind<K>
    std::string string(const SqlRow &row, guarded_sql::Entry<K> e, bool required = false) {
        return string_at(row, cells(e), e.bound, required);
    }
    template <guarded_sql::Kind K> bool null(const SqlRow &row, guarded_sql::Entry<K> e) {
        return null_at(row, cells(e));
    }
    template <guarded_sql::Kind K>
        requires(K == guarded_sql::Kind::scalar || K == guarded_sql::Kind::computed)
    qint64 integer(const SqlRow &row, guarded_sql::Entry<K> e) {
        return integer_at(row, cells(e));
    }
    qint64 enumeration(const SqlRow &row, guarded_sql::Scalar e, qint64 maximum) {
        return enumeration_at(row, cells(e), maximum);
    }
    std::uint64_t id(const SqlRow &row, guarded_sql::Id e, bool receipt = false) {
        return id_at(row, cells(e), receipt);
    }
    template <guarded_sql::Kind K>
        requires guarded_sql::blob_kind<K>
    std::optional<std::string> optional_string(const SqlRow &row, guarded_sql::Entry<K> e) {
        return null(row, e) ? std::nullopt : std::optional<std::string>(string(row, e));
    }
    template <guarded_sql::Kind K>
        requires guarded_sql::blob_kind<K>
    std::optional<std::pair<std::string, std::string>>
    group(const SqlRow &row, guarded_sql::Entry<K> a, guarded_sql::Entry<K> b) {
        const bool x = null(row, a), y = null(row, b);
        if (x != y)
            self().fail(Reason::invalid_stored_data);
        if (x)
            return std::nullopt;
        return std::pair{string(row, a), string(row, b)};
    }

  protected:
    // Index decoders over value/typeof/length triples, for the readers' unguarded
    // P statements (the selected metadata pass). Guarded cells use the entry
    // decoders above (R750I1-5).
    bool type(const SqlRow &row, qsizetype index, const char *expected) const {
        return type_at(row, index * 3 + 1, expected);
    }
    bool null(const SqlRow &row, qsizetype index) { return null_at(row, cells(index)); }
    qint64 integer(const SqlRow &row, qsizetype index) { return integer_at(row, cells(index)); }
    qint64 enumeration(const SqlRow &row, qsizetype index, qint64 maximum) {
        return enumeration_at(row, cells(index), maximum);
    }
    std::string string(const SqlRow &row, qsizetype index, qsizetype bound, bool required = false) {
        return string_at(row, cells(index), bound, required);
    }
    std::uint64_t id(const SqlRow &row, qsizetype index, bool receipt = false) {
        return id_at(row, cells(index), receipt);
    }

  private:
    struct Cells {
        qsizetype value, type, length;
    };
    static Cells cells(qsizetype index) { return {index * 3, index * 3 + 1, index * 3 + 2}; }
    template <guarded_sql::Kind K> static Cells cells(guarded_sql::Entry<K> e) {
        return {e.value, e.type, e.length};
    }
    static bool type_at(const SqlRow &row, qsizetype cell, const char *expected) {
        return row[cell].metaType().id() == QMetaType::QString && row[cell].toString() == expected;
    }
    bool null_at(const SqlRow &row, Cells c) {
        if (!type_at(row, c.type, "null"))
            return false;
        if (!row[c.value].isNull() || !row[c.length].isNull())
            self().fail(Reason::invalid_stored_data);
        return true;
    }
    qint64 integer_at(const SqlRow &row, Cells c) {
        const auto &value = row[c.value];
        if (!type_at(row, c.type, "integer") || (value.metaType().id() != QMetaType::Int &&
                                                 value.metaType().id() != QMetaType::LongLong))
            self().fail(Reason::invalid_stored_data);
        return value.toLongLong();
    }
    qint64 enumeration_at(const SqlRow &row, Cells c, qint64 maximum) {
        const auto value = integer_at(row, c);
        if (value < 0 || value > maximum)
            self().fail(Reason::invalid_stored_data);
        return value;
    }
    std::string string_at(const SqlRow &row, Cells c, qsizetype bound, bool required) {
        const auto &value = row[c.value], &length = row[c.length];
        if (!type_at(row, c.type, "blob") ||
            (length.metaType().id() != QMetaType::Int &&
             length.metaType().id() != QMetaType::LongLong) ||
            length.toLongLong() < 0)
            self().fail(Reason::invalid_stored_data);
        const auto size = length.toLongLong();
        // C4: type, then length, decide before the value; a value withheld above
        // the bound is never read. An in-bound value must match its length.
        if (required && size == 0)
            self().fail(Reason::invalid_stored_data);
        if (size > bound)
            self().fail(Reason::result_limit);
        if (!(size == 0 && value.isNull()) &&
            (value.metaType().id() != QMetaType::QByteArray || value.toByteArray().size() != size))
            self().fail(Reason::invalid_stored_data);
        const auto data = value.toByteArray();
        return size == 0 ? std::string{} : std::string(data.constData(), size_t(data.size()));
    }
    std::uint64_t id_at(const SqlRow &row, Cells c, bool receipt) {
        if (!type_at(row, c.type, "blob") || row[c.length].toLongLong() != 8)
            self().fail(Reason::invalid_stored_data);
        const auto value = self().decode_id(bytes(string_at(row, c, 8, true)));
        if (receipt && value == 0)
            self().fail(Reason::invalid_stored_data);
        return value;
    }

  public:
    core::ContributionConditions read_conditions(const SqlRow &row, const ConditionEntries &e) {
        core::ContributionConditions c;
        c.valuation.monetary = enumeration(row, e.monetary, 1) != 0;
        if (auto money = group(row, e.original_decimal, e.currency))
            c.valuation.original_money =
                core::ReceiptMoney{std::move(money->first), std::move(money->second)};
        c.valuation.resolution_ref = optional_string(row, e.resolution_ref);
        c.valuation.missing_rate = enumeration(row, e.missing_rate, 1) != 0;
        c.review = static_cast<core::ContributionReview>(enumeration(row, e.review, 3));
        c.evidence_admission.policy =
            static_cast<core::EvidencePolicy>(enumeration(row, e.evidence_policy, 2));
        c.evidence_admission.policy_ref = string(row, e.policy_ref);
        const bool a = null(row, e.decision_choice), b = null(row, e.decision_ref),
                   d = null(row, e.decision_actor_ref);
        if (a != b || a != d)
            self().fail(Reason::invalid_stored_data);
        if (!a)
            c.evidence_admission.review_decision = core::EvidenceReviewDecision{
                static_cast<core::EvidenceReviewChoice>(enumeration(row, e.decision_choice, 1)),
                string(row, e.decision_ref), string(row, e.decision_actor_ref)};
        c.application =
            static_cast<core::ContributionApplication>(enumeration(row, e.application, 1));
        c.reversal = static_cast<core::ContributionReversal>(enumeration(row, e.reversal, 2));
        c.settlement = static_cast<core::SettlementGate>(enumeration(row, e.settlement, 1));
        return c;
    }

    // C1046-L: on a v26 session, `c`'s admission from its carrier's side row (absent: the
    // default). A stored default, an unknown code, a partial decision group or `clear` with
    // refund_coverage_unverified is invalid_stored_data.
    void read_settlement(const QString &table, const QString &where, QList<QVariant> key,
                         core::ContributionConditions &c) {
        if (!self().settlement_carriers())
            return;
        auto p = guarded_sql::Projection::triples(bounds());
        const auto e = settlement_entries(p);
        const auto rows = self().execute(
            p.select("FROM main." + table + " WHERE " + where + " LIMIT 2", std::move(key)));
        if (rows.isEmpty())
            return;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        shape(row, p.size());
        auto &a = c.settlement_admission;
        a.policy = static_cast<core::SettlementPolicy>(enumeration(row, e.policy, 2));
        a.policy_ref = string(row, e.policy_ref);
        a.reason = static_cast<core::UnresolvedSettlementReason>(enumeration(row, e.reason, 1));
        const bool x = null(row, e.decision_choice), y = null(row, e.decision_ref),
                   z = null(row, e.decision_actor_ref);
        if (x != y || x != z)
            self().fail(Reason::invalid_stored_data);
        if (!x)
            a.review_decision = core::SettlementReviewDecision{
                static_cast<core::SettlementReviewChoice>(enumeration(row, e.decision_choice, 1)),
                string(row, e.decision_ref), string(row, e.decision_actor_ref)};
        if (default_settlement(a) ||
            (c.settlement == core::SettlementGate::clear &&
             a.reason == core::UnresolvedSettlementReason::refund_coverage_unverified))
            self().fail(Reason::invalid_stored_data);
    }

    std::optional<VerifiedActivityIdentity> read_activity(const SqlRow &row,
                                                          const ActivityEntries &e) {
        const bool absent = null(row, e.provider);
        if (null(row, e.source_account) != absent || null(row, e.identifier_namespace) != absent ||
            null(row, e.id) != absent)
            self().fail(Reason::invalid_stored_data);
        if (absent)
            return std::nullopt;
        return VerifiedActivityIdentity{
            {string(row, e.provider, true), string(row, e.source_account, true)},
            string(row, e.identifier_namespace, true),
            string(row, e.id, true)};
    }
    std::optional<ContributionReceipt> read_original(core::ReceiptId receipt) {
        auto p = guarded_sql::Projection::triples(bounds());
        const auto e = receipt_entries(p);
        const auto rows =
            self().execute(p.select("FROM main.subathon_receipts WHERE receipt_id=? LIMIT 2",
                                    {self().receipt_key(receipt)}));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        shape(row, p.size());
        if (self().id(row, e.receipt_id, true) != receipt.value)
            self().fail(Reason::invalid_stored_data);
        core::ReceiptIdentity identity{
            {string(row, e.provider, true), string(row, e.source_account, true)},
            string(row, e.identifier_namespace, true),
            string(row, e.opaque_id, true)};
        core::ReceiptFacts facts;
        facts.event_type = string(row, e.event_type);
        const auto schema = integer(row, e.schema_version);
        if (schema < 0 || std::uint64_t(schema) > std::numeric_limits<std::uint32_t>::max())
            self().fail(Reason::invalid_stored_data);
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
        core::ReceiptArrival arrival{
            integer(row, e.server_timestamp_utc_ms), string(row, e.connection_ref),
            string(row, e.configuration_ref, true), string(row, e.modifier_context_ref, true)};
        self().resolve(arrival);
        return ContributionReceipt{receipt, std::move(identity), std::move(facts),
                                   std::move(arrival)};
    }
};

} // namespace subathon::server::sqlite_row_values
