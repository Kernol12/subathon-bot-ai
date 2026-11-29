// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sqlite_row_values_p.hpp"
#include <subathon/server/sqlite_application_plans.hpp>

namespace subathon::server::sqlite_row_values {

extern const QStringList header_columns;
extern const QStringList revision_columns;
extern const QStringList rule_columns;
extern const QStringList modifier_columns;
extern const QStringList request_columns;

bool valid_valuation(const core::PlanValuation &v, const core::PlanEvent &event, bool dependent,
                     qsizetype reference_bytes, qsizetype value_bytes);

// Shared legacy plan projections. The owning facade and selected bundle
// reader retain their respective traversal, work error and rollback policies.
template <class Reader, class Reason> class PlanReader : public RowReader<Reader, Reason> {
    using Base = RowReader<Reader, Reason>;
    using Base::limits;
    using Base::self;

  public:
    struct Header {
        core::PlanEvent event;
        std::uint64_t head;
    };

    void contribution_identity(core::ContributionId wanted, Reason missing) {
        const auto rows =
            self().execute({"SELECT " + projection({"contribution_id", "original_receipt_id"}) +
                                " FROM main.subathon_contributions WHERE contribution_id=? LIMIT 2",
                            {encode_plan_revision_uint64(wanted.value)}});
        if (rows.isEmpty())
            self().fail(missing);
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        this->shape(rows.front(), 2);
        if (this->id(rows.front(), 0) != wanted.value)
            self().fail(Reason::invalid_stored_data);
        const auto receipt = this->id(rows.front(), 1, true);
        const auto identities =
            self().execute({"SELECT " +
                                projection({"receipt_id", "provider", "source_account",
                                            "identifier_namespace", "opaque_id"}) +
                                " FROM main.subathon_receipts WHERE receipt_id=? LIMIT 2",
                            {encode_plan_revision_uint64(receipt)}});
        if (identities.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = identities.front();
        this->shape(row, 5);
        if (this->id(row, 0, true) != receipt)
            self().fail(Reason::invalid_stored_data);
        for (qsizetype i = 1; i < 5; ++i)
            (void)this->string(row, i, limits().reference_bytes, true);
    }

    std::optional<Header> header(const std::string &ref) {
        const auto rows =
            self().execute({"SELECT " + projection(header_columns) +
                                " FROM main.subathon_plan_headers WHERE plan_ref=? LIMIT 2",
                            {bytes(ref)}});
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, 7);
        if (this->string(row, 0, limits().reference_bytes, true) != ref)
            self().fail(Reason::invalid_stored_data);
        core::PlanEvent e;
        e.event_ref = this->string(row, 1, limits().reference_bytes, true);
        e.parent_event_ref = this->optional_string(row, 2, limits().reference_bytes);
        e.root_event_ref = this->string(row, 3, limits().reference_bytes, true);
        e.receipt_id = {this->id(row, 4, true)};
        if (!this->null(row, 5))
            e.contribution_id = core::ContributionId{this->id(row, 5)};
        const auto head = this->id(row, 6, true);
        const auto receipt = self().original(e.receipt_id);
        if (!receipt)
            self().fail(Reason::invalid_stored_data);
        e.identity = receipt->identity;
        e.facts = receipt->facts;
        e.arrival = receipt->arrival;
        if (e.contribution_id)
            contribution_identity(*e.contribution_id, Reason::invalid_stored_data);
        return Header{std::move(e), head};
    }

    void key(const SqlRow &row, const std::string &ref, std::uint64_t revision) {
        if (this->string(row, 0, limits().reference_bytes, true) != ref ||
            this->id(row, 1, true) != revision)
            self().fail(Reason::invalid_stored_data);
    }

    // Validate every key's type and domain before comparing count and head.
    // This health check does not apply the full-read quota.
    void summary(const std::string &ref, const Header &h) {
        const QString bad =
            "coalesce(sum(CASE WHEN typeof(revision)<>'blob' OR length(revision)<>8 OR "
            "revision=X'0000000000000000' THEN 1 ELSE 0 END),0)";
        const auto rows = self().execute(
            {"SELECT " + projection({"count(*)", "min(revision)", "max(revision)", bad}) +
                 " FROM main.subathon_plan_revisions WHERE plan_ref=?",
             {bytes(ref)}});
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, 4);
        const auto n = this->integer(row, 0);
        if (n <= 0 || this->integer(row, 3) != 0 || this->id(row, 1, true) != 1 ||
            this->id(row, 2, true) != h.head || std::uint64_t(n) != h.head)
            self().fail(Reason::invalid_stored_data);
    }

    void selected_max(const std::string &ref, const Header &h) {
        const auto rows =
            self().execute({"SELECT " + projection({"plan_ref", "revision"}) +
                                " FROM main.subathon_plan_revisions WHERE plan_ref=? ORDER "
                                "BY revision DESC LIMIT 1",
                            {bytes(ref)}});
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        this->shape(rows.front(), 2);
        key(rows.front(), ref, h.head);
    }

    bool dependent(const std::string &ref, std::uint64_t revision) {
        const QString bad =
            "coalesce(sum(CASE WHEN typeof(requires_historical_valuation)<>'integer' OR "
            "requires_historical_valuation NOT IN (0,1) THEN 1 ELSE 0 END),0)";
        const auto rows = self().execute(
            {"SELECT " +
                 projection({"count(*)", bad, "coalesce(max(requires_historical_valuation),0)"}) +
                 " FROM main.subathon_plan_requests WHERE plan_ref=? AND revision=?",
             {bytes(ref), encode_plan_revision_uint64(revision)}});
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, 3);
        if (this->integer(row, 0) < 0 || this->integer(row, 1) != 0)
            self().fail(Reason::invalid_stored_data);
        return this->enumeration(row, 2, 1) != 0;
    }

    void parent_target(const std::string &ref, const core::CapturedPlanRevision &r) {
        if (!r.parent_revision)
            return;
        const auto rows = self().execute(
            {"SELECT " + projection({"plan_ref", "revision"}) +
                 " FROM main.subathon_plan_revisions WHERE plan_ref=? AND revision=? LIMIT 2",
             {bytes(ref), encode_plan_revision_uint64(*r.parent_revision)}});
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        this->shape(rows.front(), 2);
        key(rows.front(), ref, *r.parent_revision);
    }

    SqlRows children(const QString &table, const QStringList &columns, const std::string &ref,
                     std::uint64_t revision) {
        auto rows = self().execute({"SELECT " + projection(columns) + " FROM main." + table +
                                        " WHERE plan_ref=? AND revision=? ORDER BY ordinal LIMIT ?",
                                    {bytes(ref), encode_plan_revision_uint64(revision),
                                     qint64(self().plan_child_limit() + 1)}});
        if (rows.size() > self().plan_child_limit())
            self().fail(Reason::result_limit);
        qint64 ordinal = 0;
        for (const auto &row : rows) {
            this->shape(row, columns.size());
            key(row, ref, revision);
            if (this->integer(row, 2) != ++ordinal)
                self().fail(Reason::invalid_stored_data);
        }
        return rows;
    }

    // Validate both SQL component shapes before checking their shared bound.
    // Only then invoke the canonical mathematical decoder.
    core::Exact exact(const SqlRow &row, qsizetype n, qsizetype d) {
        for (const auto i : {n, d}) {
            const auto &length = row[i * 3 + 2], &value = row[i * 3];
            if (!this->type(row, i, "blob") ||
                (length.metaType().id() != QMetaType::Int &&
                 length.metaType().id() != QMetaType::LongLong) ||
                length.toLongLong() <= 0 || value.metaType().id() != QMetaType::QByteArray ||
                value.toByteArray().size() != length.toLongLong())
                self().fail(Reason::invalid_stored_data);
        }
        if (row[n * 3 + 2].toLongLong() > limits().component_bytes ||
            row[d * 3 + 2].toLongLong() > limits().component_bytes)
            self().fail(Reason::result_limit);
        try {
            return decode_plan_exact({row[n * 3].toByteArray(), row[d * 3].toByteArray()},
                                     limits().component_bytes);
        } catch (const SqlitePlanInputFailure &) {
            self().fail(Reason::invalid_stored_data);
        }
    }

    void body(const std::string &ref, core::CapturedPlanRevision &r) {
        const auto rules = children("subathon_plan_rules", rule_columns, ref, r.revision);
        r.rules.reserve(size_t(rules.size()));
        for (const auto &row : rules)
            r.rules.push_back({this->string(row, 3, limits().reference_bytes),
                               this->string(row, 4, limits().reference_bytes),
                               this->enumeration(row, 5, 1) != 0,
                               this->string(row, 6, limits().value_bytes)});
        const auto modifiers =
            children("subathon_plan_modifiers", modifier_columns, ref, r.revision);
        r.modifiers.reserve(size_t(modifiers.size()));
        for (const auto &row : modifiers)
            r.modifiers.push_back({this->string(row, 3, limits().reference_bytes),
                                   this->string(row, 4, limits().reference_bytes),
                                   this->string(row, 5, limits().reference_bytes),
                                   this->string(row, 6, limits().reference_bytes),
                                   this->string(row, 7, limits().reference_bytes),
                                   this->string(row, 8, limits().reference_bytes),
                                   this->string(row, 9, limits().value_bytes)});
        const auto requests = children("subathon_plan_requests", request_columns, ref, r.revision);
        r.captured.requested_effects.reserve(size_t(requests.size()));
        for (const auto &row : requests)
            r.captured.requested_effects.push_back(
                {this->string(row, 3, limits().reference_bytes),
                 this->string(row, 4, limits().reference_bytes),
                 this->string(row, 5, limits().reference_bytes),
                 this->string(row, 6, limits().reference_bytes),
                 static_cast<core::RequestedUnit>(this->enumeration(row, 7, 2)),
                 this->enumeration(row, 8, 1) != 0, exact(row, 9, 10), this->integer(row, 11),
                 this->string(row, 12, limits().value_bytes),
                 this->string(row, 13, limits().reference_bytes)});
    }

    core::CapturedPlanRevision revision_key(const SqlRow &row, const std::string &ref) {
        core::CapturedPlanRevision r;
        r.revision = this->id(row, 1, true);
        key(row, ref, r.revision);
        if (!this->null(row, 2))
            r.parent_revision = this->id(row, 2, true);
        return r;
    }

    void validate_revision_metadata(const SqlRow &row, core::CapturedPlanRevision &r) {
        if (r.revision == 1) {
            if (r.parent_revision)
                self().fail(Reason::invalid_stored_data);
            for (qsizetype i = 30; i < 34; ++i)
                if (!this->null(row, i))
                    self().fail(Reason::invalid_stored_data);
        } else {
            if (!r.parent_revision || *r.parent_revision != r.revision - 1 ||
                this->enumeration(row, 30, 2) != 2)
                self().fail(Reason::invalid_stored_data);
            r.override_decision =
                core::PlanOverrideDecision{core::OverrideAuthority::authorized,
                                           this->string(row, 31, limits().reference_bytes, true),
                                           this->string(row, 32, limits().value_bytes, true),
                                           this->string(row, 33, limits().reference_bytes, true)};
        }
    }

    core::CapturedPlanRevision scalar(const SqlRow &row, const std::string &ref, const Header &h,
                                      qsizetype columns = 34) {
        this->shape(row, columns);
        auto r = revision_key(row, ref);
        r.captured.event = h.event;
        r.captured.contribution_state = {
            static_cast<core::PaymentEvidence>(this->enumeration(row, 3, 3)),
            this->read_conditions(row, 4)};
        auto &v = r.captured.valuation;
        v.state = static_cast<core::PlanValuationState>(this->enumeration(row, 18, 2));
        if (v.state == core::PlanValuationState::resolved) {
            core::HistoricalValuation q{this->string(row, 19, limits().reference_bytes),
                                        {this->string(row, 20, limits().value_bytes),
                                         this->string(row, 21, limits().value_bytes)},
                                        this->string(row, 22, limits().value_bytes),
                                        this->string(row, 23, limits().value_bytes),
                                        this->optional_string(row, 24, limits().value_bytes),
                                        this->string(row, 25, limits().reference_bytes),
                                        this->optional_string(row, 26, limits().reference_bytes),
                                        {},
                                        {},
                                        this->optional_string(row, 29, limits().reference_bytes)};
            if (!this->null(row, 27))
                q.rate_timestamp_utc_ms = this->integer(row, 27);
            if (!this->null(row, 28))
                q.fetch_timestamp_utc_ms = this->integer(row, 28);
            v.historical = std::move(q);
        } else
            for (qsizetype i = 19; i < 30; ++i)
                if (!this->null(row, i))
                    self().fail(Reason::invalid_stored_data);
        validate_revision_metadata(row, r);
        if (!valid_valuation(v, h.event, dependent(ref, r.revision), limits().reference_bytes,
                             limits().value_bytes))
            self().fail(Reason::invalid_stored_data);
        return r;
    }
};

} // namespace subathon::server::sqlite_row_values
