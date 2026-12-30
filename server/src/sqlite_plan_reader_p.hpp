// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sqlite_plan_valuation_p.hpp"
#include "sqlite_row_values_p.hpp"
#include <algorithm>
#include <array>
#include <new>
#include <subathon/server/retained_exact_valuation.hpp>
#include <subathon/server/sqlite_application_plans.hpp>

namespace subathon::server::sqlite_row_values {

extern const QStringList header_columns;
extern const QStringList revision_columns;
extern const QStringList rule_columns;
extern const QStringList modifier_columns;
extern const QStringList request_columns;

// The v23 plan schema with the exact columns, at exactly the authenticated heads 23 to 38,
// each by its own witness and never as a range (C4, 872.6, K19, 1046.14, #1387, #882,
// #963, #1470, #1875, #1588, #445). The one list for the plan store (sqlite_application_plans.cpp)
// and the bundle audit (sqlite_application_bundle_access.cpp); a new head appends its witness
// there.
bool exact_plan_schema(const SqliteWorkSession &session);
// The format tag of a stored plan row. A format 0 row with any exact cell filled reads as
// the unknown tag 2 and is refused as invalid stored data. typeof() loads no payload, and a
// healthy row returns its own tag at the same charge.
extern const QString checked_format;

bool valid_valuation(const core::PlanValuation &v, const core::PlanEvent &event, bool dependent,
                     qsizetype reference_bytes, qsizetype value_bytes);

// STORAGE-025 C1 entries of the plan column lists, in the lists' order.
struct PlanKey {
    guarded_sql::Ref plan_ref;
    guarded_sql::Id revision;
};
struct RevisionEntries {
    PlanKey key;
    guarded_sql::Id parent_revision;
    guarded_sql::Scalar payment_evidence;
    ConditionEntries conditions;
    guarded_sql::Scalar valuation_state;
    guarded_sql::Ref historical_resolution_ref;
    guarded_sql::Value historical_original_decimal, historical_currency, comparison_currency,
        effective_rate_decimal, fetched_rate_decimal;
    guarded_sql::Ref snapshot_ref, rate_source_ref;
    guarded_sql::Scalar rate_timestamp_utc_ms, fetch_timestamp_utc_ms;
    guarded_sql::Ref manual_decision_ref;
    guarded_sql::Scalar override_authority;
    guarded_sql::Ref override_actor_ref;
    guarded_sql::Value override_reason;
    guarded_sql::Ref override_decision_ref;
    std::optional<guarded_sql::Scalar> valuation_format; // the v23 plan schema only
};
inline RevisionEntries revision_entries(guarded_sql::Projection &p, bool v23 = false) {
    [[maybe_unused]] const auto from = p.size();
    RevisionEntries e;
    e.key = {p.ref("plan_ref"), p.id("revision")};
    e.parent_revision = p.id("parent_revision");
    e.payment_evidence = p.scalar("payment_evidence");
    e.conditions = condition_entries(p);
    e.valuation_state = p.scalar("valuation_state");
    e.historical_resolution_ref = p.ref("historical_resolution_ref");
    e.historical_original_decimal = p.value("historical_original_decimal");
    e.historical_currency = p.value("historical_currency");
    e.comparison_currency = p.value("comparison_currency");
    e.effective_rate_decimal = p.value("effective_rate_decimal");
    e.fetched_rate_decimal = p.value("fetched_rate_decimal");
    e.snapshot_ref = p.ref("snapshot_ref");
    e.rate_source_ref = p.ref("rate_source_ref");
    e.rate_timestamp_utc_ms = p.scalar("rate_timestamp_utc_ms");
    e.fetch_timestamp_utc_ms = p.scalar("fetch_timestamp_utc_ms");
    e.manual_decision_ref = p.ref("manual_decision_ref");
    e.override_authority = p.scalar("override_authority");
    e.override_actor_ref = p.ref("override_actor_ref");
    e.override_reason = p.value("override_reason");
    e.override_decision_ref = p.ref("override_decision_ref");
    if (v23)
        e.valuation_format = p.scalar(checked_format);
    GUARDED_SQL_EXPECT_COLUMNS(
        p, from, v23 ? revision_columns + QStringList{checked_format} : revision_columns);
    return e;
}
// Every child table starts with plan_ref, revision and ordinal.
struct ChildKey {
    PlanKey key;
    guarded_sql::Scalar ordinal;
};
inline ChildKey child_key(guarded_sql::Projection &p) {
    return {{p.ref("plan_ref"), p.id("revision")}, p.scalar("ordinal")};
}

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

    guarded_sql::Projection plan_projection() {
        return guarded_sql::Projection::triples(this->bounds());
    }

    void contribution_identity(core::ContributionId wanted, Reason missing) {
        auto p = plan_projection();
        const auto contribution = p.id("contribution_id");
        const auto original = p.id("original_receipt_id");
        const auto rows = self().execute(
            p.select("FROM main.subathon_contributions WHERE contribution_id=? LIMIT 2",
                     {encode_plan_revision_uint64(wanted.value)}));
        if (rows.isEmpty())
            self().fail(missing);
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        this->shape(rows.front(), 2);
        if (this->id(rows.front(), contribution) != wanted.value)
            self().fail(Reason::invalid_stored_data);
        const auto receipt = this->id(rows.front(), original, true);
        auto q = plan_projection();
        const auto receipt_id = q.id("receipt_id");
        const std::array identity{q.ref("provider"), q.ref("source_account"),
                                  q.ref("identifier_namespace"), q.ref("opaque_id")};
        const auto identities =
            self().execute(q.select("FROM main.subathon_receipts WHERE receipt_id=? LIMIT 2",
                                    {encode_plan_revision_uint64(receipt)}));
        if (identities.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = identities.front();
        this->shape(row, 5);
        if (this->id(row, receipt_id, true) != receipt)
            self().fail(Reason::invalid_stored_data);
        for (const auto &e : identity)
            (void)this->string(row, e, true);
    }

    std::optional<Header> header(const std::string &ref) {
        auto p = plan_projection();
        const auto plan_ref = p.ref("plan_ref");
        const auto event_ref = p.ref("event_ref");
        const auto parent_event_ref = p.ref("parent_event_ref");
        const auto root_event_ref = p.ref("root_event_ref");
        const auto receipt_id = p.id("receipt_id");
        const auto contribution_id = p.id("contribution_id");
        const auto head_revision = p.id("head_revision");
        GUARDED_SQL_EXPECT_COLUMNS(p, 0, header_columns);
        const auto rows = self().execute(
            p.select("FROM main.subathon_plan_headers WHERE plan_ref=? LIMIT 2", {bytes(ref)}));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, 7);
        if (this->string(row, plan_ref, true) != ref)
            self().fail(Reason::invalid_stored_data);
        core::PlanEvent e;
        e.event_ref = this->string(row, event_ref, true);
        e.parent_event_ref = this->optional_string(row, parent_event_ref);
        e.root_event_ref = this->string(row, root_event_ref, true);
        e.receipt_id = {this->id(row, receipt_id, true)};
        if (!this->null(row, contribution_id))
            e.contribution_id = core::ContributionId{this->id(row, contribution_id)};
        const auto head = this->id(row, head_revision, true);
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

    void key(const SqlRow &row, const PlanKey &e, const std::string &ref, std::uint64_t revision) {
        if (this->string(row, e.plan_ref, true) != ref ||
            this->id(row, e.revision, true) != revision)
            self().fail(Reason::invalid_stored_data);
    }

    // Validate every key's type and domain before comparing count and head.
    // This health check does not apply the full-read quota.
    void summary(const std::string &ref, const Header &h) {
        const QString bad =
            "coalesce(sum(CASE WHEN typeof(revision)<>'blob' OR length(revision)<>8 OR "
            "revision=X'0000000000000000' THEN 1 ELSE 0 END),0)";
        auto p = plan_projection();
        const auto count = p.computed("count(*)");
        // min() and max() of a stored column keep the column's own kind (C1).
        const auto first = p.id("min(revision)");
        const auto last = p.id("max(revision)");
        const auto invalid = p.computed(bad);
        const auto rows = self().execute(
            p.select("FROM main.subathon_plan_revisions WHERE plan_ref=?", {bytes(ref)}));
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, 4);
        const auto n = this->integer(row, count);
        if (n <= 0 || this->integer(row, invalid) != 0 || this->id(row, first, true) != 1 ||
            this->id(row, last, true) != h.head || std::uint64_t(n) != h.head)
            self().fail(Reason::invalid_stored_data);
    }

    void selected_max(const std::string &ref, const Header &h) {
        auto p = plan_projection();
        const PlanKey k{p.ref("plan_ref"), p.id("revision")};
        const auto rows =
            self().execute(p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? ORDER "
                                    "BY revision DESC LIMIT 1",
                                    {bytes(ref)}));
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        this->shape(rows.front(), 2);
        key(rows.front(), k, ref, h.head);
    }

    bool dependent(const std::string &ref, std::uint64_t revision) {
        const QString bad =
            "coalesce(sum(CASE WHEN typeof(requires_historical_valuation)<>'integer' OR "
            "requires_historical_valuation NOT IN (0,1) THEN 1 ELSE 0 END),0)";
        auto p = plan_projection();
        const auto count = p.computed("count(*)");
        const auto invalid = p.computed(bad);
        // The max of a stored scalar column keeps the column's kind (C1).
        const auto any = p.scalar("coalesce(max(requires_historical_valuation),0)");
        const auto rows = self().execute(
            p.select("FROM main.subathon_plan_requests WHERE plan_ref=? AND revision=?",
                     {bytes(ref), encode_plan_revision_uint64(revision)}));
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, 3);
        if (this->integer(row, count) < 0 || this->integer(row, invalid) != 0)
            self().fail(Reason::invalid_stored_data);
        return this->enumeration(row, any, 1) != 0;
    }

    void parent_target(const std::string &ref, const core::CapturedPlanRevision &r) {
        if (!r.parent_revision)
            return;
        auto p = plan_projection();
        const PlanKey k{p.ref("plan_ref"), p.id("revision")};
        const auto rows = self().execute(
            p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? AND revision=? LIMIT 2",
                     {bytes(ref), encode_plan_revision_uint64(*r.parent_revision)}));
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        this->shape(rows.front(), 2);
        key(rows.front(), k, ref, *r.parent_revision);
    }

    SqlRows children(const QString &table, const guarded_sql::Projection &p, const ChildKey &k,
                     const std::string &ref, std::uint64_t revision) {
        auto rows = self().execute(p.select(
            "FROM main." + table + " WHERE plan_ref=? AND revision=? ORDER BY ordinal LIMIT ?",
            {bytes(ref), encode_plan_revision_uint64(revision),
             qint64(self().plan_child_limit() + 1)}));
        if (rows.size() > self().plan_child_limit())
            self().fail(Reason::result_limit);
        qint64 ordinal = 0;
        for (const auto &row : rows) {
            this->shape(row, p.size());
            key(row, k.key, ref, revision);
            if (this->integer(row, k.ordinal) != ++ordinal)
                self().fail(Reason::invalid_stored_data);
        }
        return rows;
    }

    // Validate both SQL component shapes before checking their shared bound.
    // Only then invoke the canonical mathematical decoder. A component withheld
    // above its bound (C3) is decided by its length companion (C4).
    core::Exact exact(const SqlRow &row, guarded_sql::Component n, guarded_sql::Component d) {
        for (const auto &e : {n, d}) {
            const auto &length = row[e.length], &value = row[e.value];
            if (!this->type(row, e, "blob") ||
                (length.metaType().id() != QMetaType::Int &&
                 length.metaType().id() != QMetaType::LongLong) ||
                length.toLongLong() <= 0 ||
                (length.toLongLong() <= e.bound &&
                 (value.metaType().id() != QMetaType::QByteArray ||
                  value.toByteArray().size() != length.toLongLong())))
                self().fail(Reason::invalid_stored_data);
        }
        if (row[n.length].toLongLong() > n.bound || row[d.length].toLongLong() > d.bound)
            self().fail(Reason::result_limit);
        try {
            return decode_plan_exact({row[n.value].toByteArray(), row[d.value].toByteArray()},
                                     n.bound);
        } catch (const SqlitePlanInputFailure &) {
            self().fail(Reason::invalid_stored_data);
        }
    }

    void body(const std::string &ref, core::CapturedPlanRevision &r) {
        {
            auto p = plan_projection();
            const auto k = child_key(p);
            const auto rule_ref = p.ref("rule_ref"), version_ref = p.ref("version_ref");
            const auto selected = p.scalar("selected");
            const auto explanation = p.value("explanation");
            GUARDED_SQL_EXPECT_COLUMNS(p, 0, rule_columns);
            const auto rules = children("subathon_plan_rules", p, k, ref, r.revision);
            r.rules.reserve(size_t(rules.size()));
            for (const auto &row : rules)
                r.rules.push_back({this->string(row, rule_ref), this->string(row, version_ref),
                                   this->enumeration(row, selected, 1) != 0,
                                   this->string(row, explanation)});
        }
        {
            auto p = plan_projection();
            const auto k = child_key(p);
            const std::array refs{p.ref("definition_version_ref"),
                                  p.ref("instance_revision_ref"),
                                  p.ref("target_ref"),
                                  p.ref("group_ref"),
                                  p.ref("group_operator"),
                                  p.ref("target_operator")};
            const auto factor = p.value("original_factor_decimal");
            GUARDED_SQL_EXPECT_COLUMNS(p, 0, modifier_columns);
            const auto modifiers = children("subathon_plan_modifiers", p, k, ref, r.revision);
            r.modifiers.reserve(size_t(modifiers.size()));
            for (const auto &row : modifiers)
                r.modifiers.push_back({this->string(row, refs[0]), this->string(row, refs[1]),
                                       this->string(row, refs[2]), this->string(row, refs[3]),
                                       this->string(row, refs[4]), this->string(row, refs[5]),
                                       this->string(row, factor)});
        }
        auto p = plan_projection();
        const auto k = child_key(p);
        const auto action_ref = p.ref("action_ref"),
                   action_version_ref = p.ref("action_version_ref"), rule_ref = p.ref("rule_ref"),
                   target_ref = p.ref("target_ref");
        const auto unit = p.scalar("unit");
        const auto historical = p.scalar("requires_historical_valuation");
        const auto numerator = p.component("exact_numerator");
        const auto denominator = p.component("exact_denominator");
        const auto units = p.scalar("requested_units");
        const auto explanation = p.value("calculation_explanation");
        const auto reversal = p.ref("reversal_behavior_ref");
        GUARDED_SQL_EXPECT_COLUMNS(p, 0, request_columns);
        const auto requests = children("subathon_plan_requests", p, k, ref, r.revision);
        r.captured.requested_effects.reserve(size_t(requests.size()));
        for (const auto &row : requests)
            r.captured.requested_effects.push_back(
                {this->string(row, action_ref), this->string(row, action_version_ref),
                 this->string(row, rule_ref), this->string(row, target_ref),
                 static_cast<core::RequestedUnit>(this->enumeration(row, unit, 2)),
                 this->enumeration(row, historical, 1) != 0, exact(row, numerator, denominator),
                 this->integer(row, units), this->string(row, explanation),
                 this->string(row, reversal)});
    }

    core::CapturedPlanRevision revision_key(const SqlRow &row, const RevisionEntries &e,
                                            const std::string &ref) {
        core::CapturedPlanRevision r;
        r.revision = this->id(row, e.key.revision, true);
        key(row, e.key, ref, r.revision);
        if (!this->null(row, e.parent_revision))
            r.parent_revision = this->id(row, e.parent_revision, true);
        return r;
    }

    // The four override cells, absent on revision 1 and present after it.
    bool override_absent(const SqlRow &row, const RevisionEntries &e) {
        return this->null(row, e.override_authority) && this->null(row, e.override_actor_ref) &&
               this->null(row, e.override_reason) && this->null(row, e.override_decision_ref);
    }

    void validate_revision_metadata(const SqlRow &row, const RevisionEntries &e,
                                    core::CapturedPlanRevision &r) {
        if (r.revision == 1) {
            if (r.parent_revision || !override_absent(row, e))
                self().fail(Reason::invalid_stored_data);
        } else {
            if (!r.parent_revision || *r.parent_revision != r.revision - 1 ||
                this->enumeration(row, e.override_authority, 2) != 2)
                self().fail(Reason::invalid_stored_data);
            r.override_decision = core::PlanOverrideDecision{
                core::OverrideAuthority::authorized, this->string(row, e.override_actor_ref, true),
                this->string(row, e.override_reason, true),
                this->string(row, e.override_decision_ref, true)};
        }
    }

    // A format 1 row as scalar() returns it: resolved, its exact cells not read yet.
    static bool unhydrated(const core::CapturedPlanRevision &r) {
        const auto &v = r.captured.valuation;
        return v.state == core::PlanValuationState::resolved && !v.historical && !v.exact;
    }
    // Codec refusals and allocation failures of the feature's own construction on stored
    // bytes; SQL stays outside, so its outcomes keep their own reasons.
    template <class F> auto decoded(F &&f) -> decltype(f()) {
        try {
            return f();
        } catch (const core::ExactValuationFailure &e) {
            self().fail(plan_valuation::stored_reason<Reason>(e.code()));
        } catch (const std::bad_alloc &) {
            self().fail(Reason::valuation_allocation_failure);
        }
    }
    guarded_sql::Projection exact_projection(qsizetype document_bytes) {
        auto b = this->bounds();
        b.reference = std::min(limits().reference_bytes, plan_valuation::reference_bytes);
        b.value = std::min(limits().value_bytes, plan_valuation::reference_bytes);
        b.document = std::min(limits().value_bytes, document_bytes);
        return guarded_sql::Projection::triples(b);
    }
    struct ExactCells {
        core::ExactValuationDocument key;
        std::optional<std::string> snapshot_ref;
    };
    ExactCells exact_cells(const std::string &ref, std::uint64_t revision) {
        auto p = exact_projection(plan_valuation::key_bytes);
        const auto format = p.value("exact_format_ref");
        const auto document = p.document("exact_document");
        const auto snapshot_ref = p.ref("exact_snapshot_ref");
        const auto rows = self().execute(
            p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? AND revision=? LIMIT 2",
                     {bytes(ref), encode_plan_revision_uint64(revision)}));
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, p.size());
        return {{this->string(row, format, true), this->string(row, document)},
                this->optional_string(row, snapshot_ref)};
    }
    std::optional<core::ExactValuationDocument> snapshot_document(const std::string &ref) {
        auto p = exact_projection(plan_valuation::snapshot_bytes);
        const auto snapshot_ref = p.ref("snapshot_ref");
        const auto format = p.value("format_ref");
        const auto document = p.document("document");
        const auto rows = self().execute(p.select(
            "FROM main.subathon_valuation_snapshots WHERE snapshot_ref=? LIMIT 2", {bytes(ref)}));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        this->shape(row, p.size());
        if (this->string(row, snapshot_ref, true) != ref)
            self().fail(Reason::invalid_stored_data);
        return core::ExactValuationDocument{this->string(row, format, true),
                                            this->string(row, document)};
    }
    // The complete value of a selected revision, with its own copy of the shared snapshot.
    void hydrate(const std::string &ref, core::CapturedPlanRevision &r) {
        auto cells = exact_cells(ref, r.revision);
        RetainedExactValuationDocument stored{std::move(cells.key), std::nullopt};
        if (cells.snapshot_ref)
            stored.snapshot = snapshot_document(*cells.snapshot_ref);
        auto value = decoded([&] { return decode_retained_exact_valuation(stored); });
        const auto &v = value.data();
        const auto *basis = std::get_if<core::SnapshotValuationBasis>(&v.basis);
        if (cells.snapshot_ref.has_value() != (basis != nullptr) ||
            (basis && basis->snapshot.data().snapshot_ref != *cells.snapshot_ref) ||
            !plan_valuation::projects(r.captured, v.original_money, v.resolution_ref))
            self().fail(Reason::invalid_stored_data);
        r.captured.valuation.exact = std::move(value);
    }
    // Metadata of an exact revision that is not selected (§6 l.474-481): its key and the
    // presence of the target row. The body of that snapshot is neither read nor certified.
    void check_exact(const std::string &ref, const core::CapturedPlanRevision &r) {
        const auto cells = exact_cells(ref, r.revision);
        const auto key = decoded([&] { return inspect_retained_exact_valuation(cells.key); });
        if (key.snapshot_ref != cells.snapshot_ref ||
            !plan_valuation::projects(r.captured, key.original_money, key.resolution_ref))
            self().fail(Reason::invalid_stored_data);
        if (!key.snapshot_ref)
            return;
        auto p = plan_projection();
        const auto count = p.computed("count(*)");
        const auto rows = self().execute(
            p.select("FROM main.subathon_valuation_snapshots WHERE snapshot_ref=? AND "
                     "typeof(format_ref)='blob' AND length(format_ref) BETWEEN 1 AND ? AND "
                     "typeof(document)='blob' AND length(document) BETWEEN 1 AND ?",
                     {bytes(*key.snapshot_ref), qint64(plan_valuation::reference_bytes),
                      qint64(plan_valuation::snapshot_bytes)}));
        if (rows.size() != 1)
            self().fail(Reason::invalid_stored_data);
        this->shape(rows.front(), p.size());
        if (this->integer(rows.front(), count) != 1)
            self().fail(Reason::invalid_stored_data);
    }
    // A format 1 row, seen only with the v23 projection, returns `resolved` without any
    // value: the caller hydrates or checks its exact cells. Under the old projection, which
    // the private selected readers keep, it fails on the NULL legacy cells.
    core::CapturedPlanRevision scalar(const SqlRow &row, const RevisionEntries &e,
                                      const std::string &ref, const Header &h, qsizetype columns) {
        this->shape(row, columns);
        auto r = revision_key(row, e, ref);
        r.captured.event = h.event;
        r.captured.contribution_state = {
            static_cast<core::PaymentEvidence>(this->enumeration(row, e.payment_evidence, 3)),
            this->read_conditions(row, e.conditions)};
        this->read_settlement("subathon_plan_revision_settlements", "plan_ref=? AND revision=?",
                              {bytes(ref), encode_plan_revision_uint64(r.revision)},
                              r.captured.contribution_state.conditions);
        auto &v = r.captured.valuation;
        v.state =
            static_cast<core::PlanValuationState>(this->enumeration(row, e.valuation_state, 2));
        const bool exact =
            e.valuation_format && this->enumeration(row, *e.valuation_format, 1) == 1;
        if (v.state == core::PlanValuationState::resolved && !exact) {
            core::HistoricalValuation q{this->string(row, e.historical_resolution_ref),
                                        {this->string(row, e.historical_original_decimal),
                                         this->string(row, e.historical_currency)},
                                        this->string(row, e.comparison_currency),
                                        this->string(row, e.effective_rate_decimal),
                                        this->optional_string(row, e.fetched_rate_decimal),
                                        this->string(row, e.snapshot_ref),
                                        this->optional_string(row, e.rate_source_ref),
                                        {},
                                        {},
                                        this->optional_string(row, e.manual_decision_ref)};
            if (!this->null(row, e.rate_timestamp_utc_ms))
                q.rate_timestamp_utc_ms = this->integer(row, e.rate_timestamp_utc_ms);
            if (!this->null(row, e.fetch_timestamp_utc_ms))
                q.fetch_timestamp_utc_ms = this->integer(row, e.fetch_timestamp_utc_ms);
            v.historical = std::move(q);
        } else if ((exact && v.state != core::PlanValuationState::resolved) ||
                   !this->null(row, e.historical_resolution_ref) ||
                   !this->null(row, e.historical_original_decimal) ||
                   !this->null(row, e.historical_currency) ||
                   !this->null(row, e.comparison_currency) ||
                   !this->null(row, e.effective_rate_decimal) ||
                   !this->null(row, e.fetched_rate_decimal) || !this->null(row, e.snapshot_ref) ||
                   !this->null(row, e.rate_source_ref) ||
                   !this->null(row, e.rate_timestamp_utc_ms) ||
                   !this->null(row, e.fetch_timestamp_utc_ms) ||
                   !this->null(row, e.manual_decision_ref))
            self().fail(Reason::invalid_stored_data);
        validate_revision_metadata(row, e, r);
        const bool needs_value = dependent(ref, r.revision);
        if (!exact && !valid_valuation(v, h.event, needs_value, limits().reference_bytes,
                                       limits().value_bytes))
            self().fail(Reason::invalid_stored_data);
        return r;
    }
};

} // namespace subathon::server::sqlite_row_values
