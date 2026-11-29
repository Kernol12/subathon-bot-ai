// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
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
QString projection(const QStringList &columns);
SqlStatement insertion(const QString &table, const QStringList &columns, QList<QVariant> values);
QByteArray bytes(std::string_view value);
bool bounded(std::string_view v, qsizetype n, bool required = false);
QList<QVariant> condition_values(const core::ContributionConditions &c);

bool valid_receipt_fields(const ContributionReceipt &receipt, qsizetype reference_bytes,
                          qsizetype value_bytes);
bool valid_conditions(const core::ContributionConditions &c, qsizetype reference_bytes,
                      qsizetype value_bytes);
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

    bool type(const SqlRow &row, qsizetype index, const char *expected) const {
        return row[index * 3 + 1].metaType().id() == QMetaType::QString &&
               row[index * 3 + 1].toString() == expected;
    }

    bool null(const SqlRow &row, qsizetype index) {
        if (!type(row, index, "null"))
            return false;
        if (!row[index * 3].isNull() || !row[index * 3 + 2].isNull())
            self().fail(Reason::invalid_stored_data);
        return true;
    }

    qint64 integer(const SqlRow &row, qsizetype index) {
        const auto &value = row[index * 3];
        if (!type(row, index, "integer") || (value.metaType().id() != QMetaType::Int &&
                                             value.metaType().id() != QMetaType::LongLong))
            self().fail(Reason::invalid_stored_data);
        return value.toLongLong();
    }

    qint64 enumeration(const SqlRow &row, qsizetype index, qint64 maximum) {
        const auto value = integer(row, index);
        if (value < 0 || value > maximum)
            self().fail(Reason::invalid_stored_data);
        return value;
    }

    std::string string(const SqlRow &row, qsizetype index, qsizetype bound, bool required = false) {
        const auto &value = row[index * 3], &length = row[index * 3 + 2];
        if (!type(row, index, "blob") ||
            (length.metaType().id() != QMetaType::Int &&
             length.metaType().id() != QMetaType::LongLong) ||
            length.toLongLong() < 0)
            self().fail(Reason::invalid_stored_data);
        const auto size = length.toLongLong();
        if (!(size == 0 && value.isNull()) &&
            (value.metaType().id() != QMetaType::QByteArray || value.toByteArray().size() != size))
            self().fail(Reason::invalid_stored_data);
        if (required && size == 0)
            self().fail(Reason::invalid_stored_data);
        if (size > bound)
            self().fail(Reason::result_limit);
        const auto data = value.toByteArray();
        return size == 0 ? std::string{} : std::string(data.constData(), size_t(data.size()));
    }

    std::uint64_t id(const SqlRow &row, qsizetype index, bool receipt = false) {
        if (!type(row, index, "blob") || row[index * 3 + 2].toLongLong() != 8)
            self().fail(Reason::invalid_stored_data);
        const auto value = self().decode_id(bytes(string(row, index, 8, true)));
        if (receipt && value == 0)
            self().fail(Reason::invalid_stored_data);
        return value;
    }

    std::optional<std::string> optional_string(const SqlRow &row, qsizetype index,
                                               qsizetype bound) {
        return null(row, index) ? std::nullopt
                                : std::optional<std::string>(string(row, index, bound));
    }

    std::optional<std::pair<std::string, std::string>> group(const SqlRow &row, qsizetype index,
                                                             qsizetype bound) {
        const bool a = null(row, index), b = null(row, index + 1);
        if (a != b)
            self().fail(Reason::invalid_stored_data);
        if (a)
            return std::nullopt;
        return std::pair{string(row, index, bound), string(row, index + 1, bound)};
    }

    core::ContributionConditions read_conditions(const SqlRow &row, qsizetype offset) {
        core::ContributionConditions c;
        c.valuation.monetary = enumeration(row, offset, 1) != 0;
        if (auto money = group(row, offset + 1, limits().value_bytes))
            c.valuation.original_money =
                core::ReceiptMoney{std::move(money->first), std::move(money->second)};
        c.valuation.resolution_ref = optional_string(row, offset + 3, limits().reference_bytes);
        c.valuation.missing_rate = enumeration(row, offset + 4, 1) != 0;
        c.review = static_cast<core::ContributionReview>(enumeration(row, offset + 5, 3));
        c.evidence_admission.policy =
            static_cast<core::EvidencePolicy>(enumeration(row, offset + 6, 2));
        c.evidence_admission.policy_ref = string(row, offset + 7, limits().reference_bytes);
        const bool a = null(row, offset + 8), b = null(row, offset + 9), d = null(row, offset + 10);
        if (a != b || a != d)
            self().fail(Reason::invalid_stored_data);
        if (!a)
            c.evidence_admission.review_decision = core::EvidenceReviewDecision{
                static_cast<core::EvidenceReviewChoice>(enumeration(row, offset + 8, 1)),
                string(row, offset + 9, limits().reference_bytes),
                string(row, offset + 10, limits().reference_bytes)};
        c.application =
            static_cast<core::ContributionApplication>(enumeration(row, offset + 11, 1));
        c.reversal = static_cast<core::ContributionReversal>(enumeration(row, offset + 12, 2));
        c.settlement = static_cast<core::SettlementGate>(enumeration(row, offset + 13, 1));
        return c;
    }

    std::optional<VerifiedActivityIdentity> read_activity(const SqlRow &row, qsizetype offset) {
        bool absent = null(row, offset);
        for (qsizetype i = 1; i < 4; ++i)
            if (null(row, offset + i) != absent)
                self().fail(Reason::invalid_stored_data);
        if (absent)
            return std::nullopt;
        return VerifiedActivityIdentity{{string(row, offset, limits().reference_bytes, true),
                                         string(row, offset + 1, limits().reference_bytes, true)},
                                        string(row, offset + 2, limits().reference_bytes, true),
                                        string(row, offset + 3, limits().reference_bytes, true)};
    }
    std::optional<ContributionReceipt> read_original(core::ReceiptId receipt) {
        const auto rows =
            self().execute({"SELECT " + projection(receipt_columns) +
                                " FROM main.subathon_receipts WHERE receipt_id=? LIMIT 2",
                            {self().receipt_key(receipt)}});
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        shape(row, 20);
        if (self().id(row, 0, true) != receipt.value)
            self().fail(Reason::invalid_stored_data);
        core::ReceiptIdentity identity{{string(row, 1, limits().reference_bytes, true),
                                        string(row, 2, limits().reference_bytes, true)},
                                       string(row, 3, limits().reference_bytes, true),
                                       string(row, 4, limits().reference_bytes, true)};
        core::ReceiptFacts facts;
        facts.event_type = string(row, 5, limits().value_bytes);
        const auto schema = integer(row, 6);
        if (schema < 0 || std::uint64_t(schema) > std::numeric_limits<std::uint32_t>::max())
            self().fail(Reason::invalid_stored_data);
        facts.schema_version = std::uint32_t(schema);
        if (!null(row, 7))
            facts.source_timestamp_utc_ms = integer(row, 7);
        facts.actor_id = optional_string(row, 8, limits().value_bytes);
        facts.actor_display_name = optional_string(row, 9, limits().value_bytes);
        if (auto money = group(row, 10, limits().value_bytes))
            facts.money = core::ReceiptMoney{std::move(money->first), std::move(money->second)};
        if (auto payment = group(row, 12, limits().reference_bytes))
            facts.payment_reference =
                core::ReceiptLinkReference{std::move(payment->first), std::move(payment->second)};
        if (auto activity = group(row, 14, limits().reference_bytes))
            facts.activity_reference =
                core::ReceiptLinkReference{std::move(activity->first), std::move(activity->second)};
        core::ReceiptArrival arrival{integer(row, 16), string(row, 17, limits().reference_bytes),
                                     string(row, 18, limits().reference_bytes, true),
                                     string(row, 19, limits().reference_bytes, true)};
        self().resolve(arrival);
        return ContributionReceipt{receipt, std::move(identity), std::move(facts),
                                   std::move(arrival)};
    }
};

} // namespace subathon::server::sqlite_row_values
