// SPDX-License-Identifier: GPL-3.0-or-later
#include "sqlite_plan_reader_p.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_plan_valuation_p.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <subathon/server/retained_exact_valuation.hpp>
#include <subathon/server/sqlite_application_plans.hpp>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <utility>

namespace subathon::server {
namespace sqlite_row_values {
using namespace core;

const QStringList header_columns{"plan_ref",       "event_ref",  "parent_event_ref",
                                 "root_event_ref", "receipt_id", "contribution_id",
                                 "head_revision"};

const QStringList revision_columns{"plan_ref",
                                   "revision",
                                   "parent_revision",
                                   "payment_evidence",
                                   "monetary",
                                   "original_decimal",
                                   "currency",
                                   "resolution_ref",
                                   "missing_rate",
                                   "review",
                                   "evidence_policy",
                                   "policy_ref",
                                   "decision_choice",
                                   "decision_ref",
                                   "decision_actor_ref",
                                   "application",
                                   "reversal",
                                   "settlement",
                                   "valuation_state",
                                   "historical_resolution_ref",
                                   "historical_original_decimal",
                                   "historical_currency",
                                   "comparison_currency",
                                   "effective_rate_decimal",
                                   "fetched_rate_decimal",
                                   "snapshot_ref",
                                   "rate_source_ref",
                                   "rate_timestamp_utc_ms",
                                   "fetch_timestamp_utc_ms",
                                   "manual_decision_ref",
                                   "override_authority",
                                   "override_actor_ref",
                                   "override_reason",
                                   "override_decision_ref"};

const QStringList rule_columns{"plan_ref",    "revision", "ordinal",    "rule_ref",
                               "version_ref", "selected", "explanation"};

const QStringList modifier_columns{"plan_ref",
                                   "revision",
                                   "ordinal",
                                   "definition_version_ref",
                                   "instance_revision_ref",
                                   "target_ref",
                                   "group_ref",
                                   "group_operator",
                                   "target_operator",
                                   "original_factor_decimal"};

const QStringList request_columns{"plan_ref",
                                  "revision",
                                  "ordinal",
                                  "action_ref",
                                  "action_version_ref",
                                  "rule_ref",
                                  "target_ref",
                                  "unit",
                                  "requires_historical_valuation",
                                  "exact_numerator",
                                  "exact_denominator",
                                  "requested_units",
                                  "calculation_explanation",
                                  "reversal_behavior_ref"};

bool valid_valuation(const core::PlanValuation &v, const core::PlanEvent &event, bool dependent,
                     qsizetype reference_bytes, qsizetype value_bytes) {
    // Exactly one alternative when resolved, otherwise none (exact-valuation-storage-v1 §7).
    if ((int(v.state) < 0 || int(v.state) > 2) ||
        int(v.historical.has_value()) + int(v.exact.has_value()) !=
            int(v.state == PlanValuationState::resolved) ||
        (v.state == PlanValuationState::missing_historical && dependent))
        return false;
    if (!v.historical)
        return true;
    const auto &q = *v.historical;
    return event.facts.money && q.original_money == *event.facts.money &&
           bounded(q.resolution_ref, reference_bytes) &&
           bounded(q.original_money.original_decimal, value_bytes) &&
           bounded(q.original_money.currency, value_bytes) &&
           bounded(q.comparison_currency, value_bytes) &&
           bounded(q.effective_rate_decimal, value_bytes) &&
           (!q.fetched_rate_decimal || bounded(*q.fetched_rate_decimal, value_bytes)) &&
           bounded(q.snapshot_ref, reference_bytes) &&
           (!q.source_ref || bounded(*q.source_ref, reference_bytes)) &&
           (!q.manual_decision_ref || bounded(*q.manual_decision_ref, reference_bytes));
}
} // namespace sqlite_row_values
namespace {
using namespace sqlite_row_values;
using namespace core;
using plan_valuation::ExactRow;
using plan_valuation::SnapshotRow;
using Input = SqlitePlanInputError;
using Reason = SqlitePlanStorageReason;
// Exact approved physical proposal; prefixes are obtained from their pure factory.
const std::array<QString, 5> migration_sql{
    "CREATE TABLE subathon_plan_headers(plan_ref BLOB NOT NULL CHECK(typeof(plan_ref)='blob' AN"
    "D length(plan_ref)>0) PRIMARY KEY, event_ref BLOB NOT NULL CHECK(typeof(event_ref)='blob' "
    "AND length(event_ref)>0), parent_event_ref BLOB CHECK(parent_event_ref IS NULL OR (typeof("
    "parent_event_ref)='blob')), root_event_ref BLOB NOT NULL CHECK(typeof(root_event_ref)='blo"
    "b' AND length(root_event_ref)>0), receipt_id BLOB NOT NULL CHECK(typeof(receipt_id)='blob'"
    " AND length(receipt_id)=8 AND receipt_id<>X'0000000000000000') REFERENCES subathon_receipt"
    "s(receipt_id), contribution_id BLOB CHECK(contribution_id IS NULL OR (typeof(contribution_"
    "id)='blob' AND length(contribution_id)=8)) REFERENCES subathon_contributions(contribution_"
    "id), head_revision BLOB NOT NULL CHECK(typeof(head_revision)='blob' AND length(head_revisi"
    "on)=8 AND head_revision<>X'0000000000000000'))",
    "CREATE TABLE subathon_plan_revisions(plan_ref BLOB NOT NULL CHECK(typeof(plan_ref)='blob' "
    "AND length(plan_ref)>0) REFERENCES subathon_plan_headers(plan_ref), revision BLOB NOT NULL"
    " CHECK(typeof(revision)='blob' AND length(revision)=8 AND revision<>X'0000000000000000'), "
    "parent_revision BLOB CHECK(parent_revision IS NULL OR (typeof(parent_revision)='blob' AND "
    "length(parent_revision)=8 AND parent_revision<>X'0000000000000000')), payment_evidence INT"
    "EGER NOT NULL CHECK(typeof(payment_evidence)='integer' AND payment_evidence BETWEEN 0 AND "
    "3), monetary INTEGER NOT NULL CHECK(typeof(monetary)='integer' AND monetary BETWEEN 0 AND "
    "1), original_decimal BLOB, currency BLOB, resolution_ref BLOB CHECK(resolution_ref IS NULL"
    " OR (typeof(resolution_ref)='blob')), missing_rate INTEGER NOT NULL CHECK(typeof(missing_r"
    "ate)='integer' AND missing_rate BETWEEN 0 AND 1), review INTEGER NOT NULL CHECK(typeof(rev"
    "iew)='integer' AND review BETWEEN 0 AND 3), evidence_policy INTEGER NOT NULL CHECK(typeof("
    "evidence_policy)='integer' AND evidence_policy BETWEEN 0 AND 2), policy_ref BLOB NOT NULL "
    "CHECK(typeof(policy_ref)='blob'), decision_choice INTEGER, decision_ref BLOB, decision_act"
    "or_ref BLOB, application INTEGER NOT NULL CHECK(typeof(application)='integer' AND applicat"
    "ion BETWEEN 0 AND 1), reversal INTEGER NOT NULL CHECK(typeof(reversal)='integer' AND rever"
    "sal BETWEEN 0 AND 2), settlement INTEGER NOT NULL CHECK(typeof(settlement)='integer' AND s"
    "ettlement BETWEEN 0 AND 1), valuation_state INTEGER NOT NULL CHECK(typeof(valuation_state)"
    "='integer' AND valuation_state BETWEEN 0 AND 2), historical_resolution_ref BLOB, historica"
    "l_original_decimal BLOB, historical_currency BLOB, comparison_currency BLOB, effective_rat"
    "e_decimal BLOB, fetched_rate_decimal BLOB, snapshot_ref BLOB, rate_source_ref BLOB, rate_t"
    "imestamp_utc_ms INTEGER, fetch_timestamp_utc_ms INTEGER, manual_decision_ref BLOB, overrid"
    "e_authority INTEGER, override_actor_ref BLOB, override_reason BLOB, override_decision_ref "
    "BLOB, PRIMARY KEY(plan_ref,revision), FOREIGN KEY(plan_ref,parent_revision) REFERENCES sub"
    "athon_plan_revisions(plan_ref,revision), CHECK((original_decimal IS NULL AND currency IS N"
    "ULL) OR (typeof(original_decimal)='blob' AND typeof(currency)='blob')), CHECK((decision_ch"
    "oice IS NULL AND decision_ref IS NULL AND decision_actor_ref IS NULL) OR (typeof(decision_"
    "choice)='integer' AND decision_choice IN (0,1) AND typeof(decision_ref)='blob' AND typeof("
    "decision_actor_ref)='blob')), CHECK((valuation_state IN (0,1) AND historical_resolution_re"
    "f IS NULL AND historical_original_decimal IS NULL AND historical_currency IS NULL AND comp"
    "arison_currency IS NULL AND effective_rate_decimal IS NULL AND fetched_rate_decimal IS NUL"
    "L AND snapshot_ref IS NULL AND rate_source_ref IS NULL AND rate_timestamp_utc_ms IS NULL A"
    "ND fetch_timestamp_utc_ms IS NULL AND manual_decision_ref IS NULL) OR (valuation_state=2 A"
    "ND typeof(historical_resolution_ref)='blob' AND typeof(historical_original_decimal)='blob'"
    " AND typeof(historical_currency)='blob' AND typeof(comparison_currency)='blob' AND typeof("
    "effective_rate_decimal)='blob' AND typeof(snapshot_ref)='blob' AND (fetched_rate_decimal I"
    "S NULL OR typeof(fetched_rate_decimal)='blob') AND (rate_source_ref IS NULL OR typeof(rate"
    "_source_ref)='blob') AND (manual_decision_ref IS NULL OR typeof(manual_decision_ref)='blob"
    "') AND (rate_timestamp_utc_ms IS NULL OR typeof(rate_timestamp_utc_ms)='integer') AND (fet"
    "ch_timestamp_utc_ms IS NULL OR typeof(fetch_timestamp_utc_ms)='integer'))), CHECK((revisio"
    "n=X'0000000000000001' AND parent_revision IS NULL AND override_authority IS NULL AND overr"
    "ide_actor_ref IS NULL AND override_reason IS NULL AND override_decision_ref IS NULL) OR (r"
    "evision<>X'0000000000000001' AND typeof(parent_revision)='blob' AND length(parent_revision"
    ")=8 AND parent_revision<>X'0000000000000000' AND parent_revision<revision AND typeof(overr"
    "ide_authority)='integer' AND override_authority=2 AND typeof(override_actor_ref)='blob' AN"
    "D length(override_actor_ref)>0 AND typeof(override_reason)='blob' AND length(override_reas"
    "on)>0 AND typeof(override_decision_ref)='blob' AND length(override_decision_ref)>0)))",
    "CREATE TABLE subathon_plan_rules(plan_ref BLOB NOT NULL CHECK(typeof(plan_ref)='blob' AND "
    "length(plan_ref)>0), revision BLOB NOT NULL CHECK(typeof(revision)='blob' AND length(revis"
    "ion)=8 AND revision<>X'0000000000000000'), ordinal INTEGER NOT NULL CHECK(typeof(ordinal)="
    "'integer' AND ordinal>0), rule_ref BLOB NOT NULL CHECK(typeof(rule_ref)='blob'), version_r"
    "ef BLOB NOT NULL CHECK(typeof(version_ref)='blob'), selected INTEGER NOT NULL CHECK(typeof"
    "(selected)='integer' AND selected BETWEEN 0 AND 1), explanation BLOB NOT NULL CHECK(typeof"
    "(explanation)='blob'), PRIMARY KEY(plan_ref,revision,ordinal), FOREIGN KEY(plan_ref,revisi"
    "on) REFERENCES subathon_plan_revisions(plan_ref,revision))",
    "CREATE TABLE subathon_plan_modifiers(plan_ref BLOB NOT NULL CHECK(typeof(plan_ref)='blob' "
    "AND length(plan_ref)>0), revision BLOB NOT NULL CHECK(typeof(revision)='blob' AND length(r"
    "evision)=8 AND revision<>X'0000000000000000'), ordinal INTEGER NOT NULL CHECK(typeof(ordin"
    "al)='integer' AND ordinal>0), definition_version_ref BLOB NOT NULL CHECK(typeof(definition"
    "_version_ref)='blob'), instance_revision_ref BLOB NOT NULL CHECK(typeof(instance_revision_"
    "ref)='blob'), target_ref BLOB NOT NULL CHECK(typeof(target_ref)='blob'), group_ref BLOB NO"
    "T NULL CHECK(typeof(group_ref)='blob'), group_operator BLOB NOT NULL CHECK(typeof(group_op"
    "erator)='blob'), target_operator BLOB NOT NULL CHECK(typeof(target_operator)='blob'), orig"
    "inal_factor_decimal BLOB NOT NULL CHECK(typeof(original_factor_decimal)='blob'), PRIMARY K"
    "EY(plan_ref,revision,ordinal), FOREIGN KEY(plan_ref,revision) REFERENCES subathon_plan_rev"
    "isions(plan_ref,revision))",
    "CREATE TABLE subathon_plan_requests(plan_ref BLOB NOT NULL CHECK(typeof(plan_ref)='blob' A"
    "ND length(plan_ref)>0), revision BLOB NOT NULL CHECK(typeof(revision)='blob' AND length(re"
    "vision)=8 AND revision<>X'0000000000000000'), ordinal INTEGER NOT NULL CHECK(typeof(ordina"
    "l)='integer' AND ordinal>0), action_ref BLOB NOT NULL CHECK(typeof(action_ref)='blob'), ac"
    "tion_version_ref BLOB NOT NULL CHECK(typeof(action_version_ref)='blob'), rule_ref BLOB NOT"
    " NULL CHECK(typeof(rule_ref)='blob'), target_ref BLOB NOT NULL CHECK(typeof(target_ref)='b"
    "lob'), unit INTEGER NOT NULL CHECK(typeof(unit)='integer' AND unit BETWEEN 0 AND 2), requi"
    "res_historical_valuation INTEGER NOT NULL CHECK(typeof(requires_historical_valuation)='int"
    "eger' AND requires_historical_valuation BETWEEN 0 AND 1), exact_numerator BLOB NOT NULL CH"
    "ECK(typeof(exact_numerator)='blob' AND length(exact_numerator)>0), exact_denominator BLOB "
    "NOT NULL CHECK(typeof(exact_denominator)='blob' AND length(exact_denominator)>0), requeste"
    "d_units INTEGER NOT NULL CHECK(typeof(requested_units)='integer'), calculation_explanation"
    " BLOB NOT NULL CHECK(typeof(calculation_explanation)='blob'), reversal_behavior_ref BLOB N"
    "OT NULL CHECK(typeof(reversal_behavior_ref)='blob'), PRIMARY KEY(plan_ref,revision,ordinal"
    "), FOREIGN KEY(plan_ref,revision) REFERENCES subathon_plan_revisions(plan_ref,revision))",
};
[[noreturn]] void invalid(Input error) { throw SqlitePlanInputFailure(error); }
template <class E> bool enum_in(E v, int maximum) { return int(v) >= 0 && int(v) <= maximum; }
void validate_options(SqlitePlanLimits l) {
    const auto count = [](qsizetype n) {
        return n > 0 && n < std::numeric_limits<qsizetype>::max() &&
               std::uintmax_t(n) < std::uintmax_t(std::numeric_limits<qint64>::max());
    };
    if (l.reference_bytes <= 0 || l.value_bytes <= 0 || l.component_bytes <= 0 ||
        !count(l.revisions_per_full_find) || !count(l.items_per_vector) ||
        !count(l.items_per_full_find) ||
        std::uintmax_t(l.revisions_per_full_find) >=
            std::vector<CapturedPlanRevision>{}.max_size() ||
        std::uintmax_t(l.items_per_vector) >= std::vector<RuleSelection>{}.max_size() ||
        std::uintmax_t(l.items_per_vector) >= std::vector<ModifierSelection>{}.max_size() ||
        std::uintmax_t(l.items_per_vector) >= std::vector<RequestedEffect>{}.max_size() ||
        std::uintmax_t(l.items_per_full_find) >= std::numeric_limits<size_t>::max())
        invalid(Input::invalid_options);
}
void preflight(const std::string &ref, SqlitePlanLimits l) {
    validate_options(l);
    if (!bounded(ref, l.reference_bytes, true))
        invalid(Input::invalid_plan_ref);
}
void validate_receipt(const ContributionReceipt &receipt, SqlitePlanLimits limits) {
    if (!valid_receipt_fields(receipt, limits.reference_bytes, limits.value_bytes))
        invalid(Input::invalid_event);
}

void validate_conditions(const core::ContributionConditions &c, SqlitePlanLimits limits) {
    if (!valid_conditions(c, limits.reference_bytes, limits.value_bytes))
        invalid(Input::invalid_contribution_state);
}

void validate_state(const core::ContributionState &state, SqlitePlanLimits limits) {
    if (!enum_in(state.payment_evidence, 3))
        invalid(Input::invalid_contribution_state);
    validate_conditions(state.conditions, limits);
}
// Returns the prepared exact rows, so the store encodes an exact value only once.
std::optional<ExactRow> validate_revision(const std::string &ref, const CapturedPlanRevision &r,
                                          bool initial, SqlitePlanLimits l) {
    if (initial ? (r.revision != 1 || r.parent_revision.has_value())
                : (r.revision <= 1 || !r.parent_revision || *r.parent_revision == 0 ||
                   *r.parent_revision == std::numeric_limits<std::uint64_t>::max() ||
                   r.revision != *r.parent_revision + 1))
        invalid(Input::invalid_revision);
    if (r.rules.size() > size_t(l.items_per_vector) ||
        r.modifiers.size() > size_t(l.items_per_vector) ||
        r.captured.requested_effects.size() > size_t(l.items_per_vector))
        invalid(Input::collection_limit);
    if (initial ? r.override_decision.has_value()
                : (!r.override_decision ||
                   r.override_decision->authority != OverrideAuthority::authorized ||
                   !bounded(r.override_decision->actor_ref, l.reference_bytes, true) ||
                   !bounded(r.override_decision->reason, l.value_bytes, true) ||
                   !bounded(r.override_decision->decision_ref, l.reference_bytes, true)))
        invalid(Input::invalid_override);
    const auto &e = r.captured.event;
    if (e.receipt_id.value == 0)
        invalid(Input::invalid_receipt_id);
    if (!bounded(e.event_ref, l.reference_bytes, true) ||
        !bounded(e.root_event_ref, l.reference_bytes, true) ||
        (e.parent_event_ref && !bounded(*e.parent_event_ref, l.reference_bytes)))
        invalid(Input::invalid_event);
    validate_receipt({e.receipt_id, e.identity, e.facts, e.arrival}, l);
    validate_state(r.captured.contribution_state, l);
    const bool dependent =
        std::any_of(r.captured.requested_effects.begin(), r.captured.requested_effects.end(),
                    [](const auto &q) { return q.requires_historical_valuation; });
    if (!valid_valuation(r.captured.valuation, e, dependent, l.reference_bytes, l.value_bytes))
        invalid(Input::invalid_valuation);
    auto exact = plan_valuation::admit(ref, r, l);
    for (const auto &v : r.rules)
        if (!bounded(v.rule_ref, l.reference_bytes) || !bounded(v.version_ref, l.reference_bytes) ||
            !bounded(v.explanation, l.value_bytes))
            invalid(Input::invalid_rule);
    for (const auto &v : r.modifiers)
        if (!bounded(v.definition_version_ref, l.reference_bytes) ||
            !bounded(v.instance_revision_ref, l.reference_bytes) ||
            !bounded(v.target_ref, l.reference_bytes) || !bounded(v.group_ref, l.reference_bytes) ||
            !bounded(v.group_operator, l.reference_bytes) ||
            !bounded(v.target_operator, l.reference_bytes) ||
            !bounded(v.original_factor_decimal, l.value_bytes))
            invalid(Input::invalid_modifier);
    for (const auto &v : r.captured.requested_effects) {
        if (!enum_in(v.unit, 2) || !bounded(v.action_ref, l.reference_bytes) ||
            !bounded(v.action_version_ref, l.reference_bytes) ||
            !bounded(v.rule_ref, l.reference_bytes) || !bounded(v.target_ref, l.reference_bytes) ||
            !bounded(v.calculation_explanation, l.value_bytes) ||
            !bounded(v.reversal_behavior_ref, l.reference_bytes))
            invalid(Input::invalid_request);
        (void)encode_plan_exact(v.exact_requested_units, l.component_bytes);
    }
    return exact;
}
[[noreturn]] void map_work_failure(const SqliteWorkFailure &e) {
    switch (e.error()) {
    case WorkError::busy:
        throw SqlitePlanStorageFailure(Reason::busy);
    case WorkError::sql_failure:
        throw SqlitePlanStorageFailure(Reason::sql_failure);
    case WorkError::resource_limit:
        throw SqlitePlanStorageFailure(Reason::resource_limit);
    case WorkError::result_limit:
        throw SqlitePlanStorageFailure(Reason::result_limit);
    default:
        throw;
    }
}
// The v23 plan schema with the exact columns, at exactly the authenticated heads 23 to 35,
// each by its own witness and never as a range (C4, 872.6, K19, 1046.14, #1387, #882,
// #963, #1470). A new head appends its witness here; the bundle audit has its own list.
bool exact_plan_schema(const SqliteWorkSession &session) {
    using Catalog = detail::CatalogWriterAccess;
    return Catalog::verified_v23(session) || Catalog::verified_v24(session) ||
           Catalog::verified_rules007(session) || Catalog::verified_v26(session) ||
           Catalog::verified_v27(session) || Catalog::verified_v28(session) ||
           Catalog::verified_v29(session) || Catalog::verified_v30(session) ||
           Catalog::verified_v31(session) || Catalog::verified_v32(session) ||
           Catalog::verified_v33(session) || Catalog::verified_v34(session) ||
           Catalog::verified_v35(session) || Catalog::verified_v36(session);
}
// The format tag of a stored plan row. A format 0 row with any exact cell filled reads as
// the unknown tag 2 and is refused as invalid stored data. typeof() loads no payload, and a
// healthy row returns its own tag at the same charge.
const QString checked_format =
    "CASE WHEN valuation_format=0 AND (typeof(exact_format_ref)<>'null' OR "
    "typeof(exact_document)<>'null' OR typeof(exact_snapshot_ref)<>'null') "
    "THEN 2 ELSE valuation_format END";
// Each operation uses a private ephemeral decoder. It owns no transaction and
// never inspects mutable receipt attempts/current contribution payloads.
class Access final : public PlanReader<Access, Reason> {
    friend PlanReader<Access, Reason>;
    friend RowReader<Access, Reason>;
  public:
    Access(SqliteWorkSession session, SqlitePlanLimits limits)
        : session_(std::move(session)), limits_(limits) {}
    bool settlement_carriers() const {
        return sqlite_row_values::settlement_carriers(session_);
    }
    template <class F> auto guarded(F &&f) -> decltype(f()) {
        try {
            return f();
        } catch (const SqlitePlanStorageFailure &) {
            throw;
        } catch (const SqliteWorkFailure &) {
            throw;
        } catch (...) {
            if (wrote_)
                session_.rollback();
            throw;
        }
    }
    SqlRows execute(const SqlStatement &s) {
        return execute_owning(session_, s, wrote_, map_work_failure);
    }
    [[noreturn]] void fail(Reason reason) {
        session_.rollback();
        wrote_ = false;
        throw SqlitePlanStorageFailure(reason);
    }
    qsizetype plan_child_limit() const { return limits_.items_per_vector; }
    static QByteArray receipt_key(core::ReceiptId receipt) {
        return encode_plan_revision_uint64(receipt.value);
    }
    std::optional<ContributionReceipt> original(core::ReceiptId receipt) {
        return read_original(receipt);
    }
    static std::uint64_t decode_id(const QByteArray &encoded) {
        return decode_plan_revision_uint64(encoded);
    }
    void resolve(const core::ReceiptArrival &arrival) {
        try {
            if (!arrival_refs_exist(session_, arrival, limits_.reference_bytes, limits_.value_bytes))
                fail(Reason::invalid_stored_data);
        } catch (const RetentionFailure &e) {
            // The retained primitive already established rollback; do not replace
            // its outcome with a second control operation on the closed unit.
            if (e.error() == RetentionError::invalid_stored_data)
                throw SqlitePlanStorageFailure(Reason::invalid_stored_data);
            if (e.error() == RetentionError::result_limit)
                throw SqlitePlanStorageFailure(Reason::result_limit);
            throw;
        } catch (const SqliteWorkFailure &e) {
            map_work_failure(e);
        }
    }
    void source(const PlanEvent &event) {
        const auto actual = original(event.receipt_id);
        if (!actual)
            fail(Reason::missing_receipt);
        if (event.contribution_id)
            contribution_identity(*event.contribution_id, Reason::missing_contribution);
        if (actual->identity != event.identity || actual->facts != event.facts ||
            actual->arrival != event.arrival)
            fail(Reason::receipt_mismatch);
    }
    // Aggregate validates every key's type/domain before comparing count/head.
    // No full-read quota is applied to this health check.
    std::optional<CapturedPlanRevision> selected_scalar(const std::string &ref,
                                                        std::uint64_t revision, const Header &h,
                                                        bool v23 = false,
                                                        bool initial_anchor = false) {
        auto p = plan_projection();
        const auto e = revision_entries(p, v23, checked_format);
        const auto rows = execute(
            p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? AND revision=? LIMIT 2",
                     {bytes(ref), encode_plan_revision_uint64(revision)}));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            fail(Reason::invalid_stored_data);
        auto r = scalar(rows.front(), e, ref, h, p.size());
        if (r.revision != revision)
            fail(Reason::invalid_stored_data);
        if (unhydrated(r)) {
            if (initial_anchor)
                check_exact(ref, r);
            else
                hydrate(ref, r);
        }
        return r;
    }
    // A format 1 row as scalar() returns it: resolved, its exact cells not read yet.
    static bool unhydrated(const CapturedPlanRevision &r) {
        const auto &v = r.captured.valuation;
        return v.state == PlanValuationState::resolved && !v.historical && !v.exact;
    }
    // Codec refusals and allocation failures of the feature's own construction on stored
    // bytes; SQL stays outside, so its outcomes keep their own reasons.
    template <class F> auto decoded(F &&f) -> decltype(f()) {
        try {
            return f();
        } catch (const ExactValuationFailure &e) {
            fail(plan_valuation::stored_reason(e.code()));
        } catch (const std::bad_alloc &) {
            fail(Reason::valuation_allocation_failure);
        }
    }
    guarded_sql::Projection exact_projection(qsizetype document_bytes) {
        auto b = bounds();
        b.reference = std::min(limits_.reference_bytes, plan_valuation::reference_bytes);
        b.value = std::min(limits_.value_bytes, plan_valuation::reference_bytes);
        b.document = std::min(limits_.value_bytes, document_bytes);
        return guarded_sql::Projection::triples(b);
    }
    struct ExactCells {
        ExactValuationDocument key;
        std::optional<std::string> snapshot_ref;
    };
    ExactCells exact_cells(const std::string &ref, std::uint64_t revision) {
        auto p = exact_projection(plan_valuation::key_bytes);
        const auto format = p.value("exact_format_ref");
        const auto document = p.document("exact_document");
        const auto snapshot_ref = p.ref("exact_snapshot_ref");
        const auto rows = execute(
            p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? AND revision=? LIMIT 2",
                     {bytes(ref), encode_plan_revision_uint64(revision)}));
        if (rows.size() != 1)
            fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        shape(row, p.size());
        return {{string(row, format, true), string(row, document)},
                optional_string(row, snapshot_ref)};
    }
    std::optional<ExactValuationDocument> snapshot_document(const std::string &ref) {
        auto p = exact_projection(plan_valuation::snapshot_bytes);
        const auto snapshot_ref = p.ref("snapshot_ref");
        const auto format = p.value("format_ref");
        const auto document = p.document("document");
        const auto rows = execute(p.select(
            "FROM main.subathon_valuation_snapshots WHERE snapshot_ref=? LIMIT 2", {bytes(ref)}));
        if (rows.isEmpty())
            return std::nullopt;
        if (rows.size() != 1)
            fail(Reason::invalid_stored_data);
        const auto &row = rows.front();
        shape(row, p.size());
        if (string(row, snapshot_ref, true) != ref)
            fail(Reason::invalid_stored_data);
        return ExactValuationDocument{string(row, format, true), string(row, document)};
    }
    // The complete value of a selected revision, with its own copy of the shared snapshot.
    void hydrate(const std::string &ref, CapturedPlanRevision &r) {
        auto cells = exact_cells(ref, r.revision);
        RetainedExactValuationDocument stored{std::move(cells.key), std::nullopt};
        if (cells.snapshot_ref)
            stored.snapshot = snapshot_document(*cells.snapshot_ref);
        auto value = decoded([&] { return decode_retained_exact_valuation(stored); });
        const auto &v = value.data();
        const auto *basis = std::get_if<SnapshotValuationBasis>(&v.basis);
        if (cells.snapshot_ref.has_value() != (basis != nullptr) ||
            (basis && basis->snapshot.data().snapshot_ref != *cells.snapshot_ref) ||
            !plan_valuation::projects(r.captured, v.original_money, v.resolution_ref))
            fail(Reason::invalid_stored_data);
        r.captured.valuation.exact = std::move(value);
    }
    // Metadata of an exact revision that is not selected (§6 l.474-481): its key and the
    // presence of the target row. The body of that snapshot is neither read nor certified.
    void check_exact(const std::string &ref, const CapturedPlanRevision &r) {
        const auto cells = exact_cells(ref, r.revision);
        const auto key = decoded([&] { return inspect_retained_exact_valuation(cells.key); });
        if (key.snapshot_ref != cells.snapshot_ref ||
            !plan_valuation::projects(r.captured, key.original_money, key.resolution_ref))
            fail(Reason::invalid_stored_data);
        if (!key.snapshot_ref)
            return;
        auto p = plan_projection();
        const auto count = p.computed("count(*)");
        const auto rows =
            execute(p.select("FROM main.subathon_valuation_snapshots WHERE snapshot_ref=? AND "
                             "typeof(format_ref)='blob' AND length(format_ref) BETWEEN 1 AND ? AND "
                             "typeof(document)='blob' AND length(document) BETWEEN 1 AND ?",
                             {bytes(*key.snapshot_ref), qint64(plan_valuation::reference_bytes),
                              qint64(plan_valuation::snapshot_bytes)}));
        if (rows.size() != 1)
            fail(Reason::invalid_stored_data);
        shape(rows.front(), p.size());
        if (integer(rows.front(), count) != 1)
            fail(Reason::invalid_stored_data);
    }
    // Charges one owned revision before the result grows by it.
    void charge(plan_valuation::Size &size, const CapturedPlanRevision &r) {
        if (!decoded([&] { return size.add(r); }))
            fail(Reason::result_limit);
    }
    void charge_selected(const std::string &ref, const CapturedPlanRevision &r) {
        if (!r.captured.valuation.exact)
            return;
        plan_valuation::Size size(ref, false);
        charge(size, r);
    }
    // Bounded keyset pages audit old structural metadata only. They do not load
    // or certify historical child strings/ordinals/rationals or the bodies of unselected
    // snapshots, nor impose read caps.
    void audit(const std::string &ref, const Header &h) {
        summary(ref, h);
        const bool v23 = exact_plan_schema(session_);
        std::uint64_t previous = 0;
        for (;;) {
            auto p = plan_projection();
            const auto e = revision_entries(p, v23, checked_format);
            const auto rows =
                execute(p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? "
                                 "AND revision>? ORDER BY revision LIMIT 64",
                                 {bytes(ref), encode_plan_revision_uint64(previous)}));
            if (rows.isEmpty())
                break;
            for (const auto &row : rows) {
                auto r = scalar(row, e, ref, h, p.size());
                if (previous == std::numeric_limits<std::uint64_t>::max() ||
                    r.revision != previous + 1)
                    fail(Reason::invalid_stored_data);
                if (unhydrated(r))
                    check_exact(ref, r);
                previous = r.revision;
            }
            if (rows.size() < 64)
                break;
        }
        if (previous != h.head)
            fail(Reason::invalid_stored_data);
    }
    // Validate BOTH SQL component shapes before their common size check, then
    // invoke the canonical mathematical decoder; no repair/normalization on read.
    std::optional<ApplicationPlan> find(const std::string &ref) {
        const auto h = header(ref);
        if (!h)
            return std::nullopt;
        summary(ref, *h);
        if (h->head > std::uint64_t(limits_.revisions_per_full_find))
            fail(Reason::result_limit);
        const bool v23 = exact_plan_schema(session_);
        std::optional<plan_valuation::Size> budget; // from the first exact revision on
        ApplicationPlan result{ref, {}};
        result.revisions.reserve(size_t(h->head));
        std::uintmax_t total = 0;
        for (std::uint64_t n = 1;; ++n) {
            auto r = selected_scalar(ref, n, *h, v23);
            if (!r)
                fail(Reason::invalid_stored_data);
            body(ref, *r);
            for (const auto size :
                 {r->rules.size(), r->modifiers.size(), r->captured.requested_effects.size()}) {
                if (std::uintmax_t(size) > std::uintmax_t(limits_.items_per_full_find) - total)
                    fail(Reason::result_limit);
                total += size;
            }
            if (!budget && r->captured.valuation.exact) {
                budget.emplace(ref, true);
                for (const auto &earlier : result.revisions)
                    charge(*budget, earlier);
            }
            if (budget)
                charge(*budget, *r);
            result.revisions.push_back(std::move(*r));
            if (n == h->head)
                break;
        }
        return result;
    }
    std::optional<SqlitePlanRevisionSnapshot> targeted(const std::string &ref,
                                                       std::uint64_t revision) {
        const auto h = header(ref);
        if (!h)
            return std::nullopt;
        selected_max(ref, *h);
        const bool v23 = exact_plan_schema(session_);
        const auto initial = selected_scalar(ref, 1, *h, v23, revision != 1);
        if (!initial)
            fail(Reason::invalid_stored_data);
        auto r = revision == 1 ? initial : selected_scalar(ref, revision, *h, v23);
        if (!r)
            return std::nullopt;
        parent_target(ref, *r);
        body(ref, *r);
        charge_selected(ref, *r);
        return SqlitePlanRevisionSnapshot{ref, std::move(*r)};
    }
    // Before the first read: an exact value needs the exact columns, no migration here.
    void require_exact_schema(const std::optional<ExactRow> &exact) {
        if (exact && !exact_plan_schema(session_))
            fail(Reason::unsupported_valuation_schema);
    }
    // Before the first own write: whether the shared snapshot still has to be inserted.
    // Identical format and bytes are reused; anything else under the key is a conflict.
    bool new_snapshot(const std::optional<ExactRow> &exact) {
        if (!exact || !exact->snapshot)
            return false;
        const auto &s = *exact->snapshot;
        auto p = plan_projection();
        const auto same = p.scalar("same");
        const auto rows =
            execute(p.select("FROM (SELECT format_ref=? AND document=? AS same FROM "
                             "main.subathon_valuation_snapshots WHERE snapshot_ref=?)",
                             {s.format_ref, s.document, s.snapshot_ref}));
        if (rows.isEmpty())
            return true;
        shape(rows.front(), p.size());
        if (rows.size() != 1 || enumeration(rows.front(), same, 1) != 1)
            fail(Reason::snapshot_identity_conflict);
        return false;
    }
    SqlitePlanInitialDisposition retain(const std::string &ref, const CapturedPlanRevision &r,
                                        const std::optional<ExactRow> &exact);
    SqlitePlanAppendDisposition append(const std::string &ref, std::uint64_t expected,
                                       const CapturedPlanRevision &r,
                                       const std::optional<ExactRow> &exact);

  private:
    SqliteWorkSession session_;
    SqlitePlanLimits limits_;
    bool wrote_{false};
    void write(const std::vector<SqlStatement> &prepared) {
        wrote_ = true;
        for (const auto &statement : prepared)
            (void)execute(statement);
    }
};

// Build every allocating SQL/value buffer before the first own write. The
// operation guard still covers writer-side allocations and the entire caller unit.
std::vector<SqlStatement> prepared_revision(const std::string &ref, const CapturedPlanRevision &r,
                                            bool initial, SqlitePlanLimits limits,
                                            const std::optional<ExactRow> &exact,
                                            bool new_snapshot) {
    std::vector<SqlStatement> statements;
    size_t count = 4; // snapshot, header, revision and the C1046-L side row

    for (const auto n : {r.rules.size(), r.modifiers.size(), r.captured.requested_effects.size()}) {
        if (n > statements.max_size() - count)
            throw std::length_error("Plan statement capacity exceeded");
        count += n;
    }
    statements.reserve(count);
    const auto plan = bytes(ref), revision = encode_plan_revision_uint64(r.revision);
    const auto &e = r.captured.event;
    if (new_snapshot) {
        const SnapshotRow &s = *exact->snapshot;
        statements.push_back(insertion("subathon_valuation_snapshots",
                                       {"snapshot_ref", "format_ref", "document"},
                                       {s.snapshot_ref, s.format_ref, s.document}));
    }
    if (initial)
        statements.push_back(insertion(
            "subathon_plan_headers", header_columns,
            {plan, bytes(e.event_ref),
             e.parent_event_ref ? QVariant(bytes(*e.parent_event_ref)) : QVariant{},
             bytes(e.root_event_ref), encode_plan_revision_uint64(e.receipt_id.value),
             e.contribution_id ? QVariant(encode_plan_revision_uint64(e.contribution_id->value))
                               : QVariant{},
             revision}));
    QList<QVariant> values{
        plan, revision,
        r.parent_revision ? QVariant(encode_plan_revision_uint64(*r.parent_revision)) : QVariant{},
        int(r.captured.contribution_state.payment_evidence)};
    values.append(condition_values(r.captured.contribution_state.conditions));
    values.append(int(r.captured.valuation.state));
    if (const auto &h = r.captured.valuation.historical) {
        const auto &q = *h;
        values.append(
            {bytes(q.resolution_ref), bytes(q.original_money.original_decimal),
             bytes(q.original_money.currency), bytes(q.comparison_currency),
             bytes(q.effective_rate_decimal),
             q.fetched_rate_decimal ? QVariant(bytes(*q.fetched_rate_decimal)) : QVariant{},
             bytes(q.snapshot_ref), q.source_ref ? QVariant(bytes(*q.source_ref)) : QVariant{},
             q.rate_timestamp_utc_ms ? QVariant(qint64(*q.rate_timestamp_utc_ms)) : QVariant{},
             q.fetch_timestamp_utc_ms ? QVariant(qint64(*q.fetch_timestamp_utc_ms)) : QVariant{},
             q.manual_decision_ref ? QVariant(bytes(*q.manual_decision_ref)) : QVariant{}});
    } else
        for (int i = 0; i < 11; ++i)
            values.append(QVariant{});
    if (const auto &decision = r.override_decision)
        values.append({int(decision->authority), bytes(decision->actor_ref),
                       bytes(decision->reason), bytes(decision->decision_ref)});
    else
        for (int i = 0; i < 4; ++i)
            values.append(QVariant{});
    // Only an exact value names the v23 columns, so old schemas keep their statement.
    auto columns = revision_columns;
    if (exact) {
        columns += {"valuation_format", "exact_format_ref", "exact_document", "exact_snapshot_ref"};
        values.append({1, exact->format_ref, exact->document,
                       exact->snapshot ? QVariant(exact->snapshot->snapshot_ref) : QVariant{}});
    }
    statements.push_back(insertion("subathon_plan_revisions", columns, std::move(values)));
    if (const auto &a = r.captured.contribution_state.conditions.settlement_admission;
        !default_settlement(a))
        statements.push_back(settlement_insertion("subathon_plan_revision_settlements",
                                                  {"plan_ref", "revision"}, {plan, revision}, a));
    qint64 ordinal = 0;
    for (const auto &v : r.rules)
        statements.push_back(
            insertion("subathon_plan_rules", rule_columns,
                      {plan, revision, ++ordinal, bytes(v.rule_ref), bytes(v.version_ref),
                       int(v.selected), bytes(v.explanation)}));
    ordinal = 0;
    for (const auto &v : r.modifiers)
        statements.push_back(insertion(
            "subathon_plan_modifiers", modifier_columns,
            {plan, revision, ++ordinal, bytes(v.definition_version_ref),
             bytes(v.instance_revision_ref), bytes(v.target_ref), bytes(v.group_ref),
             bytes(v.group_operator), bytes(v.target_operator), bytes(v.original_factor_decimal)}));
    ordinal = 0;
    for (const auto &v : r.captured.requested_effects) {
        const auto components = encode_plan_exact(v.exact_requested_units, limits.component_bytes);
        statements.push_back(
            insertion("subathon_plan_requests", request_columns,
                      {plan, revision, ++ordinal, bytes(v.action_ref), bytes(v.action_version_ref),
                       bytes(v.rule_ref), bytes(v.target_ref), int(v.unit),
                       int(v.requires_historical_valuation), components.numerator,
                       components.denominator, qint64(v.requested_units),
                       bytes(v.calculation_explanation), bytes(v.reversal_behavior_ref)}));
    }
    if (!initial)
        statements.push_back(
            {"UPDATE main.subathon_plan_headers SET head_revision=? WHERE plan_ref=?",
             {revision, plan}});
    return statements;
}
SqlitePlanInitialDisposition Access::retain(const std::string &ref, const CapturedPlanRevision &r,
                                            const std::optional<ExactRow> &exact) {
    if (const auto h = header(ref)) {
        audit(ref, *h);
        auto old = selected_scalar(ref, 1, *h, exact_plan_schema(session_));
        if (!old)
            fail(Reason::invalid_stored_data);
        body(ref, *old);
        charge_selected(ref, *old);
        return *old == r ? SqlitePlanInitialDisposition::already_present
                         : SqlitePlanInitialDisposition::conflict;
    }
    source(r.captured.event);
    const auto statements = prepared_revision(ref, r, true, limits_, exact, new_snapshot(exact));
    write(statements);
    return SqlitePlanInitialDisposition::inserted;
}
SqlitePlanAppendDisposition Access::append(const std::string &ref, std::uint64_t expected,
                                           const CapturedPlanRevision &r,
                                           const std::optional<ExactRow> &exact) {
    const auto h = header(ref);
    if (!h)
        return SqlitePlanAppendDisposition::missing_plan;
    audit(ref, *h);
    if (expected != h->head)
        return SqlitePlanAppendDisposition::stale_head;
    if (h->head == std::numeric_limits<std::uint64_t>::max())
        fail(Reason::revision_exhausted);
    if (r.revision != h->head + 1 || r.parent_revision != h->head)
        return SqlitePlanAppendDisposition::revision_conflict;
    if (r.captured.event != h->event)
        return SqlitePlanAppendDisposition::event_conflict;
    const auto statements = prepared_revision(ref, r, false, limits_, exact, new_snapshot(exact));
    write(statements);
    return SqlitePlanAppendDisposition::appended;
}

boost::multiprecision::cpp_int integer_value(const QByteArray &text) {
    using boost::multiprecision::cpp_int;
    const bool negative = text.front() == '-';
    const qsizetype start = negative ? 1 : 0;
    if (start == text.size() || (text[start] == '0' && text.size() - start != 1) ||
        (negative && text[start] == '0'))
        invalid(Input::invalid_exact);
    cpp_int value = 0;
    for (qsizetype i = start; i < text.size(); ++i) {
        const auto ch = text[i];
        if (ch < '0' || ch > '9')
            invalid(Input::invalid_exact);
        value *= 10;
        value += ch - '0';
    }
    return negative ? -value : value;
}
} // namespace

QByteArray encode_plan_revision_uint64(std::uint64_t value) {
    QByteArray encoded(8, '\0');
    for (int i = 7; i >= 0; --i) {
        encoded[i] = char(value & 255U);
        value >>= 8;
    }
    return encoded;
}
std::uint64_t decode_plan_revision_uint64(const QByteArray &encoded) {
    if (encoded.isNull() || encoded.size() != 8)
        invalid(Input::invalid_codec);
    std::uint64_t value = 0;
    for (const auto byte : encoded)
        value = (value << 8) | static_cast<unsigned char>(byte);
    return value;
}
SqlitePlanExactComponents encode_plan_exact(const core::Exact &value, qsizetype limit) {
    if (limit <= 0)
        invalid(Input::invalid_options);
    const auto n = boost::multiprecision::numerator(value).str(),
               d = boost::multiprecision::denominator(value).str();
    if (n.size() > size_t(limit) || d.size() > size_t(limit))
        invalid(Input::exact_component_limit);
    return {bytes(n), bytes(d)};
}
core::Exact decode_plan_exact(const SqlitePlanExactComponents &components, qsizetype limit) {
    if (limit <= 0)
        invalid(Input::invalid_options);
    if (components.numerator.isEmpty() || components.denominator.isEmpty())
        invalid(Input::invalid_exact);
    if (components.numerator.size() > limit || components.denominator.size() > limit)
        invalid(Input::exact_component_limit);
    using boost::multiprecision::cpp_int;
    const cpp_int n = integer_value(components.numerator),
                  d = integer_value(components.denominator);
    if (d <= 0 || (n == 0 && d != 1))
        invalid(Input::invalid_exact);
    cpp_int a = n < 0 ? -n : n, b = d;
    while (b != 0) {
        cpp_int remainder = a % b;
        a = std::move(b);
        b = std::move(remainder);
    }
    if (a != 1)
        invalid(Input::invalid_exact);
    return core::Exact(n) / core::Exact(d);
}
MigrationManifest application_plan_repository_manifest() {
    auto manifest = contribution_repository_manifest();
    MigrationStep step;
    step.version = 4;
    step.id = "captured-application-plans-v1";
    for (const auto &sql : migration_sql)
        step.sql.append(sql);
    step.expected_schema = manifest.steps.back().expected_schema;
    const QStringList tables{"subathon_plan_headers", "subathon_plan_revisions",
                             "subathon_plan_rules", "subathon_plan_modifiers",
                             "subathon_plan_requests"};
    for (qsizetype i = 0; i < tables.size(); ++i) {
        step.expected_schema.append({"table", tables[i], tables[i], migration_sql[size_t(i)]});
        step.expected_schema.append(
            {"index", "sqlite_autoindex_" + tables[i] + "_1", tables[i], std::nullopt});
    }
    std::sort(step.expected_schema.begin(), step.expected_schema.end(),
              [](const auto &a, const auto &b) {
                  return a.type < b.type || (a.type == b.type && a.name < b.name);
              });
    manifest.steps.append(std::move(step));
    manifest.supported_starting_versions = {0, 1, 2, 3, 4};
    return manifest;
}
SqliteApplicationPlanStore::SqliteApplicationPlanStore(SqliteWorkSession session,
                                                       SqlitePlanLimits limits)
    : session_(std::move(session)), limits_(limits) {}
SqlitePlanInitialDisposition
SqliteApplicationPlanStore::retain_initial(const std::string &ref,
                                           const core::CapturedPlanRevision &r) const {
    preflight(ref, limits_);
    const auto exact = validate_revision(ref, r, true, limits_);
    sqlite_row_values::require_settlement_carrier(session_,
                               r.captured.contribution_state.conditions.settlement_admission);
    Access access(session_, limits_);
    access.require_exact_schema(exact);
    return access.guarded([&] { return access.retain(ref, r, exact); });
}
std::optional<core::ApplicationPlan>
SqliteApplicationPlanStore::find(const std::string &ref) const {
    preflight(ref, limits_);
    Access access(session_, limits_);
    return access.guarded([&] { return access.find(ref); });
}
std::optional<SqlitePlanRevisionSnapshot>
SqliteApplicationPlanStore::find_revision(const std::string &ref, std::uint64_t revision) const {
    preflight(ref, limits_);
    if (revision == 0)
        invalid(Input::invalid_revision);
    Access access(session_, limits_);
    return access.guarded([&] { return access.targeted(ref, revision); });
}
SqlitePlanAppendDisposition
SqliteApplicationPlanStore::append(const std::string &ref, std::uint64_t expected,
                                   const core::CapturedPlanRevision &r) const {
    preflight(ref, limits_);
    const auto exact = validate_revision(ref, r, false, limits_);
    sqlite_row_values::require_settlement_carrier(session_,
                               r.captured.contribution_state.conditions.settlement_admission);
    Access access(session_, limits_);
    access.require_exact_schema(exact);
    return access.guarded([&] { return access.append(ref, expected, r, exact); });
}
} // namespace subathon::server
