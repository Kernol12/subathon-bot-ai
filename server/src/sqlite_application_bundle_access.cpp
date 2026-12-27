// SPDX-License-Identifier: GPL-3.0-or-later
#include "contribution_review_writer_access.hpp"
#include "sqlite_application_bundle_access_p.hpp"
#include "sqlite_application_bundle_values.hpp"
#include "sqlite_clock_follow_p.hpp"
#include "sqlite_financial_catalog.hpp"
#include "sqlite_migration_inspection.hpp"
#include "sqlite_selected_record_read.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <subathon/server/sqlite_contributions.hpp>
#include <subathon/server/sqlite_retained_context.hpp>
#include <tuple>
#include <utility>
namespace subathon::server {
namespace bundle_access {
using namespace core;
using Reason = SqliteBundleStorageReason;
using SD = SqliteBundleStageDisposition;
using CK = ApplicationComponentKind;
using AR = ApplicationArithmeticRole;

[[noreturn]] void map_work_failure(const SqliteWorkFailure &e) {
    switch (e.error()) {
    case WorkError::busy:
        throw SqliteBundleStorageFailure(Reason::busy);
    case WorkError::sql_failure:
        throw SqliteBundleStorageFailure(Reason::sql_failure);
    case WorkError::resource_limit:
        throw SqliteBundleStorageFailure(Reason::resource_limit);
    case WorkError::result_limit:
        throw SqliteBundleStorageFailure(Reason::result_limit);
    default:
        throw;
    }
}
const QStringList app_states_columns{"token",
                                     "format_ref",
                                     "document",
                                     "configuration_ref",
                                     "lifecycle",
                                     "phase",
                                     "main_remaining_ms",
                                     "grace_remaining_ms",
                                     "awaiting_confirmation",
                                     "time_debt_ms",
                                     "balance_count"};
const QStringList app_balances_columns{"token", "balance_kind", "target_ref", "units"};
const QStringList app_head_columns{"singleton", "token"};
const QStringList app_operations_columns{
    "operation_scope",    "operation_ref",    "operation_kind", "subject_kind",
    "receipt_id",         "contribution_id",  "plan_ref",       "plan_revision",
    "head_token",         "before_token",     "after_token",    "advance_explanation",
    "choices_format_ref", "choices_document", "reversal_ref"};
const QStringList app_contributions_columns{
    "operation_scope", "operation_ref",    "contribution_id",    "payment_evidence",
    "monetary",        "original_decimal", "currency",           "resolution_ref",
    "missing_rate",    "review",           "evidence_policy",    "policy_ref",
    "decision_choice", "decision_ref",     "decision_actor_ref", "application",
    "reversal",        "settlement",       "application_after"};
const QStringList app_claims_columns{"subject_kind", "subject_id", "operation_scope",
                                     "operation_ref"};
const QStringList app_effects_columns{"operation_scope",
                                      "operation_ref",
                                      "request_ordinal",
                                      "plan_ref",
                                      "plan_revision",
                                      "arithmetic_role",
                                      "unit",
                                      "exact_numerator",
                                      "exact_denominator",
                                      "requested_units",
                                      "residual_numerator",
                                      "residual_denominator",
                                      "maximum_main_ms",
                                      "deficit_policy",
                                      "deficit_disposition",
                                      "application_explanation"};
const QStringList app_components_columns{"operation_scope", "operation_ref", "request_ordinal",
                                         "component_kind",  "units",         "before_token",
                                         "target_ref"};
const QStringList app_transitions_columns{"operation_scope", "operation_ref", "ordinal",
                                          "transition"};
const QStringList app_jobs_columns{
    "operation_scope", "operation_ref", "ordinal",    "job_ref", "source_request_ordinal",
    "group_ref",       "group_ordinal", "format_ref", "document"};
const QStringList app_results_columns{"operation_scope", "operation_ref",    "format_ref",
                                      "document",        "effect_count",     "component_count",
                                      "job_count",       "transition_count", "reversal_count"};
const QStringList app_audit_columns{"operation_scope", "operation_ref", "actor_ref", "decision_ref",
                                    "reason",          "format_ref",    "document"};
const QStringList app_reversals_columns{"operation_scope",         "operation_ref",
                                        "request_ordinal",         "original_scope",
                                        "original_operation",      "original_request_ordinal",
                                        "original_component_kind", "basis_position",
                                        "fraction_numerator",      "fraction_denominator",
                                        "entitlement_numerator",   "entitlement_denominator",
                                        "residual_numerator",      "residual_denominator",
                                        "previous_cumulative",     "cumulative",
                                        "requested_increment",     "full_refund"};
const QStringList app_reversal_heads_columns{"original_scope",
                                             "original_operation",
                                             "original_request_ordinal",
                                             "original_component_kind",
                                             "basis_position",
                                             "cumulative",
                                             "last_scope",
                                             "last_operation",
                                             "last_request_ordinal"};

StateEntries state_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    StateEntries e;
    e.token = p.ref("token");
    e.envelope = envelope_entries(p);
    e.configuration_ref = p.ref("configuration_ref");
    e.lifecycle = p.scalar("lifecycle");
    e.phase = p.scalar("phase");
    e.main_remaining_ms = p.scalar("main_remaining_ms");
    e.grace_remaining_ms = p.scalar("grace_remaining_ms");
    e.awaiting_confirmation = p.scalar("awaiting_confirmation");
    e.time_debt_ms = p.scalar("time_debt_ms");
    e.balance_count = p.scalar("balance_count");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, app_states_columns);
    return e;
}
BalanceEntries balance_entries(guarded_sql::Projection &p, bool units) {
    [[maybe_unused]] const auto from = p.size();
    BalanceEntries e{p.ref("token"), p.scalar("balance_kind"), p.ref("target_ref"), {}};
    if (units)
        e.units = p.scalar("units");
    GUARDED_SQL_EXPECT_COLUMNS(p, from,
                               units ? app_balances_columns : app_balances_columns.mid(0, 3));
    return e;
}
OperationEntries operation_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    OperationEntries e;
    e.key = operation_key_entries(p);
    e.operation_kind = p.scalar("operation_kind");
    e.subject_kind = p.scalar("subject_kind");
    e.receipt_id = p.id("receipt_id");
    e.contribution_id = p.id("contribution_id");
    e.plan_ref = p.ref("plan_ref");
    e.plan_revision = p.id("plan_revision");
    e.head_token = p.ref("head_token");
    e.before_token = p.ref("before_token");
    e.after_token = p.ref("after_token");
    e.advance_explanation = p.value("advance_explanation");
    e.choices = envelope_entries(p, "choices_");
    e.reversal_ref = p.ref("reversal_ref");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, app_operations_columns);
    return e;
}
EffectEntries effect_entries(guarded_sql::Projection &p, bool full) {
    [[maybe_unused]] const auto from = p.size();
    EffectEntries e;
    e.key = operation_key_entries(p);
    e.request_ordinal = p.scalar("request_ordinal");
    e.plan_ref = p.ref("plan_ref");
    e.plan_revision = p.id("plan_revision");
    e.arithmetic_role = p.scalar("arithmetic_role");
    e.unit = p.scalar("unit");
    if (full) {
        EffectDetailEntries d;
        d.exact_numerator = p.component("exact_numerator");
        d.exact_denominator = p.component("exact_denominator");
        d.requested_units = p.scalar("requested_units");
        d.residual_numerator = p.component("residual_numerator");
        d.residual_denominator = p.component("residual_denominator");
        d.maximum_main_ms = p.scalar("maximum_main_ms");
        d.deficit_policy = p.scalar("deficit_policy");
        d.deficit_disposition = p.scalar("deficit_disposition");
        d.application_explanation = p.value("application_explanation");
        e.detail = d;
    }
    GUARDED_SQL_EXPECT_COLUMNS(p, from, full ? app_effects_columns : app_effects_columns.mid(0, 7));
    return e;
}
ReversalEntries reversal_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    ReversalEntries e;
    e.key = operation_key_entries(p);
    e.request_ordinal = p.scalar("request_ordinal");
    e.original_scope = p.ref("original_scope");
    e.original_operation = p.ref("original_operation");
    e.original_request_ordinal = p.scalar("original_request_ordinal");
    e.original_component_kind = p.scalar("original_component_kind");
    e.basis_position = p.scalar("basis_position");
    e.fraction_numerator = p.component("fraction_numerator");
    e.fraction_denominator = p.component("fraction_denominator");
    e.entitlement_numerator = p.component("entitlement_numerator");
    e.entitlement_denominator = p.component("entitlement_denominator");
    e.residual_numerator = p.component("residual_numerator");
    e.residual_denominator = p.component("residual_denominator");
    e.previous_cumulative = p.scalar("previous_cumulative");
    e.cumulative = p.scalar("cumulative");
    e.requested_increment = p.scalar("requested_increment");
    e.full_refund = p.scalar("full_refund");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, app_reversals_columns);
    return e;
}
ReversalHeadEntries reversal_head_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    ReversalHeadEntries e;
    e.original_scope = p.ref("original_scope");
    e.original_operation = p.ref("original_operation");
    e.original_request_ordinal = p.scalar("original_request_ordinal");
    e.original_component_kind = p.scalar("original_component_kind");
    e.basis_position = p.scalar("basis_position");
    e.cumulative = p.scalar("cumulative");
    e.last_scope = p.ref("last_scope");
    e.last_operation = p.ref("last_operation");
    e.last_request_ordinal = p.scalar("last_request_ordinal");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, app_reversal_heads_columns);
    return e;
}

Access::Access(SqliteWorkSession s, SqliteBundleLimits l, ReadPolicy policy)
    : session_(std::move(s)), limits_(l), policy_(policy) {}

bool Access::selected() const { return policy_ == ReadPolicy::selected; }

SqlRows Access::execute(const SqlStatement &s) {
    if (selected())
        return session_.execute(s);
    return execute_owning(session_, s, wrote_, map_work_failure);
}
[[noreturn]] void Access::fail(Reason reason) {
    if (selected())
        throw reason == Reason::result_limit || reason == Reason::resource_limit
            ? selected_record_read::Failure::resource_limit
            : selected_record_read::Failure::invalid_data;
    session_.rollback();
    wrote_ = false;
    throw SqliteBundleStorageFailure(reason);
}

void Access::resolve(const core::ReceiptArrival &arrival) {
    if (selected()) {
        if (!selected_retained({RetainedKind::configuration, arrival.configuration_ref}) ||
            !selected_retained({RetainedKind::arrival_context, arrival.modifier_context_ref}))
            fail(Reason::invalid_stored_data);
        return;
    }
    const auto refs = std::tie(arrival.configuration_ref, arrival.modifier_context_ref);
    const bool shared_references = review_history_ || immutable_reads_;
    if (shared_references && checked_arrival_ &&
        refs == std::tie(checked_arrival_->first, checked_arrival_->second))
        return;
    try {
        if (!arrival_refs_exist(session_, arrival, limits_.reference_bytes, limits_.value_bytes))
            fail(Reason::invalid_stored_data);
        if (shared_references) {
            checked_arrival_.emplace(arrival.configuration_ref, arrival.modifier_context_ref);
            checked_configuration_ = arrival.configuration_ref;
        }
    } catch (const RetentionFailure &e) {
        // The retained primitive already established rollback; do not replace
        // its outcome with a second control operation on the closed unit.
        if (e.error() == RetentionError::invalid_stored_data)
            throw SqliteBundleStorageFailure(Reason::invalid_stored_data);
        if (e.error() == RetentionError::result_limit)
            throw SqliteBundleStorageFailure(Reason::result_limit);
        throw;
    } catch (const SqliteWorkFailure &e) {
        map_work_failure(e);
    }
}

std::optional<ContributionReceipt> Access::original(core::ReceiptId receipt) {
    if (immutable_reads_ && checked_receipt_ && checked_receipt_->id == receipt)
        return checked_receipt_;
    auto result = read_original(receipt);
    if (immutable_reads_ && result)
        checked_receipt_ = *result;
    return result;
}

std::optional<CapturedPlanRevision>
Access::selected_scalar(const std::string &ref, std::uint64_t revision, const Header &h) {
    auto p = projection();
    const auto e = revision_entries(p);
    const auto rows = execute(
        p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? AND revision=? LIMIT 2",
                 {bytes(ref), encode_plan_revision_uint64(revision)}));
    if (rows.isEmpty())
        return std::nullopt;
    if (rows.size() != 1)
        fail(Reason::invalid_stored_data);
    shape(rows.front(), p.size());
    auto r = scalar(rows.front(), e, ref, h, p.size());
    if (r.revision != revision)
        fail(Reason::invalid_stored_data);
    return r;
}

std::optional<CapturedPlanRevision> Access::audit(const std::string &ref, const Header &h,
                                                  std::uint64_t wanted, bool owning_read) {
    summary(ref, h);
    // The v23 plan schema, at exactly the authenticated heads {23, 24, 25, 26, 27, 28, 29, 30, 31} (C4,
    // 872.6, K19, 1046.14, #1387, #882, #963, #1470).
    const bool v23 = owning_read && (detail::CatalogWriterAccess::verified_v23(session_) ||
                                     detail::CatalogWriterAccess::verified_v24(session_) ||
                                     detail::CatalogWriterAccess::verified_rules007(session_) ||
                                     detail::CatalogWriterAccess::verified_v26(session_) ||
                                     detail::CatalogWriterAccess::verified_v27(session_) ||
                                     detail::CatalogWriterAccess::verified_v28(session_) ||
                                     detail::CatalogWriterAccess::verified_v29(session_) ||
                                     detail::CatalogWriterAccess::verified_v30(session_) ||
                                     detail::CatalogWriterAccess::verified_v31(session_) ||
                                     detail::CatalogWriterAccess::verified_v32(session_) ||
                                     detail::CatalogWriterAccess::verified_v33(session_) ||
                                     detail::CatalogWriterAccess::verified_v34(session_) ||
                                     detail::CatalogWriterAccess::verified_v35(session_) ||
                                     detail::CatalogWriterAccess::verified_v36(session_));
    auto p = projection();
    const auto e = revision_entries(p, v23);
    std::optional<CapturedPlanRevision> result;
    std::uint64_t previous = 0;
    for (;;) {
        const auto rows = execute(p.select("FROM main.subathon_plan_revisions WHERE plan_ref=? "
                                           "AND revision>? ORDER BY revision LIMIT 65",
                                           {bytes(ref), encode_plan_revision_uint64(previous)}));
        if (rows.isEmpty())
            break;
        for (qsizetype index = 0; index < std::min<qsizetype>(64, rows.size()); ++index) {
            const auto &row = rows[index];
            shape(row, p.size());
            CapturedPlanRevision r;
            if (v23 && enumeration(row, *e.valuation_format, 1) == 1) {
                // An unselected exact revision contributes only chain metadata.
                r = revision_key(row, e, ref);
                if (r.revision == wanted)
                    fail(Reason::invalid_stored_data);
                validate_revision_metadata(row, e, r);
            } else {
                r = scalar(row, e, ref, h, p.size());
            }
            if (previous == std::numeric_limits<std::uint64_t>::max() || r.revision != previous + 1)
                fail(Reason::invalid_stored_data);
            previous = r.revision;
            if (r.revision == wanted)
                result = std::move(r);
        }
        if (rows.size() <= 64)
            break;
    }
    if (previous != h.head)
        fail(Reason::invalid_stored_data);
    return result;
}

std::optional<SqlRow> Access::one(const QString &table, const guarded_sql::Projection &p,
                                  const QString &where, Values values, bool required) {
    auto rows =
        execute(p.select("FROM main." + table + " WHERE " + where + " LIMIT 2", std::move(values)));
    if (rows.isEmpty()) {
        if (required)
            fail(Reason::invalid_stored_data);
        return std::nullopt;
    }
    if (rows.size() != 1)
        fail(Reason::invalid_stored_data);
    shape(rows.front(), p.size());
    return rows.front();
}

Access::Values Access::operation_values(const ApplicationOperationKey &k) {
    return {bytes(k.operation_scope), bytes(k.operation_ref)};
}

QString Access::operation_where() { return "operation_scope=? AND operation_ref=?"; }

void Access::operation_key(const SqlRow &row, const OperationKeyEntries &e,
                           const ApplicationOperationKey &key_) {
    if (string(row, e.scope, true) != key_.operation_scope ||
        string(row, e.ref, true) != key_.operation_ref)
        fail(Reason::invalid_stored_data);
}

std::optional<RetainedDocument> Access::selected_retained(const RetainedKey &k) {
    const bool configuration = k.kind == RetainedKind::configuration;
    auto p = projection();
    const auto reference = p.ref("reference");
    const auto document = p.value("document");
    std::optional<guarded_sql::Ref> configuration_ref;
    if (!configuration)
        configuration_ref = p.ref("configuration_ref");
    auto r = one(configuration ? "subathon_retained_configurations" : "subathon_retained_contexts",
                 p, "reference=?", {bytes(k.reference)});
    if (!r)
        return {};
    if (string(*r, reference, true) != k.reference)
        fail(Reason::invalid_stored_data);
    auto doc = bytes(string(*r, document));
    std::optional<ConfigurationReference> link;
    if (configuration_ref && !null(*r, *configuration_ref)) {
        link = ConfigurationReference{string(*r, *configuration_ref, true)};
        if (!selected_retained({RetainedKind::configuration, link->reference}))
            fail(Reason::invalid_stored_data);
    }
    return RetainedDocument{k, std::move(doc), std::move(link)};
}

void Access::config(const std::string &ref) {
    if ((review_history_ || immutable_reads_) && checked_configuration_ == ref)
        return;
    if (selected()) {
        if (!selected_retained({RetainedKind::configuration, ref}))
            fail(Reason::invalid_stored_data);
        return;
    }
    try {
        if (!SqliteRetainedContextStore(session_, {limits_.reference_bytes, limits_.value_bytes})
                 .find({RetainedKind::configuration, ref}))
            fail(Reason::invalid_stored_data);
    } catch (const RetentionFailure &e) {
        if (e.error() == RetentionError::result_limit)
            throw SqliteBundleStorageFailure(Reason::result_limit);
        if (e.error() == RetentionError::invalid_stored_data)
            throw SqliteBundleStorageFailure(Reason::invalid_stored_data);
        throw;
    } catch (const SqliteWorkFailure &e) {
        map_work_failure(e);
    }
    if (review_history_ || immutable_reads_)
        checked_configuration_ = ref;
}

void Access::result_size(size_t items, size_t total_bytes) {
    if (items > size_t(limits_.result_items) || total_bytes > size_t(limits_.owned_bytes))
        fail(Reason::result_limit);
}

size_t Access::add_result_items(size_t a, size_t b) {
    if (b > std::numeric_limits<size_t>::max() - a)
        fail(Reason::result_limit);
    return a + b;
}

size_t Access::plan_items(const CapturedPlanRevision &p) {
    return add_result_items(add_result_items(p.rules.size(), p.modifiers.size()),
                            p.captured.requested_effects.size());
}

void Access::record_bytes(bundle_detail::ByteCount &count, const RecordedApplicationBundle &v) {
    bundle_detail::count_bytes(count, v.intent);
    bundle_detail::count_bytes(count, v.persisted_head);
    bundle_detail::count_bytes(count, v.advanced_before);
    bundle_detail::count_bytes(count, v.after);
    bundle_detail::count_bytes(count, v.advance_explanation);
    if (v.contribution) {
        count.add(8 + 1);
        bundle_detail::count_bytes(count, v.contribution->before);
    }
    for (const auto &e : v.effects)
        bundle_detail::count_bytes(count, e);
    for (const auto &j : v.jobs)
        bundle_detail::count_bytes(count, j);
    count.add(v.transitions.size());
    for (const auto &r : v.reversals)
        bundle_detail::count_bytes(count, r);
    bundle_detail::count_bytes(count, v.result);
    bundle_detail::count_bytes(count, v.audit);
}

std::optional<Access::Plan> Access::plan(const ApplicationPlanKey &key_, bool current_only,
                                         bool owning_read) {
    auto h = header(key_.plan_ref);
    if (!h)
        return std::nullopt;
    std::optional<CapturedPlanRevision> r;
    if (selected())
        selected_max(key_.plan_ref, *h);
    else
        r = audit(key_.plan_ref, *h, key_.revision, owning_read);
    if (current_only && h->head != key_.revision)
        return Plan{{}, h->head};
    if (selected())
        r = selected_scalar(key_.plan_ref, key_.revision, *h);
    if (!r)
        return std::nullopt;
    if (selected()) {
        if (r->revision > h->head)
            fail(Reason::invalid_stored_data);
        parent_target(key_.plan_ref, *r);
    }
    body(key_.plan_ref, *r);
    return Plan{std::move(*r), h->head};
}

ApplicationEnvelope Access::envelope(const SqlRow &r, const EnvelopeEntries &e) {
    return {string(r, e.format_ref, true), bytes(string(r, e.document))};
}

ApplicationStateSnapshot Access::state(const std::string &token, bool metadata) {
    auto p = projection();
    const auto e = state_entries(p);
    const auto rows = one("subathon_app_states", p, "token=?", {bytes(token)}, true);
    const auto &r = *rows;
    ApplicationStateSnapshot s;
    s.token = string(r, e.token, true);
    if (s.token != token)
        fail(Reason::invalid_stored_data);
    s.envelope = envelope(r, e.envelope);
    s.configuration_ref = string(r, e.configuration_ref, true);
    s.timer = {static_cast<TimerLifecycle>(enumeration(r, e.lifecycle, 2)),
               static_cast<CountdownPhase>(enumeration(r, e.phase, 1)),
               integer(r, e.main_remaining_ms), integer(r, e.grace_remaining_ms),
               enumeration(r, e.awaiting_confirmation, 1) != 0};
    s.time_debt_ms = integer(r, e.time_debt_ms);
    const auto count = integer(r, e.balance_count);
    if (count < 0 || s.timer.main_remaining_ms < 0 || s.timer.grace_remaining_ms < 0 ||
        s.time_debt_ms < 0 ||
        (s.timer.phase == CountdownPhase::Grace &&
         (s.timer.main_remaining_ms != 0 || s.timer.awaiting_confirmation)) ||
        (s.timer.awaiting_confirmation &&
         (s.timer.lifecycle != TimerLifecycle::Active || s.timer.phase != CountdownPhase::Main ||
          s.timer.main_remaining_ms != 0)))
        fail(Reason::invalid_stored_data);
    config(s.configuration_ref);
    const auto actual_balances =
        execute({"SELECT count(*) FROM main.subathon_app_balances WHERE token=?", {bytes(token)}});
    if (actual_balances.size() != 1 || actual_balances.front().size() != 1 ||
        actual_balances.front().front().toLongLong() != count)
        fail(Reason::invalid_stored_data);
    if (!metadata && count > limits_.balances_per_state)
        fail(Reason::result_limit);
    qint64 seen = 0;
    qint64 previous_kind = 1;
    std::string previous;
    auto balances = projection();
    const auto b = balance_entries(balances, !(selected() && metadata));
    for (;;) {
        auto rows_ = execute(balances.select(
            "FROM main.subathon_app_balances WHERE token=? AND (balance_kind>? OR "
            "(balance_kind=? AND target_ref>?)) ORDER BY balance_kind,target_ref LIMIT 65",
            {bytes(token), previous_kind, previous_kind, bytes(previous)}));
        const auto n = std::min<qsizetype>(64, rows_.size());
        for (qsizetype i = 0; i < n; ++i) {
            const auto &v = rows_[i];
            shape(v, balances.size());
            if (string(v, b.token, true) != token)
                fail(Reason::invalid_stored_data);
            const auto kind = enumeration(v, b.kind, 3);
            if (kind < 2)
                fail(Reason::invalid_stored_data);
            auto target = string(v, b.target_ref, true);
            if (kind < previous_kind || (kind == previous_kind && bytes(target) <= bytes(previous)))
                fail(Reason::invalid_stored_data);
            previous_kind = kind;
            previous = target;
            if (seen == std::numeric_limits<qint64>::max())
                fail(Reason::invalid_stored_data);
            ++seen;
            if (!metadata)
                s.balances.push_back({static_cast<ApplicationBalanceKind>(kind), std::move(target),
                                      integer(v, *b.units)});
        }
        if (rows_.size() <= 64)
            break;
    }
    if (seen != count)
        fail(Reason::invalid_stored_data);
    return s;
}

std::optional<ApplicationStateSnapshot> Access::current() {
    auto p = projection();
    const auto singleton = p.scalar("singleton");
    const auto head_token = p.ref("token");
    GUARDED_SQL_EXPECT_COLUMNS(p, 0, app_head_columns);
    auto rows = execute(p.select("FROM main.subathon_app_head LIMIT 2"));
    if (rows.isEmpty()) {
        auto count = execute({"SELECT count(*) FROM main.subathon_app_states", {}});
        if (count.size() != 1 || count.front().size() != 1 ||
            count.front().front().toLongLong() != 0)
            fail(Reason::invalid_stored_data);
        return std::nullopt;
    }
    if (rows.size() != 1)
        fail(Reason::invalid_stored_data);
    shape(rows.front(), 2);
    if (integer(rows.front(), singleton) != 1)
        fail(Reason::invalid_stored_data);
    return state(string(rows.front(), head_token, true));
}

void Access::write(std::vector<SqlStatement> prepared) {
    wrote_ = true;
    for (const auto &step : prepared)
        (void)execute(step);
}

void Access::prepare_state(std::vector<SqlStatement> &out, const ApplicationStateSnapshot &s) {
    out.push_back(insertion("subathon_app_states", app_states_columns,
                            {bytes(s.token), bytes(s.envelope.format_ref), s.envelope.document,
                             bytes(s.configuration_ref), int(s.timer.lifecycle), int(s.timer.phase),
                             qint64(s.timer.main_remaining_ms), qint64(s.timer.grace_remaining_ms),
                             int(s.timer.awaiting_confirmation), qint64(s.time_debt_ms),
                             qint64(s.balances.size())}));
    for (const auto &v : s.balances)
        out.push_back(
            insertion("subathon_app_balances", app_balances_columns,
                      {bytes(s.token), int(v.kind), bytes(v.target_ref), qint64(v.units)}));
}

SqliteBundleInitialDisposition Access::initial(const ApplicationStateSnapshot &s) {
    auto old = current();
    if (old)
        return bundle_detail::same_state(*old, s) ? SqliteBundleInitialDisposition::already_present
                                                  : SqliteBundleInitialDisposition::conflict;
    config(s.configuration_ref);
    std::vector<SqlStatement> out;
    prepare_state(out, s);
    out.push_back(insertion("subathon_app_head", app_head_columns, {1, bytes(s.token)}));
    write(std::move(out));
    return SqliteBundleInitialDisposition::inserted;
}

ApplicationBundleInputResult Access::inputs(const ApplicationPlanKey &key_,
                                            ApplicationSubjectKind subject,
                                            const ApplicationStateSnapshot *preview_head,
                                            detail::ReviewReadCost *review_plan_cost) {
    const auto remaining = [&] {
        return detail::ContributionReviewWriterAccess::remaining(session_);
    };
    const auto before = review_plan_cost ? remaining() : detail::ReviewReadCost{};
    if (review_plan_cost) {
        // Budget the plan as an independent replay. A previous selector
        // may be redacted, stale or skipped and provide no shared reads.
        checked_arrival_.reset();
        checked_receipt_.reset();
    }
    auto p = plan(key_, true, owning_plan_read_);
    if (review_plan_cost)
        *review_plan_cost = before - remaining();
    if (!p)
        return {};
    if (p->head != key_.revision)
        return {SqliteBundleInputDisposition::stale_plan, std::nullopt};
    const auto &e = p->selected.captured.event;
    if ((subject == ApplicationSubjectKind::contribution) != bool(e.contribution_id))
        fail(Reason::source_mismatch);
    auto s = preview_head ? std::optional{*preview_head} : current();
    if (!s)
        fail(Reason::missing_state);
    ApplicationBundleInputs out{subject, key_, p->head, std::move(p->selected), std::move(*s), {}};
    if (e.contribution_id) {
        auto c = contribution_by_id(*e.contribution_id);
        if (!c)
            fail(Reason::missing_contribution);
        auto o = observation(c->original_receipt_id, false);
        if (!o || !anchor_matches(*c, o))
            fail(Reason::invalid_stored_data);
        out.current_contribution = ApplicationContributionInput{std::move(*c), std::move(*o)};
    }
    result_bytes(add_result_items(plan_items(out.selected_plan), out.current_state.balances.size()),
                 [&](auto &n) {
                     n.add(1 + 8);
                     bundle_detail::count_bytes(n, out.plan);
                     bundle_detail::count_bytes(n, out.selected_plan);
                     bundle_detail::count_bytes(n, out.current_state);
                     if (out.current_contribution)
                         bundle_detail::count_bytes(n, *out.current_contribution);
                 });
    return {SqliteBundleInputDisposition::ready, std::move(out)};
}

std::optional<Access::Fixed> Access::fixed(const ApplicationOperationKey &k, bool metadata) {
    auto op_p = projection();
    const auto oe = operation_entries(op_p);
    auto op = one("subathon_app_operations", op_p, operation_where(), operation_values(k));
    if (!op)
        return std::nullopt;
    const auto &r = *op;
    operation_key(r, oe.key, k);
    Fixed f;
    auto &v = f.record;
    auto &i = v.intent;
    i.operation = k;
    i.kind = static_cast<ApplicationOperationKind>(enumeration(r, oe.operation_kind, 1));
    i.subject_kind = static_cast<ApplicationSubjectKind>(enumeration(r, oe.subject_kind, 1));
    i.receipt_id = {id(r, oe.receipt_id, true)};
    if (!null(r, oe.contribution_id))
        i.contribution_id = ContributionId{id(r, oe.contribution_id)};
    if ((i.subject_kind == ApplicationSubjectKind::contribution) != bool(i.contribution_id))
        fail(Reason::invalid_stored_data);
    i.plan = {string(r, oe.plan_ref, true), id(r, oe.plan_revision, true)};
    i.expected_state_token = string(r, oe.head_token, true);
    const auto before = string(r, oe.before_token, true), after = string(r, oe.after_token, true);
    if (after == before || after == i.expected_state_token)
        fail(Reason::invalid_stored_data);
    v.advance_explanation = string(r, oe.advance_explanation);
    i.choices = envelope(r, oe.choices);
    i.reversal_ref = optional_string(r, oe.reversal_ref);
    if ((i.kind == ApplicationOperationKind::reversal) != bool(i.reversal_ref) ||
        (i.reversal_ref && i.reversal_ref->empty()))
        fail(Reason::invalid_stored_data);
    v.persisted_head = review_history_ && preceding_review_state_ &&
                               preceding_review_state_->token == i.expected_state_token
                           ? *preceding_review_state_
                           : state(i.expected_state_token, metadata);
    v.advanced_before =
        before == i.expected_state_token ? v.persisted_head : state(before, metadata);
    v.after = state(after, metadata);
    auto p = plan(i.plan);
    if (!p)
        fail(Reason::invalid_stored_data);
    f.source = std::move(*p);
    const auto &event = f.source.selected.captured.event;
    if (event.receipt_id != i.receipt_id || event.contribution_id != i.contribution_id)
        fail(Reason::invalid_stored_data);
    auto cs_p = projection();
    const auto cs_key = operation_key_entries(cs_p);
    const auto cs_id = cs_p.id("contribution_id");
    const auto cs_evidence = cs_p.scalar("payment_evidence");
    const auto cs_conditions = condition_entries(cs_p);
    const auto cs_after = cs_p.scalar("application_after");
    GUARDED_SQL_EXPECT_COLUMNS(cs_p, 0, app_contributions_columns);
    auto cs = one("subathon_app_contributions", cs_p, operation_where(), operation_values(k));
    if (bool(cs) != bool(i.contribution_id))
        fail(Reason::invalid_stored_data);
    if (cs) {
        operation_key(*cs, cs_key, k);
        if (id(*cs, cs_id) != i.contribution_id->value)
            fail(Reason::invalid_stored_data);
        ContributionState c{static_cast<PaymentEvidence>(enumeration(*cs, cs_evidence, 3)),
                            read_conditions(*cs, cs_conditions)};
        read_settlement("subathon_app_contribution_settlements", operation_where(),
                        operation_values(k), c.conditions);
        i.expected_contribution_state = c;
        v.contribution = ApplicationContributionSnapshot{
            *i.contribution_id, std::move(c),
            static_cast<ContributionApplication>(enumeration(*cs, cs_after, 1))};
        if (v.contribution->application_after !=
            (i.kind == ApplicationOperationKind::original
                 ? ContributionApplication::applied
                 : v.contribution->before.conditions.application))
            fail(Reason::invalid_stored_data);
        // The selected plan already verified this same contribution identity.
    }
    auto claim_p = projection();
    const auto claim_kind = claim_p.scalar("subject_kind");
    const auto claim_subject = claim_p.id("subject_id");
    const auto claim_key = operation_key_entries(claim_p);
    GUARDED_SQL_EXPECT_COLUMNS(claim_p, 0, app_claims_columns);
    auto claim = one("subathon_app_claims", claim_p, "operation_scope=? AND operation_ref=?",
                     operation_values(k));
    if (i.kind == ApplicationOperationKind::original) {
        if (!claim)
            fail(Reason::invalid_stored_data);
        if (enumeration(*claim, claim_kind, 1) != int(i.subject_kind) ||
            id(*claim, claim_subject, i.subject_kind == ApplicationSubjectKind::receipt) !=
                (i.contribution_id ? i.contribution_id->value : i.receipt_id.value) ||
            string(*claim, claim_key.scope, true) != k.operation_scope ||
            string(*claim, claim_key.ref, true) != k.operation_ref)
            fail(Reason::invalid_stored_data);
    } else if (claim)
        fail(Reason::invalid_stored_data);
    auto result_p = projection();
    const auto result_key = operation_key_entries(result_p);
    const auto result_envelope = envelope_entries(result_p);
    const std::array result_counts{result_p.scalar("effect_count"),
                                   result_p.scalar("component_count"), result_p.scalar("job_count"),
                                   result_p.scalar("transition_count"),
                                   result_p.scalar("reversal_count")};
    GUARDED_SQL_EXPECT_COLUMNS(result_p, 0, app_results_columns);
    auto result =
        one("subathon_app_results", result_p, operation_where(), operation_values(k), true);
    operation_key(*result, result_key, k);
    v.result = envelope(*result, result_envelope);
    for (size_t n = 0; n < result_counts.size(); ++n) {
        f.counts[n] = integer(*result, result_counts[n]);
        if (f.counts[n] < 0)
            fail(Reason::invalid_stored_data);
    }
    if (metadata && v.result.format_ref == terminal_partition::result_format) {
        v.persisted_head = state(i.expected_state_token);
        v.advanced_before = state(before);
        v.after = state(after);
        metadata = false;
    }
    auto audit_p = projection();
    const auto audit_key = operation_key_entries(audit_p);
    const auto actor_ref = audit_p.ref("actor_ref");
    const auto decision_ref = audit_p.ref("decision_ref");
    const auto reason = audit_p.value("reason");
    const auto audit_envelope = envelope_entries(audit_p);
    GUARDED_SQL_EXPECT_COLUMNS(audit_p, 0, app_audit_columns);
    auto audit_ = one("subathon_app_audit", audit_p, operation_where(), operation_values(k), true);
    operation_key(*audit_, audit_key, k);
    v.audit = {optional_string(*audit_, actor_ref), optional_string(*audit_, decision_ref),
               optional_string(*audit_, reason), envelope(*audit_, audit_envelope)};
    // A narrow source projection validates all state target identities without
    // materializing unrelated historical balance amounts.
    if (metadata) {
        if (v.persisted_head.configuration_ref != v.advanced_before.configuration_ref ||
            v.after.configuration_ref != v.advanced_before.configuration_ref ||
            v.persisted_head.envelope.format_ref != v.advanced_before.envelope.format_ref ||
            v.after.envelope.format_ref != v.advanced_before.envelope.format_ref)
            fail(Reason::invalid_stored_data);
        for (const auto &token : {v.persisted_head.token, v.after.token}) {
            auto mismatch =
                execute({"SELECT count(*) FROM (SELECT balance_kind,target_ref FROM "
                         "main.subathon_app_balances WHERE token=? EXCEPT SELECT "
                         "balance_kind,target_ref FROM main.subathon_app_balances WHERE token=?)",
                         {bytes(token), bytes(before)}});
            auto reverse =
                execute({"SELECT count(*) FROM (SELECT balance_kind,target_ref FROM "
                         "main.subathon_app_balances WHERE token=? EXCEPT SELECT "
                         "balance_kind,target_ref FROM main.subathon_app_balances WHERE token=?)",
                         {bytes(before), bytes(token)}});
            if (mismatch.front().front().toLongLong() != 0 ||
                reverse.front().front().toLongLong() != 0)
                fail(Reason::invalid_stored_data);
        }
    }
    return f;
}

terminal_partition::Mask Access::partition(const Fixed &f) {
    const auto &record = f.record;
    const auto &requests = f.source.selected.captured.requested_effects;
    const auto tagged = record.result.format_ref == terminal_partition::result_format;
    // Pre-v19 operations retain their original dense shape. On v19 no
    // terminal table row is valid without its app result's own mask.
    const bool catalog =
        terminal_catalog_ ? *terminal_catalog_ : terminal_partition::selected(session_);
    if (review_history_ || immutable_reads_)
        terminal_catalog_ = catalog;
    if (!catalog) {
        if (tagged)
            fail(Reason::invalid_stored_data);
        return {};
    }
    terminal_partition::Mask mask;
    if (tagged) {
        try {
            mask = terminal_partition::footer(record.result.document, requests.size());
        } catch (const terminal_partition::Invalid &) {
            fail(Reason::invalid_stored_data);
        }
        if (record.intent.kind != ApplicationOperationKind::original ||
            record.advanced_before.timer.lifecycle != TimerLifecycle::Finished ||
            record.after.timer.lifecycle != TimerLifecycle::Finished)
            fail(Reason::invalid_stored_data);
    }
    if (mask.terminals > size_t(limits_.effects_per_bundle))
        fail(Reason::result_limit);
    auto values = operation_values(record.intent.operation);
    values.append(qint64(mask.terminals + 1));
    auto terminal_p = projection();
    const auto terminal_plan = terminal_p.ref("plan_ref");
    const auto terminal_revision = terminal_p.id("plan_revision");
    const auto terminal_ordinal = terminal_p.scalar("request_ordinal");
    const auto terminal_disposition = terminal_p.scalar("disposition");
    const auto rows =
        execute(terminal_p.select("FROM main.subathon_review_terminal_requests WHERE " +
                                      operation_where() + " ORDER BY request_ordinal LIMIT ?",
                                  std::move(values)));
    if (size_t(rows.size()) != mask.terminals)
        fail(Reason::invalid_stored_data);
    qsizetype row_index = 0;
    for (qsizetype index = 0; index < mask.tags.size(); ++index) {
        const auto tag = mask.tags[index];
        const auto &request = requests[size_t(index)];
        if ((tag == 1) != (request.unit == RequestedUnit::milliseconds))
            fail(Reason::invalid_stored_data);
        if (!tag)
            continue;
        const auto &row = rows[row_index++];
        shape(row, 4);
        if (string(row, terminal_plan, true) != record.intent.plan.plan_ref ||
            id(row, terminal_revision, true) != record.intent.plan.revision ||
            integer(row, terminal_ordinal) != index + 1 ||
            integer(row, terminal_disposition) != tag)
            fail(Reason::invalid_stored_data);
    }
    return mask;
}

template <class F>
qint64 Access::ordinal_rows(const QString &table, const guarded_sql::Projection &p,
                            const OperationKeyEntries &key, guarded_sql::Scalar ordinal_entry,
                            const QString &ordinal_column, const ApplicationOperationKey &k, F fn,
                            bool sparse) {
    qint64 previous = 0;
    qint64 count = 0;
    for (;;) {
        auto values = operation_values(k);
        values.append(previous);
        auto rows =
            execute(p.select("FROM main." + table + " WHERE " + operation_where() + " AND " +
                                 ordinal_column + ">? ORDER BY " + ordinal_column + " LIMIT 65",
                             std::move(values)));
        const auto n = std::min<qsizetype>(64, rows.size());
        for (qsizetype x = 0; x < n; ++x) {
            const auto &r = rows[x];
            shape(r, p.size());
            operation_key(r, key, k);
            const auto ordinal = integer(r, ordinal_entry);
            if (ordinal <= previous || (!sparse && ordinal - previous != 1))
                fail(Reason::invalid_stored_data);
            previous = ordinal;
            ++count;
            fn(r);
        }
        if (rows.size() <= 64)
            break;
    }
    return count;
}

ApplicationEffect Access::effect(const SqlRow &r, const EffectEntries &x,
                                 const ApplicationPlanKey &p) {
    if (string(r, x.plan_ref, true) != p.plan_ref || id(r, x.plan_revision, true) != p.revision)
        fail(Reason::invalid_stored_data);
    const auto &d = *x.detail;
    ApplicationEffect e;
    e.request_ordinal = integer(r, x.request_ordinal);
    e.arithmetic_role = static_cast<AR>(enumeration(r, x.arithmetic_role, 2));
    e.unit = static_cast<RequestedUnit>(enumeration(r, x.unit, 2));
    e.exact_requested_units = exact(r, d.exact_numerator, d.exact_denominator);
    e.requested_units = integer(r, d.requested_units);
    e.rounding_residual = exact(r, d.residual_numerator, d.residual_denominator);
    if (!null(r, d.maximum_main_ms))
        e.maximum_main_ms = integer(r, d.maximum_main_ms);
    if (!null(r, d.deficit_policy))
        e.deficit_policy = static_cast<RefundDeficitPolicy>(enumeration(r, d.deficit_policy, 2));
    if (!null(r, d.deficit_disposition))
        e.deficit_disposition =
            static_cast<TimeReversalDisposition>(enumeration(r, d.deficit_disposition, 2));
    e.application_explanation = string(r, d.application_explanation);
    return e;
}

std::vector<ApplicationComponent> Access::components(const ApplicationOperationKey &k,
                                                     ApplicationEffect &e,
                                                     const ApplicationStateSnapshot &before,
                                                     bool full, bool complete_state) {
    auto values = operation_values(k);
    values.append(qint64(e.request_ordinal));
    auto cp = projection();
    const auto c_key = operation_key_entries(cp);
    const auto c_ordinal = cp.scalar("request_ordinal");
    const auto c_kind = cp.scalar("component_kind");
    std::optional<guarded_sql::Scalar> c_units;
    if (full)
        c_units = cp.scalar("units");
    const auto c_before = cp.ref("before_token");
    const auto c_target = cp.ref("target_ref");
    GUARDED_SQL_EXPECT_COLUMNS(cp, 0,
                               full ? app_components_columns
                                    : QStringList{"operation_scope", "operation_ref",
                                                  "request_ordinal", "component_kind",
                                                  "before_token", "target_ref"});
    auto rows = execute(cp.select("FROM main.subathon_app_components WHERE " + operation_where() +
                                      " AND request_ordinal=? ORDER BY component_kind LIMIT 4",
                                  std::move(values)));
    const std::vector<int> expected =
        e.arithmetic_role == AR::direct
            ? std::vector<int>{e.unit == RequestedUnit::micro_points ? 2 : 3}
        : e.arithmetic_role == AR::time_addition ? std::vector<int>{0, 1, 5}
                                                 : std::vector<int>{0, 1, 4};
    if (rows.size() != qsizetype(expected.size()))
        fail(Reason::invalid_stored_data);
    std::vector<ApplicationComponent> out;
    for (qsizetype n = 0; n < rows.size(); ++n) {
        const auto &r = rows[n];
        shape(r, cp.size());
        operation_key(r, c_key, k);
        if (integer(r, c_ordinal) != e.request_ordinal ||
            enumeration(r, c_kind, 5) != expected[size_t(n)] ||
            string(r, c_before, true) != before.token)
            fail(Reason::invalid_stored_data);
        ApplicationComponent c{static_cast<CK>(expected[size_t(n)]),
                               c_units ? integer(r, *c_units) : 0, optional_string(r, c_target)};
        if ((int(c.kind) == 2 || int(c.kind) == 3) != bool(c.target_ref) ||
            (c.target_ref && c.target_ref->empty()))
            fail(Reason::invalid_stored_data);
        if (c.target_ref && complete_state) {
            if (std::ranges::none_of(before.balances, [&](const auto &b) {
                    return int(b.kind) == int(c.kind) && b.target_ref == *c.target_ref;
                }))
                fail(Reason::invalid_stored_data);
        } else if (c.target_ref) {
            auto bp = projection();
            const auto b = balance_entries(bp, !(selected() && !full));
            auto target =
                one("subathon_app_balances", bp, "token=? AND balance_kind=? AND target_ref=?",
                    {bytes(before.token), int(c.kind), bytes(*c.target_ref)}, true);
            if (string(*target, b.token, true) != before.token ||
                enumeration(*target, b.kind, 3) != int(c.kind) ||
                string(*target, b.target_ref, true) != *c.target_ref)
                fail(Reason::invalid_stored_data);
        }
        out.push_back(std::move(c));
    }
    return out;
}

void Access::children(Fixed &f, std::optional<qint64> selected) {
    auto &v = f.record;
    const auto &k = v.intent.operation;
    const auto mask = partition(f);
    const bool full = !selected || mask.terminals;
    const auto &reqs = f.source.selected.captured.requested_effects;
    // Verify immutable counters against the entire selected scope BEFORE
    // returned-vector allocation; a corrupt understated count is not a cap.
    const std::array<QString, 5> child_tables{"subathon_app_effects", "subathon_app_components",
                                              "subathon_app_jobs", "subathon_app_transitions",
                                              "subathon_app_reversals"};
    QStringList counts;
    QList<QVariant> bindings;
    for (const auto &table : child_tables) {
        counts.append("(SELECT count(*) FROM main." + table + " WHERE " + operation_where() + ")");
        bindings.append(operation_values(k));
    }
    const auto actual = execute({"SELECT " + counts.join(','), std::move(bindings)});
    if (actual.size() != 1 || actual.front().size() != qsizetype(f.counts.size()))
        fail(Reason::invalid_stored_data);
    for (size_t n = 0; n < f.counts.size(); ++n)
        if (actual.front()[qsizetype(n)].toLongLong() != f.counts[n])
            fail(Reason::invalid_stored_data);
    if (full &&
        (f.counts[0] > limits_.effects_per_bundle || f.counts[2] > limits_.jobs_per_bundle ||
         f.counts[3] > limits_.transitions_per_bundle || f.counts[4] > limits_.links_per_bundle))
        fail(Reason::result_limit);
    qint64 component_count = 0;
    auto ep = projection();
    const auto ee = effect_entries(ep, full);
    auto count = ordinal_rows(
        "subathon_app_effects", ep, ee.key, ee.request_ordinal, "request_ordinal", k,
        [&](const SqlRow &r) {
            const auto pos = integer(r, ee.request_ordinal);
            if (string(r, ee.plan_ref, true) != v.intent.plan.plan_ref ||
                id(r, ee.plan_revision, true) != v.intent.plan.revision || pos < 1 ||
                size_t(pos) > reqs.size() || (mask.terminals && !mask.has_effect(size_t(pos))))
                fail(Reason::invalid_stored_data);
            ApplicationEffect e;
            e.request_ordinal = pos;
            e.arithmetic_role = static_cast<AR>(enumeration(r, ee.arithmetic_role, 2));
            e.unit = static_cast<RequestedUnit>(enumeration(r, ee.unit, 2));
            if ((e.arithmetic_role == AR::direct) == (e.unit == RequestedUnit::milliseconds))
                fail(Reason::invalid_stored_data);
            const bool take = full || *selected == pos;
            if (full) {
                e = effect(r, ee, v.intent.plan);
            } else if (take) {
                auto b = operation_values(k);
                b.append(pos);
                auto one_p = projection();
                const auto one_e = effect_entries(one_p, true);
                auto row = one("subathon_app_effects", one_p,
                               operation_where() + " AND request_ordinal=?", std::move(b), true);
                e = effect(*row, one_e, v.intent.plan);
            }
            e.components = components(k, e, v.advanced_before, take, full);
            if (e.components.size() >
                std::uintmax_t(std::numeric_limits<qint64>::max() - component_count))
                fail(Reason::invalid_stored_data);
            component_count += qint64(e.components.size());
            if (take) {
                const auto &q = reqs[size_t(pos - 1)];
                if (e.unit != q.unit || e.exact_requested_units != q.exact_requested_units ||
                    e.requested_units != q.requested_units)
                    fail(Reason::invalid_stored_data);
                for (const auto &c : e.components)
                    if (c.target_ref && *c.target_ref != q.target_ref)
                        fail(Reason::invalid_stored_data);
                v.effects.push_back(std::move(e));
            }
        },
        mask.terminals != 0);
    if (count != f.counts[0] || size_t(count) + mask.terminals != reqs.size() ||
        component_count != f.counts[1])
        fail(Reason::invalid_stored_data);
    auto jp = projection();
    const auto j_key = operation_key_entries(jp);
    const auto j_ordinal = jp.scalar("ordinal");
    const auto j_ref = jp.ref("job_ref");
    const auto j_source = jp.scalar("source_request_ordinal");
    const auto j_group = jp.ref("group_ref");
    const auto j_group_ordinal = jp.scalar("group_ordinal");
    std::optional<EnvelopeEntries> j_envelope;
    if (full)
        j_envelope = envelope_entries(jp);
    GUARDED_SQL_EXPECT_COLUMNS(jp, 0, full ? app_jobs_columns : app_jobs_columns.mid(0, 7));
    const auto jobs =
        ordinal_rows("subathon_app_jobs", jp, j_key, j_ordinal, "ordinal", k, [&](const SqlRow &r) {
            ApplicationJobIntent j;
            j.job_ref = string(r, j_ref, true);
            if (!null(r, j_source)) {
                auto n = integer(r, j_source);
                if (n < 1 || (mask.terminals ? !mask.has_effect(size_t(n)) : n > count))
                    fail(Reason::invalid_stored_data);
                j.source_request_ordinal = n;
            }
            if (null(r, j_group) != null(r, j_group_ordinal))
                fail(Reason::invalid_stored_data);
            if (!null(r, j_group)) {
                j.group_ref = string(r, j_group, true);
                j.group_ordinal = integer(r, j_group_ordinal);
                if (*j.group_ordinal < 1)
                    fail(Reason::invalid_stored_data);
                // Group order is checked by SQL ordinal count/min/max below, not an
                // unbounded materialization vector or a delivery policy.
            }
            if (full) {
                j.envelope = envelope(r, *j_envelope);
                v.jobs.push_back(std::move(j));
            }
        });
    if (jobs != f.counts[2])
        fail(Reason::invalid_stored_data);
    const auto grouped = execute(
        {"SELECT count(DISTINCT job_ref), (SELECT count(*) FROM ("
         "SELECT group_ref FROM main.subathon_app_jobs WHERE " +
             operation_where() +
             " AND group_ref IS NOT NULL GROUP BY group_ref HAVING min(group_ordinal)<>1 OR "
             "max(group_ordinal)<>count(*) OR count(DISTINCT group_ordinal)<>count(*))) "
             "FROM main.subathon_app_jobs WHERE " +
             operation_where(),
         operation_values(k) + operation_values(k)});
    if (grouped.size() != 1 || grouped.front().size() != 2 ||
        grouped.front()[0].toLongLong() != jobs || grouped.front()[1].toLongLong() != 0)
        fail(Reason::invalid_stored_data);
    auto tp = projection();
    const auto t_key = operation_key_entries(tp);
    const auto t_ordinal = tp.scalar("ordinal");
    const auto t_transition = tp.scalar("transition");
    GUARDED_SQL_EXPECT_COLUMNS(tp, 0, app_transitions_columns);
    auto transitions = ordinal_rows(
        "subathon_app_transitions", tp, t_key, t_ordinal, "ordinal", k, [&](const SqlRow &r) {
            auto t = static_cast<TimerTransition>(enumeration(r, t_transition, 5));
            if (full)
                v.transitions.push_back(t);
        });
    if (transitions != f.counts[3])
        fail(Reason::invalid_stored_data);
    const auto reverse_count =
        execute({"SELECT count(*) FROM main.subathon_app_reversals WHERE " + operation_where(),
                 operation_values(k)});
    if (reverse_count.size() != 1 || reverse_count.front().front().toLongLong() != f.counts[4] ||
        (v.intent.kind == ApplicationOperationKind::original && f.counts[4] != 0))
        fail(Reason::invalid_stored_data);
}

Access::Values Access::basis_values(const ApplicationOriginalComponent &o) {
    auto v = operation_values(o.operation);
    v.append(qint64(o.request_ordinal));
    v.append(int(o.component_kind));
    return v;
}

QString Access::basis_where() {
    return "original_scope=? AND original_operation=? AND original_request_ordinal=? AND "
           "original_component_kind=?";
}

ApplicationReversalOccurrence Access::occurrence(const SqlRow &r, const ReversalEntries &e,
                                                 const ApplicationOperationKey &k) {
    operation_key(r, e.key, k);
    ApplicationReversalOccurrence o;
    o.request_ordinal = integer(r, e.request_ordinal);
    o.original = {{string(r, e.original_scope, true), string(r, e.original_operation, true)},
                  integer(r, e.original_request_ordinal),
                  static_cast<CK>(enumeration(r, e.original_component_kind, 3))};
    o.basis_position = integer(r, e.basis_position);
    o.cumulative_fraction = exact(r, e.fraction_numerator, e.fraction_denominator);
    o.exact_entitlement = exact(r, e.entitlement_numerator, e.entitlement_denominator);
    o.rounding_residual = exact(r, e.residual_numerator, e.residual_denominator);
    o.previous_cumulative = integer(r, e.previous_cumulative);
    o.cumulative = integer(r, e.cumulative);
    o.requested_increment = integer(r, e.requested_increment);
    o.full_refund = enumeration(r, e.full_refund, 1) != 0;
    if (o.request_ordinal < 1 || o.original.request_ordinal < 1 ||
        o.original.component_kind == CK::debt_delta || o.basis_position < 1)
        fail(Reason::invalid_stored_data);
    return o;
}

void Access::reversal_algebra(const ApplicationReversalOccurrence &o, std::int64_t actual) {
    if (o.cumulative_fraction < 0 || o.cumulative_fraction > 1 || o.previous_cumulative < 0 ||
        o.cumulative < o.previous_cumulative || o.cumulative > actual ||
        o.exact_entitlement != Exact(actual) * o.cumulative_fraction ||
        o.rounding_residual != o.exact_entitlement - Exact(o.cumulative) ||
        Exact(o.requested_increment) != Exact(o.previous_cumulative) - Exact(o.cumulative) ||
        (o.full_refund && (o.cumulative_fraction != 1 || o.cumulative != actual)))
        fail(Reason::invalid_stored_data);
}

ApplicationReversalProgress Access::selected_progress(const ApplicationOriginalComponent &o,
                                                      std::int64_t actual) {
    auto hp = projection();
    const auto h = reversal_head_entries(hp);
    auto head = one("subathon_app_reversal_heads", hp, basis_where(), basis_values(o), true);
    if (string(*head, h.original_scope, true) != o.operation.operation_scope ||
        string(*head, h.original_operation, true) != o.operation.operation_ref ||
        integer(*head, h.original_request_ordinal) != o.request_ordinal ||
        enumeration(*head, h.original_component_kind, 3) != int(o.component_kind) ||
        integer(*head, h.basis_position) < 1 || integer(*head, h.cumulative) < 0 ||
        integer(*head, h.cumulative) > actual)
        fail(Reason::invalid_stored_data);
    ApplicationOperationKey key_{string(*head, h.last_scope, true),
                                 string(*head, h.last_operation, true)};
    auto bindings = operation_values(key_);
    bindings.append(integer(*head, h.last_request_ordinal));
    bindings.append(basis_values(o));
    auto rp = projection();
    const auto re = reversal_entries(rp);
    auto row =
        one("subathon_app_reversals", rp,
            operation_where() + " AND request_ordinal=? AND " + basis_where(), bindings, true);
    auto terminal = occurrence(*row, re, key_);
    if (terminal.basis_position != integer(*head, h.basis_position) ||
        terminal.cumulative != integer(*head, h.cumulative))
        fail(Reason::invalid_stored_data);
    reversal_algebra(terminal, actual);
    return {terminal.basis_position, terminal.cumulative, terminal.cumulative_fraction,
            terminal.full_refund,
            ApplicationReversalOccurrenceKey{key_, integer(*head, h.last_request_ordinal), o}};
}

void Access::selected_reversal_parent(const ApplicationReversalOccurrence &o, std::int64_t actual,
                                      const ApplicationReversalProgress &head) {
    if (o.basis_position > head.position || o.cumulative > head.cumulative ||
        (o.basis_position == head.position &&
         (o.cumulative != head.cumulative || o.cumulative_fraction != head.cumulative_fraction ||
          o.full_refund != head.full_refund)))
        fail(Reason::invalid_stored_data);
    if (o.basis_position == 1) {
        if (o.previous_cumulative != 0)
            fail(Reason::invalid_stored_data);
        return;
    }
    auto bindings = basis_values(o.original);
    bindings.append(qint64(o.basis_position - 1));
    auto rp = projection();
    const auto re = reversal_entries(rp);
    auto row =
        one("subathon_app_reversals", rp, basis_where() + " AND basis_position=?", bindings, true);
    ApplicationOperationKey key_{string(*row, re.key.scope, true), string(*row, re.key.ref, true)};
    auto previous = occurrence(*row, re, key_);
    if (previous.basis_position != o.basis_position - 1 ||
        previous.cumulative != o.previous_cumulative)
        fail(Reason::invalid_stored_data);
    reversal_algebra(previous, actual);
}

ApplicationReversalProgress Access::progress(const ApplicationOriginalComponent &o,
                                             std::int64_t actual) {
    if (selected())
        return selected_progress(o, actual);
    auto hp = projection();
    const auto he = reversal_head_entries(hp);
    auto h = one("subathon_app_reversal_heads", hp, basis_where(), basis_values(o));
    qint64 position = 0, cumulative = 0;
    std::optional<ApplicationReversalOccurrenceKey> last;
    auto lp = projection();
    const auto l_key = operation_key_entries(lp);
    const auto l_ordinal = lp.scalar("request_ordinal");
    const auto l_scope = lp.ref("original_scope");
    const auto l_operation = lp.ref("original_operation");
    const auto l_original_ordinal = lp.scalar("original_request_ordinal");
    const auto l_kind = lp.scalar("original_component_kind");
    const auto l_position = lp.scalar("basis_position");
    const auto l_previous = lp.scalar("previous_cumulative");
    const auto l_cumulative = lp.scalar("cumulative");
    for (;;) {
        auto b = basis_values(o);
        b.append(position);
        auto rows = execute(lp.select("FROM main.subathon_app_reversals WHERE " + basis_where() +
                                          " AND basis_position>? ORDER BY basis_position LIMIT 65",
                                      std::move(b)));
        for (qsizetype n = 0; n < std::min<qsizetype>(64, rows.size()); ++n) {
            const auto &r = rows[n];
            shape(r, lp.size());
            ApplicationOperationKey key_{string(r, l_key.scope, true), string(r, l_key.ref, true)};
            const auto ordinal = integer(r, l_ordinal);
            if (ordinal < 1 || string(r, l_scope, true) != o.operation.operation_scope ||
                string(r, l_operation, true) != o.operation.operation_ref ||
                integer(r, l_original_ordinal) != o.request_ordinal ||
                enumeration(r, l_kind, 3) != int(o.component_kind) ||
                position == std::numeric_limits<qint64>::max() ||
                integer(r, l_position) != position + 1 || integer(r, l_previous) != cumulative)
                fail(Reason::invalid_stored_data);
            const auto next = integer(r, l_cumulative);
            if (next < cumulative || next > actual)
                fail(Reason::invalid_stored_data);
            ++position;
            cumulative = next;
            last = ApplicationReversalOccurrenceKey{std::move(key_), ordinal, o};
        }
        if (rows.size() <= 64)
            break;
    }
    auto actual_occurrences =
        execute({"SELECT count(*) FROM main.subathon_app_reversals WHERE " + basis_where(),
                 basis_values(o)});
    if (actual_occurrences.size() != 1 ||
        actual_occurrences.front().front().toLongLong() != position)
        fail(Reason::invalid_stored_data);
    if (!h) {
        if (position)
            fail(Reason::invalid_stored_data);
        return {};
    }
    if (position == 0 || string(*h, he.original_scope, true) != o.operation.operation_scope ||
        string(*h, he.original_operation, true) != o.operation.operation_ref ||
        integer(*h, he.original_request_ordinal) != o.request_ordinal ||
        enumeration(*h, he.original_component_kind, 3) != int(o.component_kind) ||
        integer(*h, he.basis_position) != position || integer(*h, he.cumulative) != cumulative ||
        string(*h, he.last_scope, true) != last->operation.operation_scope ||
        string(*h, he.last_operation, true) != last->operation.operation_ref ||
        integer(*h, he.last_request_ordinal) != last->request_ordinal)
        fail(Reason::invalid_stored_data);
    auto b = operation_values(last->operation);
    b.append(qint64(last->request_ordinal));
    b.append(basis_values(o));
    auto rp = projection();
    const auto re = reversal_entries(rp);
    auto terminal =
        one("subathon_app_reversals", rp,
            operation_where() + " AND request_ordinal=? AND " + basis_where(), std::move(b), true);
    auto selected = occurrence(*terminal, re, last->operation);
    if (selected.basis_position != position || selected.cumulative != cumulative)
        fail(Reason::invalid_stored_data);
    reversal_algebra(selected, actual);
    return {position, cumulative, selected.cumulative_fraction, selected.full_refund,
            std::move(last)};
}

ApplicationReversalBasisResult Access::basis(const ApplicationOriginalComponent &o, bool account) {
    auto f = fixed(o.operation, true);
    if (!f)
        fail(Reason::missing_reference);
    if (f->record.intent.kind != ApplicationOperationKind::original)
        fail(Reason::source_mismatch);
    children(*f, o.request_ordinal);
    auto &record = f->record;
    if (record.result.format_ref == terminal_partition::result_format) {
        const PreparedApplicationBundle closure{record.intent,      record.advanced_before,
                                                record.after,       record.advance_explanation,
                                                record.effects,     record.jobs,
                                                record.transitions, {},
                                                record.result,      record.audit};
        validate_stored_bundle(closure);
        if (!head_relation(record.persisted_head, record.advanced_before,
                           record.advance_explanation))
            fail(Reason::invalid_stored_data);
    }
    return basis_from(*f, o, account);
}

ApplicationReversalBasisResult
Access::basis_from(const Fixed &f, const ApplicationOriginalComponent &o, bool account) {
    const auto &record = f.record;
    const auto effect_at =
        std::ranges::find(record.effects, o.request_ordinal, &ApplicationEffect::request_ordinal);
    if (effect_at == record.effects.end()) {
        if (record.result.format_ref == terminal_partition::result_format &&
            size_t(o.request_ordinal) <= f.source.selected.captured.requested_effects.size())
            return {};
        fail(Reason::missing_reference);
    }
    const auto &e = *effect_at;
    auto selected = std::find_if(e.components.begin(), e.components.end(),
                                 [&](const auto &v) { return v.kind == o.component_kind; });
    if (selected == e.components.end())
        fail(Reason::missing_reference);
    ApplicationReversalBasis out;
    out.original = o;
    out.subject_kind = f.record.intent.subject_kind;
    out.plan = f.record.intent.plan;
    out.selected_plan = f.source.selected;
    out.application_before_token = f.record.advanced_before.token;
    out.application_configuration_ref = f.record.advanced_before.configuration_ref;
    if (selected->target_ref) {
        auto bp = projection();
        const auto be = balance_entries(bp, true);
        auto row = one("subathon_app_balances", bp, "token=? AND balance_kind=? AND target_ref=?",
                       {bytes(out.application_before_token), int(selected->kind),
                        bytes(*selected->target_ref)},
                       true);
        out.target = ApplicationBalance{static_cast<ApplicationBalanceKind>(int(selected->kind)),
                                        *selected->target_ref, integer(*row, *be.units)};
    }
    // Validate the selected effect against its actual target; unrelated source
    // balances and sibling amounts are intentionally outside this projection.
    auto before = f.record.advanced_before;
    if (out.target)
        before.balances = {*out.target};
    try {
        bundle_detail::validate_effect(e, e.request_ordinal, before, limits_);
    } catch (const SqliteBundleInputFailure &x) {
        if (x.error() == SqliteBundleInputError::exact_component_limit)
            fail(Reason::result_limit);
        fail(Reason::invalid_stored_data);
    }
    if (f.record.intent.contribution_id) {
        auto cp = projection();
        cp.id("contribution_id");
        const auto original_receipt = cp.id("original_receipt_id");
        auto rows =
            one("subathon_contributions", cp, "contribution_id=?",
                {encode_plan_revision_uint64(f.record.intent.contribution_id->value)}, true);
        out.contribution_original_receipt_id = ReceiptId{id(*rows, original_receipt, true)};
    }
    const bool credit = selected->units >= 0 &&
                        ((o.component_kind == CK::main_delta &&
                          e.arithmetic_role == AR::time_addition && e.components[1].units == 0) ||
                         (o.component_kind == CK::score && e.arithmetic_role == AR::direct &&
                          e.unit == RequestedUnit::micro_points) ||
                         (o.component_kind == CK::whole_count && e.arithmetic_role == AR::direct &&
                          e.unit == RequestedUnit::whole_count));
    if (!credit)
        return {};
    out.actual_credit_units = selected->units;
    out.effect = e;
    out.progress = progress(o, out.actual_credit_units);
    if (account)
        result_bytes(add_result_items(add_result_items(plan_items(out.selected_plan),
                                                       out.effect.components.size()),
                                      size_t(bool(out.target))),
                     [&](auto &n) {
                         bundle_detail::count_bytes(n, out.original);
                         n.add(1 + 8);
                         bundle_detail::count_bytes(n, out.plan);
                         bundle_detail::count_bytes(n, out.selected_plan);
                         bundle_detail::count_bytes(n, out.effect);
                         if (out.target)
                             bundle_detail::count_bytes(n, *out.target);
                         bundle_detail::count_bytes(n, out.application_before_token);
                         bundle_detail::count_bytes(n, out.application_configuration_ref);
                         if (out.contribution_original_receipt_id)
                             n.add(8);
                         n.add(8 + 8 + 1);
                         bundle_detail::count_bytes(n, out.progress.cumulative_fraction);
                         if (out.progress.last) {
                             bundle_detail::count_bytes(n, out.progress.last->operation);
                             n.add(8);
                             bundle_detail::count_bytes(n, out.progress.last->original);
                         }
                     });
    return {SqliteBundleBasisDisposition::ready, std::move(out)};
}

std::optional<bundle_detail::GroupedTimeEffect>
Access::grouped_time(const ApplicationOperationKey &k) {
    if (!financial_sql::selected(session_))
        return {};
    auto p = projection();
    const auto time_ordinal = p.scalar("time_ordinal");
    const auto restored = p.scalar("restored");
    auto row = one("subathon_financial_refunds", p, operation_where(), operation_values(k));
    if (!row || null(*row, time_ordinal))
        return {};
    return bundle_detail::GroupedTimeEffect{integer(*row, time_ordinal), integer(*row, restored)};
}

bool Access::financial_basis(const ApplicationOriginalComponent &original) {
    auto p = projection();
    p.scalar("kind");
    return bool(
        one("subathon_financial_bases", p,
            "original_scope=? AND original_operation=? AND original_ordinal=? AND kind=?",
            {bytes(original.operation.operation_scope), bytes(original.operation.operation_ref),
             qint64(original.request_ordinal), int(original.component_kind)}));
}

void Access::validate_stored_bundle(const PreparedApplicationBundle &prepared,
                                    std::optional<bundle_detail::GroupedTimeEffect> grouped) {
    try {
        auto stored_limits = limits_;
        stored_limits.input_items = std::numeric_limits<qsizetype>::max() - 1;
        stored_limits.owned_bytes = std::numeric_limits<qsizetype>::max();
        bundle_detail::validate_bundle(prepared, stored_limits, grouped);
    } catch (const SqliteBundleInputFailure &e) {
        if (e.error() == SqliteBundleInputError::collection_limit ||
            e.error() == SqliteBundleInputError::exact_component_limit ||
            e.error() == SqliteBundleInputError::owned_byte_limit)
            fail(Reason::result_limit);
        fail(Reason::invalid_stored_data);
    }
}

std::optional<RecordedApplicationBundle> Access::lookup(const ApplicationOperationKey &k) {
    auto f = fixed(k, false);
    if (!f)
        return std::nullopt;
    complete_record(*f);
    return std::move(f->record);
}

void Access::complete_record(Fixed &f, const Fixed *checked_original) {
    children(f);
    auto &v = f.record;
    const auto &k = v.intent.operation;
    // Materialize current-operation links in the declared composite key order;
    // vector count is bounded independently from each basis's lifetime history.
    auto rp = projection();
    const auto re = reversal_entries(rp);
    auto rows = execute(rp.select("FROM main.subathon_app_reversals WHERE " + operation_where() +
                                      " ORDER BY "
                                      "request_ordinal,original_scope,original_operation,original_"
                                      "request_ordinal,original_component_kind LIMIT ?",
                                  [&] {
                                      auto x = operation_values(k);
                                      x.append(qint64(limits_.links_per_bundle + 1));
                                      return x;
                                  }()));
    if (rows.size() > limits_.links_per_bundle)
        fail(Reason::result_limit);
    for (const auto &r : rows) {
        shape(r, rp.size());
        auto o = occurrence(r, re, k);
        const bool same_original =
            checked_original &&
            checked_original->record.intent.kind == ApplicationOperationKind::original &&
            checked_original->record.intent.operation.operation_scope ==
                o.original.operation.operation_scope &&
            checked_original->record.intent.operation.operation_ref ==
                o.original.operation.operation_ref;
        auto source_ = same_original ? basis_from(*checked_original, o.original, false)
                                     : basis(o.original, false);
        if (!source_.basis)
            fail(Reason::invalid_stored_data);
        reversal_algebra(o, source_.basis->actual_credit_units);
        if (selected())
            selected_reversal_parent(o, source_.basis->actual_credit_units,
                                     source_.basis->progress);
        v.reversals.push_back(std::move(o));
    }
    if (qint64(v.reversals.size()) != f.counts[4])
        fail(Reason::invalid_stored_data);
    PreparedApplicationBundle prepared{v.intent,      v.advanced_before,
                                       v.after,       v.advance_explanation,
                                       v.effects,     v.jobs,
                                       v.transitions, {},
                                       v.result,      v.audit};
    for (const auto &o : v.reversals)
        prepared.reversals.push_back({o.request_ordinal, o.original, o.basis_position - 1,
                                      o.previous_cumulative, o.cumulative, o.requested_increment,
                                      o.cumulative_fraction, o.exact_entitlement,
                                      o.rounding_residual, o.full_refund});
    validate_stored_bundle(prepared, v.intent.kind == ApplicationOperationKind::reversal
                                         ? grouped_time(k)
                                         : std::nullopt);
    if (!head_relation(v.persisted_head, v.advanced_before, v.advance_explanation))
        fail(Reason::invalid_stored_data);
    size_t n = 0;
    for (const auto count : {v.persisted_head.balances.size(), v.advanced_before.balances.size(),
                             v.after.balances.size(), v.effects.size(), v.jobs.size(),
                             v.transitions.size(), v.reversals.size()})
        n = add_result_items(n, count);
    for (const auto &e : v.effects)
        n = add_result_items(n, e.components.size());
    result_bytes(n, [&](auto &count) { record_bytes(count, v); });
}

std::optional<ApplicationOriginalClaimMatch>
Access::original_claim(const ApplicationOriginalClaimSelector &selector) {
    const auto subject_id =
        selector.contribution_id ? selector.contribution_id->value : selector.receipt_id.value;
    auto cp = projection();
    const auto claim_kind = cp.scalar("subject_kind");
    const auto claim_subject = cp.id("subject_id");
    const auto claim_key = operation_key_entries(cp);
    const auto claim = one("subathon_app_claims", cp, "subject_kind=? AND subject_id=?",
                           {int(selector.subject_kind), encode_plan_revision_uint64(subject_id)});
    ApplicationOperationKey key;
    auto kind = SqliteOriginalClaimKind::subject;
    if (claim) {
        if (enumeration(*claim, claim_kind, 1) != int(selector.subject_kind) ||
            id(*claim, claim_subject, selector.subject_kind == ApplicationSubjectKind::receipt) !=
                subject_id)
            fail(Reason::invalid_stored_data);
        key = {string(*claim, claim_key.scope, true), string(*claim, claim_key.ref, true)};
    } else {
        auto sp = projection();
        const auto source_key = operation_key_entries(sp);
        const auto source_kind = sp.scalar("operation_kind");
        const auto source_receipt = sp.id("receipt_id");
        const auto source = one("subathon_app_operations", sp, "operation_kind=? AND receipt_id=?",
                                {int(ApplicationOperationKind::original),
                                 encode_plan_revision_uint64(selector.receipt_id.value)});
        if (!source)
            return std::nullopt;
        if (enumeration(*source, source_kind, 1) != int(ApplicationOperationKind::original) ||
            id(*source, source_receipt, true) != selector.receipt_id.value)
            fail(Reason::invalid_stored_data);
        key = {string(*source, source_key.scope, true), string(*source, source_key.ref, true)};
        kind = SqliteOriginalClaimKind::source;
    }
    // A selected corrupt/dangling subject must fail; it never falls through
    // to a different receipt's result. lookup validates the full old closure.
    auto existing = lookup(key);
    if (!existing || existing->intent.kind != ApplicationOperationKind::original)
        fail(Reason::invalid_stored_data);
    const auto &intent = existing->intent;
    if (kind == SqliteOriginalClaimKind::subject) {
        if (intent.subject_kind != selector.subject_kind ||
            intent.contribution_id != selector.contribution_id ||
            (selector.subject_kind == ApplicationSubjectKind::receipt &&
             intent.receipt_id != selector.receipt_id))
            fail(Reason::invalid_stored_data);
    } else if (intent.receipt_id != selector.receipt_id) {
        fail(Reason::invalid_stored_data);
    }
    // lookup already checked every returned vector item. This fixed wrapper
    // adds no item, but its discriminator adds exactly one owned byte.
    result_bytes(0, [&](auto &count) {
        record_bytes(count, *existing);
        count.add(1);
    });
    return ApplicationOriginalClaimMatch{kind, std::move(*existing)};
}

bool Access::head_relation(const ApplicationStateSnapshot &head,
                           const ApplicationStateSnapshot &before, const std::string &explanation) {
    if (head.token == before.token)
        return bundle_detail::same_state(head, before);
    if (explanation.empty() || head.configuration_ref != before.configuration_ref ||
        head.envelope.format_ref != before.envelope.format_ref ||
        head.time_debt_ms != before.time_debt_ms || head.balances.size() != before.balances.size())
        return false;
    for (size_t n = 0; n < head.balances.size(); ++n) {
        const auto &a = head.balances[n], &b = before.balances[n];
        if (a.kind != b.kind || a.target_ref != b.target_ref || a.units != b.units)
            return false;
    }
    return true;
}

ApplicationBundleStageResult Access::stage(const PreparedApplicationBundle &b, bool financial,
                                           std::optional<ClockFollow> *caller_follow) {
    const auto &i = b.intent;
    // C1046-L2: below v26 a non-default admission refuses before any read or write.
    if (i.expected_contribution_state)
        sqlite_row_values::require_settlement_carrier(
            session_, i.expected_contribution_state->conditions.settlement_admission);
    const auto typed_catalog = !financial && financial_sql::selected(session_);
    auto presence = projection();
    presence.ref("operation_ref");
    if (typed_catalog && (one("subathon_financial_resolutions", presence, operation_where(),
                              operation_values(i.operation)) ||
                          one("subathon_financial_refunds", presence, operation_where(),
                              operation_values(i.operation))))
        return {SD::operation_conflict, {}};
    if (auto old = lookup(i.operation)) {
        if (bundle_detail::same_intent(old->intent, i))
            return {SD::already_present, std::move(old)};
        return {SD::operation_conflict, {}};
    }
    auto key_p = projection();
    const auto key_e = operation_key_entries(key_p);
    const auto claim_result = [&](const SqlRow &row, SD outcome) {
        const ApplicationOperationKey k{string(row, key_e.scope, true),
                                        string(row, key_e.ref, true)};
        auto old = lookup(k);
        if (!old)
            fail(Reason::invalid_stored_data);
        return ApplicationBundleStageResult{outcome, std::move(old)};
    };
    if (i.kind == ApplicationOperationKind::original) {
        auto claim = one("subathon_app_claims", key_p, "subject_kind=? AND subject_id=?",
                         {int(i.subject_kind),
                          encode_plan_revision_uint64(i.contribution_id ? i.contribution_id->value
                                                                        : i.receipt_id.value)});
        if (claim)
            return claim_result(*claim, SD::subject_claimed);
    }
    auto receipt_claim = one("subathon_app_operations", key_p, "operation_kind=? AND receipt_id=?",
                             {int(i.kind), encode_plan_revision_uint64(i.receipt_id.value)});
    if (receipt_claim)
        return claim_result(*receipt_claim, SD::source_claimed);
    if (i.reversal_ref) {
        auto reversal =
            one("subathon_app_operations", key_p, "operation_scope=? AND reversal_ref=?",
                {bytes(i.operation.operation_scope), bytes(*i.reversal_ref)});
        if (reversal) {
            (void)claim_result(*reversal, SD::reversal_identity_conflict);
            return {SD::reversal_identity_conflict, {}};
        }
    }
    if (typed_catalog && std::any_of(b.reversals.begin(), b.reversals.end(), [&](const auto &link) {
            return financial_basis(link.original);
        }))
        return {SD::reversal_conflict, {}};
    auto head = current();
    if (!head)
        fail(Reason::missing_state);
    if (head->token != i.expected_state_token)
        return {SD::stale_state, {}};
    std::optional<ContributionRecord> current_contribution;
    if (i.contribution_id) {
        current_contribution = contribution_by_id(*i.contribution_id);
        if (!current_contribution)
            fail(Reason::missing_contribution);
        if (current_contribution->state != *i.expected_contribution_state)
            return {SD::stale_contribution, {}};
        if (i.kind == ApplicationOperationKind::original &&
            current_contribution->state.conditions.application == ContributionApplication::applied)
            return {SD::subject_unavailable, {}};
    }
    auto p = plan(i.plan, true);
    if (!p)
        fail(Reason::missing_plan);
    if (p->head != i.plan.revision)
        return {SD::stale_plan, {}};
    const auto &event = p->selected.captured.event;
    if (event.receipt_id != i.receipt_id || event.contribution_id != i.contribution_id ||
        ((i.subject_kind == ApplicationSubjectKind::contribution) != bool(event.contribution_id)))
        fail(Reason::source_mismatch);
    for (const auto &token : {b.advanced_before.token, b.after.token})
        if (token != head->token || token == b.after.token) {
            auto token_p = projection();
            token_p.ref("token");
            auto row = one("subathon_app_states", token_p, "token=?", {bytes(token)});
            if (row) {
                (void)state(token);
                return {SD::state_token_conflict, {}};
            }
        }
    if (!head_relation(*head, b.advanced_before, b.advance_explanation))
        fail(Reason::source_mismatch);
    const auto &requests = p->selected.captured.requested_effects;
    terminal_partition::Mask mask;
    if (b.result.format_ref == terminal_partition::result_format) {
        if (!terminal_partition::selected(session_))
            fail(Reason::source_mismatch);
        mask = terminal_partition::match_result(b);
        if (size_t(mask.tags.size()) != requests.size())
            fail(Reason::source_mismatch);
        for (qsizetype n = 0; n < mask.tags.size(); ++n)
            if ((mask.tags[n] == 1) != (requests[size_t(n)].unit == RequestedUnit::milliseconds))
                fail(Reason::source_mismatch);
    } else if (requests.size() != b.effects.size()) {
        fail(Reason::source_mismatch);
    }
    for (const auto &e : b.effects) {
        const auto &q = requests[size_t(e.request_ordinal - 1)];
        if (q.unit != e.unit || q.exact_requested_units != e.exact_requested_units ||
            q.requested_units != e.requested_units)
            fail(Reason::source_mismatch);
        for (const auto &c : e.components)
            if (c.target_ref && *c.target_ref != q.target_ref)
                fail(Reason::source_mismatch);
    }
    std::map<std::tuple<std::string, std::string, qint64, int>, ApplicationReversalProgress>
        proposed;
    std::vector<ApplicationReversalOccurrence> occurrences;
    occurrences.reserve(b.reversals.size());
    for (const auto &link : b.reversals) {
        const auto key_ = std::make_tuple(
            link.original.operation.operation_scope, link.original.operation.operation_ref,
            qint64(link.original.request_ordinal), int(link.original.component_kind));
        auto source_ = basis(link.original, false);
        if (!source_.basis)
            return {SD::reversal_conflict, {}};
        const auto &source = *source_.basis;
        auto [it, inserted] = proposed.try_emplace(key_, source.progress);
        (void)inserted;
        auto &previous = it->second;
        if (previous.position != link.expected_prior_position ||
            previous.cumulative != link.expected_prior_cumulative)
            return {SD::stale_reversal, {}};
        if (link.cumulative_fraction < previous.cumulative_fraction || link.cumulative < 0 ||
            link.cumulative > source.actual_credit_units ||
            link.exact_entitlement !=
                Exact(source.actual_credit_units) * link.cumulative_fraction ||
            (link.full_refund &&
             (link.cumulative_fraction != 1 || link.cumulative != source.actual_credit_units)))
            return {SD::reversal_conflict, {}};
        const auto &e = b.effects[size_t(link.request_ordinal - 1)];
        if (e.unit != source.effect.unit)
            return {SD::reversal_conflict, {}};
        if (source.target) {
            const auto &request = requests[size_t(link.request_ordinal - 1)];
            if (request.target_ref != source.target->target_ref)
                return {SD::reversal_conflict, {}};
        }
        if (previous.position == std::numeric_limits<qint64>::max())
            fail(Reason::sequence_exhausted);
        occurrences.push_back({link.request_ordinal, link.original, previous.position + 1,
                               previous.cumulative, link.cumulative, link.requested_increment,
                               link.cumulative_fraction, link.exact_entitlement,
                               link.rounding_residual, link.full_refund});
        previous = {
            previous.position + 1, link.cumulative, link.cumulative_fraction, link.full_refund,
            ApplicationReversalOccurrenceKey{i.operation, link.request_ordinal, link.original}};
    }
    // The governed checkpoint basis is selected and checked before any write. The financial
    // acceptance follows too (#949 H2); it completes the follow through `caller_follow`.
    auto follow = clock_follow_basis(*this, *head, b);
    // Every statement, binding and returned disposition is allocated before
    // writing; the outer guard still covers allocations inside the real writer.
    std::vector<SqlStatement> out;
    if (b.advanced_before.token != head->token)
        prepare_state(out, b.advanced_before);
    prepare_state(out, b.after);
    out.push_back(insertion(
        "subathon_app_operations", app_operations_columns,
        {bytes(i.operation.operation_scope), bytes(i.operation.operation_ref), int(i.kind),
         int(i.subject_kind), encode_plan_revision_uint64(i.receipt_id.value),
         i.contribution_id ? QVariant(encode_plan_revision_uint64(i.contribution_id->value))
                           : QVariant{},
         bytes(i.plan.plan_ref), encode_plan_revision_uint64(i.plan.revision), bytes(head->token),
         bytes(b.advanced_before.token), bytes(b.after.token), bytes(b.advance_explanation),
         bytes(i.choices.format_ref), i.choices.document,
         i.reversal_ref ? QVariant(bytes(*i.reversal_ref)) : QVariant{}}));
    if (i.contribution_id) {
        auto values = operation_values(i.operation);
        values.append(encode_plan_revision_uint64(i.contribution_id->value));
        values.append(int(i.expected_contribution_state->payment_evidence));
        values.append(condition_values(i.expected_contribution_state->conditions));
        values.append(int(i.kind == ApplicationOperationKind::original
                              ? ContributionApplication::applied
                              : i.expected_contribution_state->conditions.application));
        out.push_back(
            insertion("subathon_app_contributions", app_contributions_columns, std::move(values)));
        if (const auto &a = i.expected_contribution_state->conditions.settlement_admission;
            !sqlite_row_values::default_settlement(a))
            out.push_back(sqlite_row_values::settlement_insertion("subathon_app_contribution_settlements",
                                               {"operation_scope", "operation_ref"},
                                               operation_values(i.operation), a));
    }
    if (i.kind == ApplicationOperationKind::original)
        out.push_back(
            insertion("subathon_app_claims", app_claims_columns,
                      {int(i.subject_kind),
                       encode_plan_revision_uint64(i.contribution_id ? i.contribution_id->value
                                                                     : i.receipt_id.value),
                       bytes(i.operation.operation_scope), bytes(i.operation.operation_ref)}));
    for (qsizetype n = 0; n < mask.tags.size(); ++n) {
        if (const auto tag = mask.tags[n]; tag != 0)
            out.push_back(
                insertion("subathon_review_terminal_requests",
                          {"operation_scope", "operation_ref", "plan_ref", "plan_revision",
                           "request_ordinal", "disposition"},
                          {bytes(i.operation.operation_scope), bytes(i.operation.operation_ref),
                           bytes(i.plan.plan_ref), encode_plan_revision_uint64(i.plan.revision),
                           qint64(n + 1), int(tag)}));
    }
    qint64 component_count = 0;
    for (const auto &e : b.effects) {
        auto a = encode_plan_exact(e.exact_requested_units, limits_.component_bytes),
             r = encode_plan_exact(e.rounding_residual, limits_.component_bytes);
        auto values = operation_values(i.operation);
        values.append({qint64(e.request_ordinal), bytes(i.plan.plan_ref),
                       encode_plan_revision_uint64(i.plan.revision), int(e.arithmetic_role),
                       int(e.unit), a.numerator, a.denominator, qint64(e.requested_units),
                       r.numerator, r.denominator,
                       e.maximum_main_ms ? QVariant(qint64(*e.maximum_main_ms)) : QVariant{},
                       e.deficit_policy ? QVariant(int(*e.deficit_policy)) : QVariant{},
                       e.deficit_disposition ? QVariant(int(*e.deficit_disposition)) : QVariant{},
                       bytes(e.application_explanation)});
        out.push_back(insertion("subathon_app_effects", app_effects_columns, std::move(values)));
        for (const auto &c : e.components) {
            auto val = operation_values(i.operation);
            val.append({qint64(e.request_ordinal), int(c.kind), qint64(c.units),
                        bytes(b.advanced_before.token),
                        c.target_ref ? QVariant(bytes(*c.target_ref)) : QVariant{}});
            out.push_back(
                insertion("subathon_app_components", app_components_columns, std::move(val)));
            ++component_count;
        }
    }
    qint64 ordinal = 0;
    for (const auto &t : b.transitions) {
        auto v = operation_values(i.operation);
        v.append({++ordinal, int(t)});
        out.push_back(insertion("subathon_app_transitions", app_transitions_columns, std::move(v)));
    }
    if (i.kind == ApplicationOperationKind::original && i.contribution_id)
        out.push_back(
            {"UPDATE main.subathon_contributions SET application=1 WHERE contribution_id=?",
             {encode_plan_revision_uint64(i.contribution_id->value)}});
    ordinal = 0;
    for (const auto &j : b.jobs) {
        auto v = operation_values(i.operation);
        v.append(
            {++ordinal, bytes(j.job_ref),
             j.source_request_ordinal ? QVariant(qint64(*j.source_request_ordinal)) : QVariant{},
             j.group_ref ? QVariant(bytes(*j.group_ref)) : QVariant{},
             j.group_ordinal ? QVariant(qint64(*j.group_ordinal)) : QVariant{},
             bytes(j.envelope.format_ref), j.envelope.document});
        out.push_back(insertion("subathon_app_jobs", app_jobs_columns, std::move(v)));
    }
    {
        auto v = operation_values(i.operation);
        v.append({bytes(b.result.format_ref), b.result.document, qint64(b.effects.size()),
                  component_count, qint64(b.jobs.size()), qint64(b.transitions.size()),
                  qint64(b.reversals.size())});
        out.push_back(insertion("subathon_app_results", app_results_columns, std::move(v)));
    }
    {
        auto v = operation_values(i.operation);
        v.append({b.audit.actor_ref ? QVariant(bytes(*b.audit.actor_ref)) : QVariant{},
                  b.audit.decision_ref ? QVariant(bytes(*b.audit.decision_ref)) : QVariant{},
                  b.audit.reason ? QVariant(bytes(*b.audit.reason)) : QVariant{},
                  bytes(b.audit.envelope.format_ref), b.audit.envelope.document});
        out.push_back(insertion("subathon_app_audit", app_audit_columns, std::move(v)));
    }
    for (const auto &o : occurrences) {
        auto f = encode_plan_exact(o.cumulative_fraction, limits_.component_bytes),
             e = encode_plan_exact(o.exact_entitlement, limits_.component_bytes),
             r = encode_plan_exact(o.rounding_residual, limits_.component_bytes);
        auto v = operation_values(i.operation);
        v.append(qint64(o.request_ordinal));
        v.append(basis_values(o.original));
        v.append({qint64(o.basis_position), f.numerator, f.denominator, e.numerator, e.denominator,
                  r.numerator, r.denominator, qint64(o.previous_cumulative), qint64(o.cumulative),
                  qint64(o.requested_increment), int(o.full_refund)});
        out.push_back(insertion("subathon_app_reversals", app_reversals_columns, std::move(v)));
    }
    for (const auto &[key_, value] : proposed) {
        auto v = Values{bytes(std::get<0>(key_)),
                        bytes(std::get<1>(key_)),
                        std::get<2>(key_),
                        std::get<3>(key_),
                        qint64(value.position),
                        qint64(value.cumulative),
                        bytes(i.operation.operation_scope),
                        bytes(i.operation.operation_ref),
                        qint64(value.last->request_ordinal)};
        auto sql =
            insertion("subathon_app_reversal_heads", app_reversal_heads_columns, std::move(v));
        sql.sql += " ON "
                   "CONFLICT(original_scope,original_operation,original_request_ordinal,"
                   "original_component_kind) DO UPDATE SET "
                   "basis_position=excluded.basis_position,cumulative=excluded.cumulative,last_"
                   "scope=excluded.last_scope,last_operation=excluded.last_operation,last_"
                   "request_ordinal=excluded.last_request_ordinal";
        out.push_back(std::move(sql));
    }
    out.push_back({"UPDATE main.subathon_app_head SET token=? WHERE singleton=1 AND token=?",
                   {bytes(b.after.token), bytes(head->token)}});
    const SqlStatement changed_query{"SELECT changes()", {}};
    write(std::move(out));
    if (follow) {
        if (caller_follow)
            *caller_follow = std::move(follow);
        else
            (void)clock_follow(*this, *follow, b);
        return {SD::staged, {}};
    }
    auto changed = execute(changed_query);
    if (changed.size() != 1 || changed.front().size() != 1 ||
        changed.front().front().toLongLong() != 1)
        fail(Reason::invalid_stored_data);
    return {SD::staged, {}};
}
} // namespace bundle_access
} // namespace subathon::server
