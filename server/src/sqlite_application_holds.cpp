// SPDX-License-Identifier: GPL-3.0-or-later
#include "contribution_review_hold_history.hpp"
#include "sqlite_application_bundle_access_p.hpp"
#include "sqlite_application_hold_values.hpp"
#include "sqlite_financial_hold_access.hpp"
#include "sqlite_selected_metadata_p.hpp"
#include <subathon/server/sqlite_application_holds.hpp>

namespace subathon::server {
using namespace bundle_access;
namespace {
using HR = SqliteHoldStorageReason;
using HD = SqliteHoldMutationDisposition;
using HS = ApplicationHoldState;
using HM = ApplicationHoldMutationKind;
using HC = ApplicationHoldCauseKind;
using HV = ApplicationHoldVersion;
const QStringList hold_mutations_columns{"mutation_ref",
                                         "mutation_kind",
                                         "subject_kind",
                                         "subject_id",
                                         "expected_count",
                                         "entry_count",
                                         "actor_ref",
                                         "decision_ref",
                                         "reason",
                                         "options_format_ref",
                                         "options_document",
                                         "application_link_kind",
                                         "application_scope",
                                         "application_ref",
                                         "application_receipt_id",
                                         "application_plan_ref",
                                         "application_plan_revision",
                                         "held_hold_ref",
                                         "held_version_ref",
                                         "held_request_ordinal",
                                         "held_component_kind",
                                         "remaining_units"};
const QStringList hold_causes_columns{"hold_ref",
                                      "subject_kind",
                                      "subject_id",
                                      "contribution_id",
                                      "source_receipt_id",
                                      "event_ref",
                                      "parent_event_ref",
                                      "root_event_ref",
                                      "configuration_ref",
                                      "arrival_context_ref",
                                      "command_scope",
                                      "command_ref",
                                      "command_format_ref",
                                      "command_document",
                                      "cause_kind",
                                      "supersedes_hold_ref",
                                      "first_detection_ref",
                                      "plan_evidence_kind",
                                      "plan_ref",
                                      "plan_revision",
                                      "extent",
                                      "stopped_for",
                                      "failed_capture_format_ref",
                                      "failed_capture_document",
                                      "occurrence_count",
                                      "failure_stage",
                                      "failing_ordinal",
                                      "failing_target_ref",
                                      "failure_numerator",
                                      "failure_denominator",
                                      "failure_format_ref",
                                      "failure_document",
                                      "timer_request_ordinal",
                                      "timer_component_kind",
                                      "timer_request_units",
                                      "deficit_policy",
                                      "deficit_disposition",
                                      "unapplied_units",
                                      "composition",
                                      "composition_format_ref",
                                      "composition_document",
                                      "missing_policy_reason",
                                      "associated_scope",
                                      "associated_ref",
                                      "associated_request_ordinal"};
const QStringList hold_cause_observations_columns{
    "hold_ref",  "persisted_state_token", "format_ref",
    "document",  "policy_revision_ref",   "permission_revision_ref",
    "actor_ref", "decision_ref",          "observed_utc_ms",
    "elapsed_ms"};
const QStringList hold_occurrences_columns{
    "hold_ref",   "ordinal", "action_ref",          "action_version_ref",    "rule_ref",
    "target_ref", "unit",    "attempted_numerator", "attempted_denominator", "finalized_units",
    "explanation"};
const QStringList hold_detections_columns{"mutation_ref",         "hold_ref",
                                          "expected_version_ref", "proposed_version_ref",
                                          "audit_format_ref",     "audit_document"};
const QStringList hold_detection_observations_columns{
    "mutation_ref", "persisted_state_token", "format_ref",
    "document",     "policy_revision_ref",   "permission_revision_ref",
    "actor_ref",    "decision_ref",          "observed_utc_ms",
    "elapsed_ms"};
const QStringList hold_versions_columns{"hold_ref",
                                        "version_ref",
                                        "position",
                                        "parent_version_ref",
                                        "state",
                                        "mutation_ref",
                                        "replacement_hold_ref",
                                        "replacement_detection_ref"};
const QStringList hold_heads_columns{"hold_ref", "version_ref", "version_count"};
const QStringList hold_resolution_expected_columns{"mutation_ref", "hold_ref", "version_ref"};
const QStringList hold_resolution_entries_columns{
    "mutation_ref",         "hold_ref",
    "expected_version_ref", "proposed_version_ref",
    "decision_format_ref",  "decision_document",
    "replacement_hold_ref", "replacement_detection_ref"};
// STORAGE-025 C1 entries of the hold column lists; kinds come from their decoders.
struct VersionEntries {
    guarded_sql::Ref hold_ref, version_ref;
    guarded_sql::Scalar position;
    guarded_sql::Ref parent_version_ref;
    guarded_sql::Scalar state;
    guarded_sql::Ref mutation_ref, replacement_hold_ref, replacement_detection_ref;
};
VersionEntries version_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    VersionEntries e;
    e.hold_ref = p.ref("hold_ref");
    e.version_ref = p.ref("version_ref");
    e.position = p.scalar("position");
    e.parent_version_ref = p.ref("parent_version_ref");
    e.state = p.scalar("state");
    e.mutation_ref = p.ref("mutation_ref");
    e.replacement_hold_ref = p.ref("replacement_hold_ref");
    e.replacement_detection_ref = p.ref("replacement_detection_ref");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, hold_versions_columns);
    return e;
}
struct ObservationEntries {
    guarded_sql::Ref key, persisted_state_token;
    EnvelopeEntries envelope;
    guarded_sql::Ref policy_revision_ref, permission_revision_ref, actor_ref, decision_ref;
    guarded_sql::Scalar observed_utc_ms, elapsed_ms;
};
ObservationEntries observation_entries(guarded_sql::Projection &p, const QString &key) {
    [[maybe_unused]] const auto from = p.size();
    ObservationEntries e;
    e.key = p.ref(key);
    e.persisted_state_token = p.ref("persisted_state_token");
    e.envelope = envelope_entries(p);
    e.policy_revision_ref = p.ref("policy_revision_ref");
    e.permission_revision_ref = p.ref("permission_revision_ref");
    e.actor_ref = p.ref("actor_ref");
    e.decision_ref = p.ref("decision_ref");
    e.observed_utc_ms = p.scalar("observed_utc_ms");
    e.elapsed_ms = p.scalar("elapsed_ms");
    GUARDED_SQL_EXPECT_COLUMNS(p, from,
                               key == "hold_ref" ? hold_cause_observations_columns
                                                 : hold_detection_observations_columns);
    return e;
}
struct MutationEntries {
    guarded_sql::Ref mutation_ref;
    guarded_sql::Scalar mutation_kind, subject_kind;
    guarded_sql::Id subject_id;
    guarded_sql::Scalar expected_count, entry_count;
    guarded_sql::Ref actor_ref, decision_ref;
    guarded_sql::Value reason;
    EnvelopeEntries options;
    guarded_sql::Scalar application_link_kind;
    guarded_sql::Ref application_scope, application_ref;
    guarded_sql::Id application_receipt_id;
    guarded_sql::Ref application_plan_ref;
    guarded_sql::Id application_plan_revision;
    guarded_sql::Ref held_hold_ref, held_version_ref;
    guarded_sql::Scalar held_request_ordinal, held_component_kind, remaining_units;
};
MutationEntries mutation_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    MutationEntries e;
    e.mutation_ref = p.ref("mutation_ref");
    e.mutation_kind = p.scalar("mutation_kind");
    e.subject_kind = p.scalar("subject_kind");
    e.subject_id = p.id("subject_id");
    e.expected_count = p.scalar("expected_count");
    e.entry_count = p.scalar("entry_count");
    e.actor_ref = p.ref("actor_ref");
    e.decision_ref = p.ref("decision_ref");
    e.reason = p.value("reason");
    e.options = envelope_entries(p, "options_");
    e.application_link_kind = p.scalar("application_link_kind");
    e.application_scope = p.ref("application_scope");
    e.application_ref = p.ref("application_ref");
    e.application_receipt_id = p.id("application_receipt_id");
    e.application_plan_ref = p.ref("application_plan_ref");
    e.application_plan_revision = p.id("application_plan_revision");
    e.held_hold_ref = p.ref("held_hold_ref");
    e.held_version_ref = p.ref("held_version_ref");
    e.held_request_ordinal = p.scalar("held_request_ordinal");
    e.held_component_kind = p.scalar("held_component_kind");
    e.remaining_units = p.scalar("remaining_units");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, hold_mutations_columns);
    return e;
}
struct CauseEntries {
    guarded_sql::Ref hold_ref;
    guarded_sql::Scalar subject_kind;
    guarded_sql::Id subject_id, contribution_id, source_receipt_id;
    guarded_sql::Ref event_ref, parent_event_ref, root_event_ref, configuration_ref,
        arrival_context_ref, command_scope, command_ref;
    EnvelopeEntries command;
    guarded_sql::Scalar cause_kind;
    guarded_sql::Ref supersedes_hold_ref, first_detection_ref;
    guarded_sql::Scalar plan_evidence_kind;
    guarded_sql::Ref plan_ref;
    guarded_sql::Id plan_revision;
    guarded_sql::Scalar extent, stopped_for;
    EnvelopeEntries failed_capture;
    guarded_sql::Scalar occurrence_count, failure_stage, failing_ordinal;
    guarded_sql::Ref failing_target_ref;
    guarded_sql::Component failure_numerator, failure_denominator;
    EnvelopeEntries failure;
    guarded_sql::Scalar timer_request_ordinal, timer_component_kind, timer_request_units,
        deficit_policy, deficit_disposition, unapplied_units, composition;
    EnvelopeEntries composition_decision;
    guarded_sql::Value missing_policy_reason;
    guarded_sql::Ref associated_scope, associated_ref;
    guarded_sql::Scalar associated_request_ordinal;
};
CauseEntries cause_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    CauseEntries e;
    e.hold_ref = p.ref("hold_ref");
    e.subject_kind = p.scalar("subject_kind");
    e.subject_id = p.id("subject_id");
    e.contribution_id = p.id("contribution_id");
    e.source_receipt_id = p.id("source_receipt_id");
    e.event_ref = p.ref("event_ref");
    e.parent_event_ref = p.ref("parent_event_ref");
    e.root_event_ref = p.ref("root_event_ref");
    e.configuration_ref = p.ref("configuration_ref");
    e.arrival_context_ref = p.ref("arrival_context_ref");
    e.command_scope = p.ref("command_scope");
    e.command_ref = p.ref("command_ref");
    e.command = envelope_entries(p, "command_");
    e.cause_kind = p.scalar("cause_kind");
    e.supersedes_hold_ref = p.ref("supersedes_hold_ref");
    e.first_detection_ref = p.ref("first_detection_ref");
    e.plan_evidence_kind = p.scalar("plan_evidence_kind");
    e.plan_ref = p.ref("plan_ref");
    e.plan_revision = p.id("plan_revision");
    e.extent = p.scalar("extent");
    e.stopped_for = p.scalar("stopped_for");
    e.failed_capture = envelope_entries(p, "failed_capture_");
    e.occurrence_count = p.scalar("occurrence_count");
    e.failure_stage = p.scalar("failure_stage");
    e.failing_ordinal = p.scalar("failing_ordinal");
    e.failing_target_ref = p.ref("failing_target_ref");
    e.failure_numerator = p.component("failure_numerator");
    e.failure_denominator = p.component("failure_denominator");
    e.failure = envelope_entries(p, "failure_");
    e.timer_request_ordinal = p.scalar("timer_request_ordinal");
    e.timer_component_kind = p.scalar("timer_component_kind");
    e.timer_request_units = p.scalar("timer_request_units");
    e.deficit_policy = p.scalar("deficit_policy");
    e.deficit_disposition = p.scalar("deficit_disposition");
    e.unapplied_units = p.scalar("unapplied_units");
    e.composition = p.scalar("composition");
    e.composition_decision = envelope_entries(p, "composition_");
    e.missing_policy_reason = p.value("missing_policy_reason");
    e.associated_scope = p.ref("associated_scope");
    e.associated_ref = p.ref("associated_ref");
    e.associated_request_ordinal = p.scalar("associated_request_ordinal");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, hold_causes_columns);
    return e;
}
struct OccurrenceEntries {
    guarded_sql::Ref hold_ref;
    guarded_sql::Scalar ordinal;
    guarded_sql::Ref action_ref, action_version_ref, rule_ref, target_ref;
    guarded_sql::Scalar unit;
    guarded_sql::Component attempted_numerator, attempted_denominator;
    guarded_sql::Scalar finalized_units;
    guarded_sql::Value explanation;
};
OccurrenceEntries occurrence_entries(guarded_sql::Projection &p) {
    [[maybe_unused]] const auto from = p.size();
    OccurrenceEntries e;
    e.hold_ref = p.ref("hold_ref");
    e.ordinal = p.scalar("ordinal");
    e.action_ref = p.ref("action_ref");
    e.action_version_ref = p.ref("action_version_ref");
    e.rule_ref = p.ref("rule_ref");
    e.target_ref = p.ref("target_ref");
    e.unit = p.scalar("unit");
    e.attempted_numerator = p.component("attempted_numerator");
    e.attempted_denominator = p.component("attempted_denominator");
    e.finalized_units = p.scalar("finalized_units");
    e.explanation = p.value("explanation");
    GUARDED_SQL_EXPECT_COLUMNS(p, from, hold_occurrences_columns);
    return e;
}

// All strict reads and writes use this one borrowed revocable writer capability.
// Metadata is streamed; full event ownership never recurses through current views.
class HoldAccess : public Access {
  public:
    SqliteHoldLimits holds;
    explicit HoldAccess(SqliteWorkSession s, SqliteHoldLimits l,
                        ReadPolicy policy = ReadPolicy::legacy)
        : Access(std::move(s), l.references, policy), holds(l) {}
    [[noreturn]] void fail(HR r) {
        if (selected())
            throw r == HR::result_limit || r == HR::resource_limit
                ? selected_record_read::Failure::resource_limit
                : selected_record_read::Failure::invalid_data;
        session_.rollback();
        wrote_ = false;
        throw SqliteHoldStorageFailure(r);
    }
    static HR map(SqliteBundleStorageReason r) {
        switch (r) {
        case Reason::busy:
            return HR::busy;
        case Reason::sql_failure:
            return HR::sql_failure;
        case Reason::resource_limit:
            return HR::resource_limit;
        case Reason::result_limit:
            return HR::result_limit;
        case Reason::unsupported_valuation_format:
            return HR::unsupported_valuation_format;
        case Reason::unsupported_valuation_schema:
            return HR::unsupported_valuation_schema;
        case Reason::valuation_allocation_failure:
            return HR::valuation_allocation_failure;
        case Reason::snapshot_identity_conflict:
            return HR::snapshot_identity_conflict;
        case Reason::missing_valuation_snapshot:
            return HR::missing_valuation_snapshot;
        default:
            return HR::invalid_stored_data;
        }
    }
    template <class F> auto guarded(F f) -> decltype(f()) {
        try {
            return f();
        } catch (const SqliteHoldStorageFailure &) {
            throw;
        } catch (const SqliteBundleStorageFailure &e) {
            throw SqliteHoldStorageFailure(map(e.reason()));
        } catch (const SqliteWorkFailure &) {
            throw;
        } catch (...) {
            if (wrote_)
                session_.rollback();
            throw;
        }
    }
    template <class F> void stored_shape(F f) {
        try {
            f();
        } catch (const SqliteHoldInputFailure &e) {
            if (e.error() == SqliteHoldInputError::exact_component_limit ||
                e.error() == SqliteHoldInputError::collection_limit ||
                e.error() == SqliteHoldInputError::owned_byte_limit)
                fail(HR::result_limit);
            fail(HR::invalid_stored_data);
        }
    }
    template <class T> void returned(const T &v) {
        try {
            if (hold_detail::items(v) > size_t(holds.result_items) ||
                hold_detail::bytes(v) > size_t(holds.owned_bytes))
                fail(HR::result_limit);
        } catch (const std::length_error &) {
            fail(HR::result_limit);
        }
    }
    size_t add(size_t a, size_t b) {
        if (b > std::numeric_limits<size_t>::max() - a)
            fail(HR::result_limit);
        return a + b;
    }
    SqlRow required(const QString &t, const guarded_sql::Projection &p, const QString &w,
                    Values b) {
        auto r = one(t, p, w, std::move(b));
        if (!r)
            fail(HR::invalid_stored_data);
        return std::move(*r);
    }
    std::string ref(const SqlRow &r, guarded_sql::Ref e) { return string(r, e, true); }
    std::optional<std::string> optref(const SqlRow &r, guarded_sql::Ref e) {
        return null(r, e) ? std::nullopt : std::optional{ref(r, e)};
    }
    std::optional<std::int64_t> optint(const SqlRow &r, guarded_sql::Scalar e) {
        return null(r, e) ? std::nullopt : std::optional<std::int64_t>{integer(r, e)};
    }
    template <class E>
    std::optional<E> optenum(const SqlRow &r, guarded_sql::Scalar e, qint64 max) {
        return null(r, e) ? std::nullopt : std::optional{static_cast<E>(enumeration(r, e, max))};
    }
    std::optional<ApplicationEnvelope> optenv(const SqlRow &r, const EnvelopeEntries &e) {
        if (null(r, e.format_ref) != null(r, e.document))
            fail(HR::invalid_stored_data);
        return null(r, e.format_ref) ? std::nullopt : std::optional{envelope(r, e)};
    }
    // Presence of each cell reads its typeof companion (C4), in the given order.
    template <class... E> void all_null(const SqlRow &r, E... entries) {
        if ((!null(r, entries) || ...))
            fail(HR::invalid_stored_data);
    }
    std::optional<core::Exact> optional_exact(const SqlRow &r, guarded_sql::Component n,
                                              guarded_sql::Component d) {
        const bool a = null(r, n), b = null(r, d);
        if (a != b)
            fail(HR::invalid_stored_data);
        if (a)
            return {};
        // Both storage classes/nonempty shapes precede BOTH size checks. A value
        // withheld above its bound (C3) is decided by its length companion (C4).
        for (const auto &e : {n, d}) {
            const auto &v = r[e.value], &length = r[e.length];
            if (!type(r, e, "blob") ||
                (length.metaType().id() != QMetaType::Int &&
                 length.metaType().id() != QMetaType::LongLong) ||
                length.toLongLong() <= 0 ||
                (length.toLongLong() <= e.bound && (v.metaType().id() != QMetaType::QByteArray ||
                                                    v.toByteArray().size() != length.toLongLong())))
                fail(HR::invalid_stored_data);
        }
        if (r[n.length].toLongLong() > n.bound || r[d.length].toLongLong() > d.bound)
            fail(HR::result_limit);
        try {
            return decode_plan_exact({r[n.value].toByteArray(), r[d.value].toByteArray()}, n.bound);
        } catch (const SqlitePlanInputFailure &e) {
            if (e.error() == SqlitePlanInputError::exact_component_limit)
                fail(HR::result_limit);
            fail(HR::invalid_stored_data);
        }
    }
    static int tag(const ApplicationHoldSubject &s) { return int(s.id.index()); }
    static std::uint64_t subject_id(const ApplicationHoldSubject &s) {
        return std::visit([](auto x) { return x.value; }, s.id);
    }
    ApplicationHoldSubject read_subject(const SqlRow &r, guarded_sql::Scalar kind,
                                        guarded_sql::Id subject) {
        ApplicationHoldSubject s;
        const auto k = enumeration(r, kind, 1);
        const auto n = id(r, subject, k == 1);
        if (k == 0)
            s.id = core::ContributionId{n};
        else
            s.id = core::ReceiptId{n};
        return s;
    }
    qint64 count(const QString &t, const QString &where, Values b) {
        auto p = projection();
        const auto total = p.computed("count(*)");
        auto rows = execute(p.select("FROM main." + t + " WHERE " + where, std::move(b)));
        if (rows.size() != 1)
            fail(HR::invalid_stored_data);
        shape(rows.front(), 1);
        auto n = integer(rows.front(), total);
        if (n < 0)
            fail(HR::invalid_stored_data);
        return n;
    }
    // Unfiltered counts and key/ordinal domains are proven before any full vector allocation.
    qint64 collection(const QString &t, const QString &where, Values b, qint64 declared,
                      const QString &ordinal = {}) {
        if (declared < 0)
            fail(HR::invalid_stored_data);
        if (ordinal.isEmpty()) {
            QStringList keys;
            if (t == "subathon_hold_resolution_expected")
                keys = {"mutation_ref", "hold_ref", "version_ref"};
            else if (t == "subathon_hold_resolution_entries")
                keys = {"mutation_ref", "hold_ref", "expected_version_ref", "proposed_version_ref"};
            if (keys.isEmpty()) {
                const auto n = count(t, where, std::move(b));
                if (n != declared)
                    fail(HR::invalid_stored_data);
                return n;
            }
            QStringList bad;
            for (const auto &k : keys)
                bad.append("typeof(" + k + ")<>'blob' OR length(" + k + ")=0");
            if (t == "subathon_hold_resolution_entries")
                bad.append(
                    "(replacement_hold_ref IS NULL)<>(replacement_detection_ref IS NULL) OR "
                    "(replacement_hold_ref IS NOT NULL AND (typeof(replacement_hold_ref)<>'blob' "
                    "OR length(replacement_hold_ref)=0 OR "
                    "typeof(replacement_detection_ref)<>'blob' OR "
                    "length(replacement_detection_ref)=0))");
            auto p = projection();
            const auto total = p.computed("count(*)");
            const auto invalid =
                p.computed("coalesce(max(CASE WHEN " + bad.join(" OR ") + " THEN 1 ELSE 0 END),0)");
            auto rows = execute(p.select("FROM main." + t + " WHERE " + where, std::move(b)));
            if (rows.size() != 1)
                fail(HR::invalid_stored_data);
            shape(rows.front(), 2);
            const auto n = integer(rows.front(), total);
            if (n != declared || integer(rows.front(), invalid) != 0)
                fail(HR::invalid_stored_data);
            return n;
        }
        const auto bad = "coalesce(max(CASE WHEN typeof(" + ordinal + ")<>'integer' OR " + ordinal +
                         "<1 THEN 1 ELSE 0 END),0)";
        // min() and max() of a stored scalar keep the column's own kind (C1).
        auto p = projection();
        const auto total = p.computed("count(*)");
        const auto first = p.scalar("min(" + ordinal + ")");
        const auto last = p.scalar("max(" + ordinal + ")");
        const auto invalid = p.computed(bad);
        auto rows = execute(p.select("FROM main." + t + " WHERE " + where, std::move(b)));
        if (rows.size() != 1)
            fail(HR::invalid_stored_data);
        const auto &r = rows.front();
        shape(r, 4);
        auto n = integer(r, total);
        if (n != declared || integer(r, invalid) != 0 ||
            (n == 0 ? !null(r, first) || !null(r, last)
                    : integer(r, first) != 1 || integer(r, last) != n))
            fail(HR::invalid_stored_data);
        return n;
    }
    // `key` names the projection's ordering column; `key_entry` is its entry.
    template <class F>
    void keyed(const QString &table, const guarded_sql::Projection &p, const QString &where,
               Values values, const QString &key, guarded_sql::Ref key_entry, F f) {
        std::optional<std::string> previous;
        for (;;) {
            auto b = values;
            auto w = where;
            if (previous) {
                w += " AND " + key + ">?";
                b.append(bytes(*previous));
            }
            auto rows = execute(
                p.select("FROM main." + table + " WHERE " + w + " ORDER BY " + key + " LIMIT 65",
                         std::move(b)));
            const auto n = std::min<qsizetype>(64, rows.size());
            for (qsizetype i = 0; i < n; ++i) {
                shape(rows[i], p.size());
                auto current = ref(rows[i], key_entry);
                if (previous && !hold_detail::raw_less(*previous, current))
                    fail(HR::invalid_stored_data);
                previous = current;
                f(rows[i]);
            }
            if (rows.size() <= 64)
                break;
        }
    }
    struct MutationMeta {
        std::string ref;
        HM kind;
        ApplicationHoldSubject subject;
        qint64 expected, entries;
    };
    std::optional<MutationMeta> mutation_meta(const std::string &key) {
        auto mp = projection();
        const auto mutation_ref = mp.ref("mutation_ref");
        const auto mutation_kind = mp.scalar("mutation_kind");
        const auto subject_kind = mp.scalar("subject_kind");
        const auto subject = mp.id("subject_id");
        const auto expected_count = mp.scalar("expected_count");
        const auto entry_count = mp.scalar("entry_count");
        auto row = one("subathon_hold_mutations", mp, "mutation_ref=?", {bytes(key)});
        if (!row)
            return {};
        const auto &registry = *row;
        MutationMeta m{ref(registry, mutation_ref),
                       static_cast<HM>(enumeration(registry, mutation_kind, 1)),
                       read_subject(registry, subject_kind, subject),
                       integer(registry, expected_count), integer(registry, entry_count)};
        if (m.ref != key || m.expected < 0 || m.entries < 1)
            fail(HR::invalid_stored_data);
        const auto dc = count("subathon_hold_detections", "mutation_ref=?", {bytes(key)});
        if (m.kind == HM::detection) {
            if (m.expected != 0 || m.entries != 1 || dc != 1 ||
                count("subathon_hold_resolution_expected", "mutation_ref=?", {bytes(key)}) != 0 ||
                count("subathon_hold_resolution_entries", "mutation_ref=?", {bytes(key)}) != 0 ||
                count("subathon_hold_detection_observations", "mutation_ref=?", {bytes(key)}) !=
                    1 ||
                count("subathon_hold_versions", "mutation_ref=?", {bytes(key)}) != 1)
                fail(HR::invalid_stored_data);
        } else {
            if (dc != 0 ||
                count("subathon_hold_detection_observations", "mutation_ref=?", {bytes(key)}) != 0)
                fail(HR::invalid_stored_data);
            collection("subathon_hold_resolution_expected", "mutation_ref=?", {bytes(key)},
                       m.expected);
            collection("subathon_hold_resolution_entries", "mutation_ref=?", {bytes(key)},
                       m.entries);
            if (count("subathon_hold_versions", "mutation_ref=?", {bytes(key)}) != m.entries)
                fail(HR::invalid_stored_data);
            // Audit ALL scalar batch ownership without loading old event documents
            // or recursively expanding another hold's current view.
            qint64 expected_seen = 0, entries_seen = 0;
            auto xp = projection();
            const auto x_mutation = xp.ref("mutation_ref");
            const auto x_hold = xp.ref("hold_ref");
            const auto x_version = xp.ref("version_ref");
            keyed("subathon_hold_resolution_expected", xp, "mutation_ref=?", {bytes(key)},
                  "hold_ref", x_hold, [&](const SqlRow &r) {
                      if (ref(r, x_mutation) != key)
                          fail(HR::invalid_stored_data);
                      const auto h = ref(r, x_hold);
                      auto a = anchor(h);
                      if (!a || !hold_detail::same(a->subject, m.subject) ||
                          version(h, ref(r, x_version)).state != HS::active)
                          fail(HR::invalid_stored_data);
                      ++expected_seen;
                  });
            auto np = projection();
            const auto n_mutation = np.ref("mutation_ref");
            const auto n_hold = np.ref("hold_ref");
            const auto n_expected = np.ref("expected_version_ref");
            const auto n_proposed = np.ref("proposed_version_ref");
            const auto n_replacement = np.ref("replacement_hold_ref");
            const auto n_detection = np.ref("replacement_detection_ref");
            keyed("subathon_hold_resolution_entries", np, "mutation_ref=?", {bytes(key)},
                  "hold_ref", n_hold, [&](const SqlRow &r) {
                      if (ref(r, n_mutation) != key ||
                          null(r, n_replacement) != null(r, n_detection))
                          fail(HR::invalid_stored_data);
                      const auto h = ref(r, n_hold), before = ref(r, n_expected),
                                 after = ref(r, n_proposed);
                      auto a = anchor(h);
                      if (!a || !hold_detail::same(a->subject, m.subject))
                          fail(HR::invalid_stored_data);
                      auto old = version(h, before), produced = version(h, after);
                      if (old.state != HS::active ||
                          old.position == std::numeric_limits<qint64>::max() ||
                          produced.position != old.position + 1 ||
                          produced.parent_version_ref != std::optional{before} ||
                          produced.state != HS::resolved || produced.producer_mutation_ref != key)
                          fail(HR::invalid_stored_data);
                      auto vp = projection();
                      const auto v_version = vp.ref("version_ref");
                      auto expected =
                          required("subathon_hold_resolution_expected", vp,
                                   "mutation_ref=? AND hold_ref=?", {bytes(key), bytes(h)});
                      if (ref(expected, v_version) != before ||
                          bool(produced.replacement) != !null(r, n_replacement))
                          fail(HR::invalid_stored_data);
                      if (produced.replacement) {
                          auto next = anchor(ref(r, n_replacement));
                          if (!next || !hold_detail::same(next->subject, m.subject) ||
                              next->supersedes != std::optional{h} ||
                              next->first != ref(r, n_detection) ||
                              produced.replacement->hold_ref != ref(r, n_replacement) ||
                              produced.replacement->detection_ref != ref(r, n_detection))
                              fail(HR::invalid_stored_data);
                          auto dp = projection();
                          const auto d_hold = dp.ref("hold_ref");
                          const auto d_expected = dp.ref("expected_version_ref");
                          const auto d_proposed = dp.ref("proposed_version_ref");
                          auto d = required("subathon_hold_detections", dp, "mutation_ref=?",
                                            {bytes(next->first)});
                          auto first = version(ref(r, n_replacement), ref(d, d_proposed));
                          if (ref(d, d_hold) != ref(r, n_replacement) || !null(d, d_expected) ||
                              first.position != 1 || first.producer_mutation_ref != next->first)
                              fail(HR::invalid_stored_data);
                      }
                      ++entries_seen;
                  });
            if (expected_seen != m.expected || entries_seen != m.entries)
                fail(HR::invalid_stored_data);
        }
        return m;
    }
    struct Anchor {
        ApplicationHoldSubject subject;
        std::string first;
        std::optional<std::string> supersedes;
    };
    std::optional<Anchor> anchor(const std::string &h) {
        auto p = projection();
        const auto hold_ref = p.ref("hold_ref");
        const auto subject_kind = p.scalar("subject_kind");
        const auto subject = p.id("subject_id");
        const auto contribution = p.id("contribution_id");
        const auto first_detection = p.ref("first_detection_ref");
        const auto supersedes = p.ref("supersedes_hold_ref");
        auto r = one("subathon_hold_causes", p, "hold_ref=?", {bytes(h)});
        if (!r)
            return {};
        if (ref(*r, hold_ref) != h)
            fail(HR::invalid_stored_data);
        auto s = read_subject(*r, subject_kind, subject);
        if (tag(s) == 0 ? null(*r, contribution) || id(*r, contribution) != subject_id(s)
                        : !null(*r, contribution))
            fail(HR::invalid_stored_data);
        return Anchor{std::move(s), ref(*r, first_detection), optref(*r, supersedes)};
    }
    HV read_version(const SqlRow &r, const VersionEntries &e, const std::string &h = {}) {
        HV v{{ref(r, e.hold_ref), ref(r, e.version_ref)},
             integer(r, e.position),
             optref(r, e.parent_version_ref),
             static_cast<HS>(enumeration(r, e.state, 1)),
             ref(r, e.mutation_ref),
             {}};
        if (!h.empty() && v.locator.hold_ref != h)
            fail(HR::invalid_stored_data);
        if (null(r, e.replacement_hold_ref) != null(r, e.replacement_detection_ref))
            fail(HR::invalid_stored_data);
        if (!null(r, e.replacement_hold_ref))
            v.replacement = ApplicationHoldReplacementLocator{ref(r, e.replacement_hold_ref),
                                                              ref(r, e.replacement_detection_ref)};
        if (v.position < 1 ||
            (v.position == 1 ? bool(v.parent_version_ref) || v.state != HS::active
                             : !v.parent_version_ref) ||
            (v.state == HS::active && v.replacement))
            fail(HR::invalid_stored_data);
        return v;
    }
    HV version(const std::string &h, const std::string &v) {
        auto p = projection();
        const auto e = version_entries(p);
        auto r = required("subathon_hold_versions", p, "hold_ref=? AND version_ref=?",
                          {bytes(h), bytes(v)});
        auto out = read_version(r, e, h);
        if (out.locator.version_ref != v)
            fail(HR::invalid_stored_data);
        return out;
    }
    std::optional<std::string> lineage_step(const std::optional<std::string> &h,
                                            const ApplicationHoldSubject &s) {
        if (!h)
            return {};
        auto m = metadata_core(*h);
        if (!m || !hold_detail::same(m->anchor.subject, s) || m->current.state != HS::resolved)
            fail(HR::invalid_stored_data);
        reciprocal(*h, *m);
        return m->anchor.supersedes;
    }
    void lineage(const std::string &h, const ApplicationHoldSubject &s) {
        std::optional<std::string> slow = h, fast = h;
        do {
            slow = lineage_step(slow, s);
            fast = lineage_step(lineage_step(fast, s), s);
            if (slow && fast && *slow == *fast)
                fail(HR::invalid_stored_data);
        } while (fast);
    }
    void owner(const HV &v, const ApplicationHoldSubject &s) {
        auto m = mutation_meta(v.producer_mutation_ref);
        if (!m || !hold_detail::same(m->subject, s))
            fail(HR::invalid_stored_data);
        if (m->kind == HM::detection) {
            auto dp = projection();
            const auto d_mutation = dp.ref("mutation_ref");
            const auto d_hold = dp.ref("hold_ref");
            const auto d_expected = dp.ref("expected_version_ref");
            const auto d_proposed = dp.ref("proposed_version_ref");
            auto r = required("subathon_hold_detections", dp, "mutation_ref=?", {bytes(m->ref)});
            if (ref(r, d_mutation) != m->ref || ref(r, d_hold) != v.locator.hold_ref ||
                optref(r, d_expected) != v.parent_version_ref ||
                ref(r, d_proposed) != v.locator.version_ref || v.state != HS::active ||
                v.replacement)
                fail(HR::invalid_stored_data);
        } else {
            auto np = projection();
            const auto n_mutation = np.ref("mutation_ref");
            const auto n_hold = np.ref("hold_ref");
            const auto n_expected = np.ref("expected_version_ref");
            const auto n_proposed = np.ref("proposed_version_ref");
            const auto n_replacement = np.ref("replacement_hold_ref");
            const auto n_detection = np.ref("replacement_detection_ref");
            auto r =
                required("subathon_hold_resolution_entries", np, "mutation_ref=? AND hold_ref=?",
                         {bytes(m->ref), bytes(v.locator.hold_ref)});
            if (ref(r, n_mutation) != m->ref || ref(r, n_hold) != v.locator.hold_ref ||
                !v.parent_version_ref || ref(r, n_expected) != *v.parent_version_ref ||
                ref(r, n_proposed) != v.locator.version_ref || v.state != HS::resolved ||
                null(r, n_replacement) != null(r, n_detection))
                fail(HR::invalid_stored_data);
            if (bool(v.replacement) != !null(r, n_replacement))
                fail(HR::invalid_stored_data);
            if (v.replacement && (v.replacement->hold_ref != ref(r, n_replacement) ||
                                  v.replacement->detection_ref != ref(r, n_detection)))
                fail(HR::invalid_stored_data);
            auto xp = projection();
            const auto x_mutation = xp.ref("mutation_ref");
            const auto x_hold = xp.ref("hold_ref");
            const auto x_version = xp.ref("version_ref");
            auto e =
                required("subathon_hold_resolution_expected", xp, "mutation_ref=? AND hold_ref=?",
                         {bytes(m->ref), bytes(v.locator.hold_ref)});
            if (ref(e, x_mutation) != m->ref || ref(e, x_hold) != v.locator.hold_ref ||
                ref(e, x_version) != *v.parent_version_ref)
                fail(HR::invalid_stored_data);
            if (v.replacement) {
                auto next = anchor(v.replacement->hold_ref);
                if (!next || !hold_detail::same(next->subject, s) ||
                    next->supersedes != std::optional{v.locator.hold_ref} ||
                    next->first != v.replacement->detection_ref)
                    fail(HR::invalid_stored_data);
                auto dp = projection();
                const auto d_mutation = dp.ref("mutation_ref");
                const auto d_hold = dp.ref("hold_ref");
                const auto d_expected = dp.ref("expected_version_ref");
                const auto d_proposed = dp.ref("proposed_version_ref");
                auto d = required("subathon_hold_detections", dp, "mutation_ref=?",
                                  {bytes(next->first)});
                if (ref(d, d_mutation) != next->first ||
                    ref(d, d_hold) != v.replacement->hold_ref || !null(d, d_expected))
                    fail(HR::invalid_stored_data);
                auto first = version(v.replacement->hold_ref, ref(d, d_proposed));
                if (first.position != 1 || first.producer_mutation_ref != next->first ||
                    first.state != HS::active)
                    fail(HR::invalid_stored_data);
            }
        }
    }
    struct Metadata {
        Anchor anchor;
        HV first, current;
        qint64 count;
    };
    // Complete scalar certificate, deliberately without following supersedes.
    // Ancestor walking composes this primitive without recursion through views.
    std::optional<Metadata> metadata_core(const std::string &h) {
        auto a = anchor(h);
        if (!a)
            return {};
        auto hp = projection();
        const auto head_hold = hp.ref("hold_ref");
        const auto head_version = hp.ref("version_ref");
        const auto head_count = hp.scalar("version_count");
        auto head = required("subathon_hold_heads", hp, "hold_ref=?", {bytes(h)});
        if (ref(head, head_hold) != h)
            fail(HR::invalid_stored_data);
        const auto declared = integer(head, head_count);
        if (declared < 1)
            fail(HR::invalid_stored_data);
        collection("subathon_hold_versions", "hold_ref=?", {bytes(h)}, declared, "position");
        std::optional<HV> first, previous;
        qint64 seen = 0;
        for (;;) {
            Values b{bytes(h)};
            QString w = "hold_ref=?";
            if (previous) {
                w += " AND position>?";
                b.append(qint64(previous->position));
            }
            auto vp = projection();
            const auto ve = version_entries(vp);
            auto rows = execute(vp.select("FROM main.subathon_hold_versions WHERE " + w +
                                              " ORDER BY position LIMIT 65",
                                          std::move(b)));
            auto n = std::min<qsizetype>(64, rows.size());
            for (qsizetype i = 0; i < n; ++i) {
                shape(rows[i], 8);
                auto v = read_version(rows[i], ve, h);
                if (seen == std::numeric_limits<qint64>::max() || v.position != seen + 1 ||
                    (previous &&
                     (previous->state == HS::resolved ||
                      v.parent_version_ref != std::optional{previous->locator.version_ref})))
                    fail(HR::invalid_stored_data);
                owner(v, a->subject);
                if (!first)
                    first = v;
                previous = std::move(v);
                ++seen;
            }
            if (rows.size() <= 64)
                break;
        }
        if (seen != declared || !first || !previous ||
            ref(head, head_version) != previous->locator.version_ref ||
            first->producer_mutation_ref != a->first)
            fail(HR::invalid_stored_data);
        return Metadata{std::move(*a), std::move(*first), std::move(*previous), seen};
    }
    void reciprocal(const std::string &h, const Metadata &m) {
        auto np = projection();
        const auto n_mutation = np.ref("mutation_ref");
        const auto n_hold = np.ref("hold_ref");
        const auto n_expected = np.ref("expected_version_ref");
        const auto n_proposed = np.ref("proposed_version_ref");
        const auto n_replacement = np.ref("replacement_hold_ref");
        const auto n_detection = np.ref("replacement_detection_ref");
        auto row =
            one("subathon_hold_resolution_entries", np, "replacement_hold_ref=?", {bytes(h)});
        // A standalone later reoverflow legitimately has no producing replacement
        // entry. Its supplied predecessor still receives the full scalar audit.
        if (!row)
            return;
        const auto &r = *row;
        if (ref(r, n_replacement) != h || ref(r, n_detection) != m.anchor.first ||
            m.anchor.supersedes != std::optional{ref(r, n_hold)})
            fail(HR::invalid_stored_data);
        auto old = metadata_core(ref(r, n_hold));
        if (!old || !hold_detail::same(old->anchor.subject, m.anchor.subject) ||
            old->current.state != HS::resolved ||
            old->current.locator.version_ref != ref(r, n_proposed) ||
            old->current.parent_version_ref != std::optional{ref(r, n_expected)} ||
            old->current.producer_mutation_ref != ref(r, n_mutation) || !old->current.replacement ||
            old->current.replacement->hold_ref != h ||
            old->current.replacement->detection_ref != m.anchor.first)
            fail(HR::invalid_stored_data);
        auto producer = mutation_meta(ref(r, n_mutation));
        if (!producer || producer->kind != HM::resolution ||
            !hold_detail::same(producer->subject, m.anchor.subject))
            fail(HR::invalid_stored_data);
    }
    std::optional<Metadata> metadata(const std::string &h) {
        if (selected())
            return selected_metadata(h);
        auto m = metadata_core(h);
        if (!m)
            return {};
        reciprocal(h, *m);
        if (m->anchor.supersedes)
            lineage(*m->anchor.supersedes, m->anchor.subject);
        return m;
    }
    std::optional<Metadata> selected_metadata(const std::string &h) {
        auto a = anchor(h);
        if (!a)
            return {};
        auto hp = projection();
        const auto head_hold = hp.ref("hold_ref");
        const auto head_version = hp.ref("version_ref");
        const auto head_count = hp.scalar("version_count");
        auto head = required("subathon_hold_heads", hp, "hold_ref=?", {bytes(h)});
        if (ref(head, head_hold) != h || integer(head, head_count) < 1)
            fail(HR::invalid_stored_data);
        auto vp = projection();
        const auto ve = version_entries(vp);
        auto first_row =
            required("subathon_hold_versions", vp, "hold_ref=? AND position=1", {bytes(h)});
        auto first = read_version(first_row, ve, h);
        auto current = version(h, ref(head, head_version));
        if (first.position != 1 || first.producer_mutation_ref != a->first ||
            current.position != integer(head, head_count))
            fail(HR::invalid_stored_data);
        if (current.parent_version_ref) {
            auto parent = version(h, *current.parent_version_ref);
            if (parent.position == std::numeric_limits<qint64>::max() ||
                parent.position + 1 != current.position || parent.state != HS::active)
                fail(HR::invalid_stored_data);
        } else if (!hold_detail::same(first, current))
            fail(HR::invalid_stored_data);
        owner(first, a->subject);
        if (first.locator.version_ref != current.locator.version_ref)
            owner(current, a->subject);
        return Metadata{std::move(*a), std::move(first), std::move(current),
                        integer(head, head_count)};
    }
    std::optional<Metadata> selected_detection_metadata(const std::string &h, const std::string &d,
                                                        const std::string &v) {
        auto a = anchor(h);
        if (!a || a->first != d)
            fail(HR::invalid_stored_data);
        auto first = version(h, v);
        if (first.position != 1 || first.producer_mutation_ref != d)
            fail(HR::invalid_stored_data);
        return Metadata{std::move(*a), first, first, 1};
    }
    [[noreturn]] void reference_failure(bool incoming, bool missing = false) {
        fail(incoming ? (missing ? HR::missing_reference : HR::source_mismatch)
                      : HR::invalid_stored_data);
    }
    std::optional<RetainedDocument> retained(const RetainedKey &k) {
        if (selected())
            return selected_retained(k);
        try {
            return SqliteRetainedContextStore(session_,
                                              {limits_.reference_bytes, limits_.value_bytes})
                .find(k);
        } catch (const RetentionFailure &e) {
            // The retained primitive has already established rollback for stored faults.
            throw SqliteHoldStorageFailure(e.error() == RetentionError::result_limit
                                               ? HR::result_limit
                                               : HR::invalid_stored_data);
        } catch (const SqliteWorkFailure &e) {
            // Known query failures already rolled back; preserve all other work truth.
            map_work_failure(e);
        }
    }
    void known_state(const std::optional<std::string> &token, bool incoming) {
        if (!token)
            return;
        auto p = projection();
        p.ref("token");
        if (!one("subathon_app_states", p, "token=?", {bytes(*token)}))
            reference_failure(incoming, true);
        auto s = Access::state(*token);
        Access::result_size(s.balances.size(), bundle_detail::logical_bytes(s));
    }
    void source_references(const ApplicationHoldCause &c, bool incoming) {
        const auto &s = c.source;
        auto cfg = retained({RetainedKind::configuration, s.configuration_ref});
        if (!cfg)
            reference_failure(incoming, true);
        auto ctx = retained({RetainedKind::arrival_context, s.arrival_context_ref});
        if (!ctx)
            reference_failure(incoming, true);
        if (ctx->configuration && ctx->configuration->reference != s.configuration_ref)
            reference_failure(incoming);
        auto receipt = Access::original(s.receipt_id);
        if (!receipt)
            reference_failure(incoming, true);
        if (receipt->arrival.configuration_ref != s.configuration_ref ||
            receipt->arrival.modifier_context_ref != s.arrival_context_ref)
            reference_failure(incoming);
        Access::result_bytes(0, [&](auto &n) {
            n.add(8);
            bundle_detail::count_bytes(n, receipt->identity);
            bundle_detail::count_bytes(n, receipt->facts);
            bundle_detail::count_bytes(n, receipt->arrival);
        });
        if (tag(s.subject) == 0) {
            auto cid = std::get<core::ContributionId>(s.subject.id);
            auto current = Access::contribution_by_id(cid);
            if (!current)
                reference_failure(incoming, true);
            auto support = Access::observation(current->original_receipt_id, false);
            if (!support || !anchor_matches(*current, support))
                fail(HR::invalid_stored_data);
            auto event = Access::observation(s.receipt_id, false);
            if (!event || event->contribution_id != std::optional{cid})
                reference_failure(incoming);
            Access::result_size(
                0, bundle_detail::logical_bytes(ApplicationContributionInput{*current, *support}));
        } else if (subject_id(s.subject) != s.receipt_id.value)
            reference_failure(incoming);
        if (c.plan_evidence.plan) {
            auto p = Access::plan(*c.plan_evidence.plan);
            if (!p)
                reference_failure(incoming, true);
            Access::result_size(Access::plan_items(p->selected),
                                bundle_detail::logical_bytes(p->selected));
            const auto &e = p->selected.captured.event;
            std::optional<core::ContributionId> wanted;
            if (tag(s.subject) == 0)
                wanted = std::get<core::ContributionId>(s.subject.id);
            if (e.receipt_id != s.receipt_id || e.contribution_id != wanted ||
                (s.event_ref && *s.event_ref != e.event_ref) ||
                (s.parent_event_ref && s.parent_event_ref != e.parent_event_ref) ||
                (s.root_event_ref && *s.root_event_ref != e.root_event_ref))
                reference_failure(incoming);
            if (c.plan_evidence.kind == ApplicationHoldPlanKind::captured_revision) {
                const auto &requests = p->selected.captured.requested_effects;
                if (requests.size() != c.plan_evidence.occurrences.size())
                    reference_failure(incoming);
                for (size_t i = 0; i < requests.size(); ++i) {
                    const auto &q = requests[i];
                    const auto &o = c.plan_evidence.occurrences[i];
                    if ((o.action_ref && *o.action_ref != q.action_ref) ||
                        (o.action_version_ref && *o.action_version_ref != q.action_version_ref) ||
                        (o.rule_ref && *o.rule_ref != q.rule_ref) ||
                        (o.target_ref && *o.target_ref != q.target_ref) ||
                        o.unit != std::optional{q.unit} || !o.attempted_units ||
                        *o.attempted_units != q.exact_requested_units ||
                        o.finalized_units != std::optional{q.requested_units} ||
                        (o.explanation && *o.explanation != q.calculation_explanation))
                        reference_failure(incoming);
                }
            }
        }
        known_state(c.first_observation.persisted_state_token, incoming);
        if (c.timer && c.timer->associated) {
            auto app = Access::lookup(c.timer->associated->operation);
            if (!app)
                reference_failure(incoming, true);
            if (app->intent.kind != ApplicationOperationKind::original ||
                app->intent.receipt_id != s.receipt_id || !same_subject(app->intent, s.subject) ||
                !c.plan_evidence.plan ||
                app->intent.plan.plan_ref != c.plan_evidence.plan->plan_ref ||
                app->intent.plan.revision != c.plan_evidence.plan->revision ||
                app->intent.operation.operation_scope != c.command.operation.operation_scope ||
                app->intent.operation.operation_ref != c.command.operation.operation_ref)
                reference_failure(incoming);
            const auto n = c.timer->request_ordinal;
            const auto found =
                std::ranges::find(app->effects, n, &ApplicationEffect::request_ordinal);
            if (found == app->effects.end())
                reference_failure(incoming);
            const auto &e = *found;
            if (e.arithmetic_role != AR::time_reversal ||
                e.requested_units != c.timer->request_units ||
                e.deficit_policy != std::optional{core::RefundDeficitPolicy::RequireReview} ||
                e.deficit_disposition !=
                    std::optional{core::TimeReversalDisposition::RequiresReview} ||
                e.components.size() != 3 || e.components[0].kind != CK::main_delta ||
                e.components[0].units != 0 || e.components[1].kind != CK::debt_delta ||
                e.components[1].units != 0 || e.components[2].kind != CK::unapplied_time ||
                e.components[2].units != c.timer->unapplied_units)
                reference_failure(incoming);
        }
    }
    static bool same_subject(const ApplicationIntent &i, const ApplicationHoldSubject &s) {
        return tag(s) == 0
                   ? i.subject_kind == ApplicationSubjectKind::contribution &&
                         i.contribution_id == std::optional{std::get<core::ContributionId>(s.id)}
                   : i.subject_kind == ApplicationSubjectKind::receipt && !i.contribution_id &&
                         i.receipt_id.value == subject_id(s);
    }
    ApplicationHoldObservation load_observation(const QString &t, const QString &key,
                                                const std::string &value) {
        auto p = projection();
        const auto e = observation_entries(p, key);
        auto r = required(t, p, key + "=?", {bytes(value)});
        if (ref(r, e.key) != value)
            fail(HR::invalid_stored_data);
        ApplicationHoldObservation o{optref(r, e.persisted_state_token),
                                     envelope(r, e.envelope),
                                     optref(r, e.policy_revision_ref),
                                     optref(r, e.permission_revision_ref),
                                     optref(r, e.actor_ref),
                                     optref(r, e.decision_ref),
                                     optint(r, e.observed_utc_ms),
                                     optint(r, e.elapsed_ms)};
        stored_shape([&] { hold_detail::shape_observation(o, holds); });
        return o;
    }
    ApplicationHoldCause full_cause(const std::string &h) {
        auto cp = projection();
        const auto e = cause_entries(cp);
        auto r = required("subathon_hold_causes", cp, "hold_ref=?", {bytes(h)});
        ApplicationHoldCause c;
        c.hold_ref = ref(r, e.hold_ref);
        c.source.subject = read_subject(r, e.subject_kind, e.subject_id);
        if (c.hold_ref != h || (tag(c.source.subject) == 0
                                    ? null(r, e.contribution_id) ||
                                          id(r, e.contribution_id) != subject_id(c.source.subject)
                                    : !null(r, e.contribution_id)))
            fail(HR::invalid_stored_data);
        c.source.receipt_id = {id(r, e.source_receipt_id, true)};
        c.source.event_ref = optional_string(r, e.event_ref);
        c.source.parent_event_ref = optional_string(r, e.parent_event_ref);
        c.source.root_event_ref = optional_string(r, e.root_event_ref);
        c.source.configuration_ref = ref(r, e.configuration_ref);
        c.source.arrival_context_ref = ref(r, e.arrival_context_ref);
        c.command = {{ref(r, e.command_scope), ref(r, e.command_ref)}, envelope(r, e.command)};
        c.kind = static_cast<HC>(enumeration(r, e.cause_kind, 2));
        c.supersedes_hold_ref = optref(r, e.supersedes_hold_ref);
        const auto first = ref(r, e.first_detection_ref);
        c.plan_evidence.kind =
            static_cast<ApplicationHoldPlanKind>(enumeration(r, e.plan_evidence_kind, 1));
        if (null(r, e.plan_ref) != null(r, e.plan_revision))
            fail(HR::invalid_stored_data);
        if (!null(r, e.plan_ref))
            c.plan_evidence.plan =
                ApplicationPlanKey{ref(r, e.plan_ref), id(r, e.plan_revision, true)};
        c.plan_evidence.extent = static_cast<ApplicationHoldExtent>(enumeration(r, e.extent, 2));
        c.plan_evidence.stopped_for = optenum<ApplicationHoldStoppedFor>(r, e.stopped_for, 1);
        c.plan_evidence.failed_capture = optenv(r, e.failed_capture);
        const auto n = integer(r, e.occurrence_count);
        collection("subathon_hold_occurrences", "hold_ref=?", {bytes(h)}, n, "ordinal");
        if (n > holds.known_occurrences_per_cause)
            fail(HR::result_limit);
        // No full occurrence vector is grown until actual count/domain/ordinals agree.
        c.plan_evidence.occurrences.reserve(size_t(n));
        qint64 seen = 0;
        for (;;) {
            Values b{bytes(h)};
            QString w = "hold_ref=?";
            if (seen) {
                w += " AND ordinal>?";
                b.append(seen);
            }
            auto op = projection();
            const auto oe = occurrence_entries(op);
            auto rows = execute(op.select("FROM main.subathon_hold_occurrences WHERE " + w +
                                              " ORDER BY ordinal LIMIT 65",
                                          std::move(b)));
            const auto take = std::min<qsizetype>(64, rows.size());
            for (qsizetype i = 0; i < take; ++i) {
                auto &o = rows[i];
                shape(o, 11);
                if (ref(o, oe.hold_ref) != h || integer(o, oe.ordinal) != seen + 1)
                    fail(HR::invalid_stored_data);
                ApplicationHoldProposedOccurrence v{
                    integer(o, oe.ordinal),
                    optional_string(o, oe.action_ref),
                    optional_string(o, oe.action_version_ref),
                    optional_string(o, oe.rule_ref),
                    optional_string(o, oe.target_ref),
                    optenum<core::RequestedUnit>(o, oe.unit, 2),
                    optional_exact(o, oe.attempted_numerator, oe.attempted_denominator),
                    optint(o, oe.finalized_units),
                    optional_string(o, oe.explanation)};
                c.plan_evidence.occurrences.push_back(std::move(v));
                ++seen;
            }
            if (rows.size() <= 64)
                break;
        }
        if (seen != n)
            fail(HR::invalid_stored_data);
        if (null(r, e.failure_stage)) {
            all_null(r, e.failing_ordinal, e.failing_target_ref, e.failure_numerator,
                     e.failure_denominator, e.failure.format_ref, e.failure.document);
        } else {
            ApplicationHoldFailureEvidence f;
            f.stage = static_cast<ApplicationHoldFailureStage>(enumeration(r, e.failure_stage, 1));
            f.failing_ordinal = optint(r, e.failing_ordinal);
            f.failing_target_ref = optional_string(r, e.failing_target_ref);
            f.attempted_units = optional_exact(r, e.failure_numerator, e.failure_denominator);
            f.annotation = envelope(r, e.failure);
            c.failure = std::move(f);
        }
        if (null(r, e.timer_request_ordinal)) {
            all_null(r, e.timer_component_kind, e.timer_request_units, e.deficit_policy,
                     e.deficit_disposition, e.unapplied_units, e.composition,
                     e.composition_decision.format_ref, e.composition_decision.document);
        } else {
            ApplicationHoldTimerEvidence t;
            t.request_ordinal = integer(r, e.timer_request_ordinal);
            t.component_kind = static_cast<CK>(enumeration(r, e.timer_component_kind, 5));
            t.request_units = integer(r, e.timer_request_units);
            t.deficit_policy =
                static_cast<core::RefundDeficitPolicy>(enumeration(r, e.deficit_policy, 2));
            t.deficit_disposition = static_cast<core::TimeReversalDisposition>(
                enumeration(r, e.deficit_disposition, 1));
            t.unapplied_units = integer(r, e.unapplied_units);
            t.composition = optenum<ApplicationHoldComposition>(r, e.composition, 1);
            t.composition_decision = envelope(r, e.composition_decision);
            c.timer = std::move(t);
        }
        c.missing_policy_reason = optional_string(r, e.missing_policy_reason);
        const bool associated = !null(r, e.associated_scope);
        if (associated != !null(r, e.associated_ref) ||
            associated != !null(r, e.associated_request_ordinal))
            fail(HR::invalid_stored_data);
        if (associated) {
            if (!c.timer)
                fail(HR::invalid_stored_data);
            c.timer->associated = ApplicationHoldAssociatedApplication{
                {ref(r, e.associated_scope), ref(r, e.associated_ref)},
                integer(r, e.associated_request_ordinal)};
        }
        c.first_observation = load_observation("subathon_hold_cause_observations", "hold_ref", h);
        stored_shape([&] { hold_detail::shape_cause(c, holds); });
        auto a = anchor(h);
        if (!a || a->first != first)
            fail(HR::invalid_stored_data);
        source_references(c, false);
        return c;
    }
    ApplicationHoldDetectionData full_data(const std::string &d, const ApplicationHoldCause &c) {
        auto mp = projection();
        const auto m = mutation_entries(mp);
        auto registry = required("subathon_hold_mutations", mp, "mutation_ref=?", {bytes(d)});
        if (ref(registry, m.mutation_ref) != d || enumeration(registry, m.mutation_kind, 1) != 0 ||
            !hold_detail::same(read_subject(registry, m.subject_kind, m.subject_id),
                               c.source.subject) ||
            integer(registry, m.expected_count) != 0 || integer(registry, m.entry_count) != 1)
            fail(HR::invalid_stored_data);
        all_null(registry, m.actor_ref, m.decision_ref, m.reason, m.options.format_ref,
                 m.options.document, m.application_link_kind, m.application_scope,
                 m.application_ref, m.application_receipt_id, m.application_plan_ref,
                 m.application_plan_revision, m.held_hold_ref, m.held_version_ref,
                 m.held_request_ordinal, m.held_component_kind, m.remaining_units);
        auto dp = projection();
        const auto d_mutation = dp.ref("mutation_ref");
        const auto d_hold = dp.ref("hold_ref");
        const auto d_expected = dp.ref("expected_version_ref");
        const auto d_proposed = dp.ref("proposed_version_ref");
        const auto d_audit = envelope_entries(dp, "audit_");
        auto r = required("subathon_hold_detections", dp, "mutation_ref=?", {bytes(d)});
        if (ref(r, d_mutation) != d || ref(r, d_hold) != c.hold_ref)
            fail(HR::invalid_stored_data);
        ApplicationHoldDetectionData data{
            ref(r, d_mutation), optref(r, d_expected), ref(r, d_proposed),
            load_observation("subathon_hold_detection_observations", "mutation_ref", d),
            envelope(r, d_audit)};
        stored_shape([&] { hold_detail::shape_detection_data(data, holds); });
        if (c.plan_evidence.kind == ApplicationHoldPlanKind::captured_revision &&
            !data.observation.persisted_state_token)
            fail(HR::invalid_stored_data);
        known_state(data.observation.persisted_state_token, false);
        return data;
    }
    ApplicationHoldDetection full_detection(const std::string &d, const Metadata *checked = nullptr,
                                            const ApplicationHoldCause *checked_cause = nullptr) {
        auto m = mutation_meta(d);
        if (!m || m->kind != HM::detection)
            fail(HR::invalid_stored_data);
        auto dp = projection();
        const auto d_hold = dp.ref("hold_ref");
        const auto d_proposed = dp.ref("proposed_version_ref");
        auto r = required("subathon_hold_detections", dp, "mutation_ref=?", {bytes(d)});
        const auto h = ref(r, d_hold);
        const auto meta = checked      ? std::optional<Metadata>{}
                          : selected() ? selected_detection_metadata(h, d, ref(r, d_proposed))
                                       : metadata(h);
        const auto *actual = checked ? checked : (meta ? &*meta : nullptr);
        if (!actual || actual->current.locator.hold_ref != h ||
            !hold_detail::same(actual->anchor.subject, m->subject))
            fail(HR::invalid_stored_data);
        auto cause = checked_cause ? *checked_cause : full_cause(h);
        if (cause.hold_ref != h)
            fail(HR::invalid_stored_data);
        auto data = full_data(d, cause);
        auto v = version(h, data.proposed_version_ref);
        if (v.producer_mutation_ref != d || v.parent_version_ref != data.expected_version_ref ||
            v.state != HS::active)
            fail(HR::invalid_stored_data);
        ApplicationHoldDetection out{std::move(cause), std::move(data)};
        stored_shape([&] { hold_detail::shape_detection(out, holds); });
        return out;
    }
    void application_link(const ApplicationHoldResolutionBatch &b, bool incoming,
                          const review_detail::LinkedReviewReads *review = nullptr) {
        if (!b.application)
            return;
        const auto &link = *b.application;
        const auto loaded =
            review ? std::optional<RecordedApplicationBundle>{} : Access::lookup(link.operation);
        const auto *app = review ? &review->application : (loaded ? &*loaded : nullptr);
        if (!app)
            reference_failure(incoming, true);
        if (app->intent.operation.operation_scope != link.operation.operation_scope ||
            app->intent.operation.operation_ref != link.operation.operation_ref ||
            app->intent.kind != ApplicationOperationKind::original ||
            app->intent.receipt_id != link.receipt_id ||
            app->intent.plan.plan_ref != link.plan.plan_ref ||
            app->intent.plan.revision != link.plan.revision)
            reference_failure(incoming);
        if (link.kind == ApplicationHoldApplicationLinkKind::whole_input) {
            if (!same_subject(app->intent, b.subject))
                reference_failure(incoming);
            for (const auto &e : b.entries) {
                const auto check = [&](const ApplicationHoldCause &cause) {
                    if (cause.timer && cause.timer->composition ==
                                           ApplicationHoldComposition::beside_complete_application)
                        reference_failure(incoming);
                };
                if (review) {
                    const auto hold = std::ranges::find_if(review->ordinary, [&](const auto &h) {
                        const auto &loc = h.current_version.locator;
                        return loc.hold_ref == e.hold_ref &&
                               loc.version_ref == e.expected_version_ref;
                    });
                    if (hold == review->ordinary.end() || hold->cause.hold_ref != e.hold_ref ||
                        hold->current_version.state != HS::active ||
                        !hold_detail::same(hold->cause.source.subject, b.subject))
                        reference_failure(incoming);
                    check(hold->cause);
                } else {
                    check(full_cause(e.hold_ref));
                }
            }
        } else {
            if (review || !link.held_origin)
                reference_failure(incoming);
            const auto &o = *link.held_origin;
            auto entry = std::find_if(b.entries.begin(), b.entries.end(), [&](const auto &e) {
                return e.hold_ref == o.version.hold_ref;
            });
            if (entry == b.entries.end() || entry->expected_version_ref != o.version.version_ref)
                reference_failure(incoming);
            auto cause = full_cause(entry->hold_ref);
            if (!cause.timer || o.request_ordinal != cause.timer->request_ordinal ||
                o.component_kind != cause.timer->component_kind ||
                app->intent.subject_kind != ApplicationSubjectKind::receipt ||
                app->intent.contribution_id || app->intent.receipt_id == cause.source.receipt_id ||
                (link.operation.operation_scope == cause.command.operation.operation_scope &&
                 link.operation.operation_ref == cause.command.operation.operation_ref) ||
                (cause.timer->associated &&
                 link.operation.operation_scope ==
                     cause.timer->associated->operation.operation_scope &&
                 link.operation.operation_ref == cause.timer->associated->operation.operation_ref))
                reference_failure(incoming);
        }
    }
    ApplicationHoldRecordedResolution full_resolution(const std::string &key) {
        auto m = mutation_meta(key);
        if (!m || m->kind != HM::resolution)
            fail(HR::invalid_stored_data);
        auto mp = projection();
        const auto me = mutation_entries(mp);
        auto r = required("subathon_hold_mutations", mp, "mutation_ref=?", {bytes(key)});
        if (ref(r, me.mutation_ref) != key || enumeration(r, me.mutation_kind, 1) != 1)
            fail(HR::invalid_stored_data);
        ApplicationHoldRecordedResolution out;
        auto &b = out.request;
        b.mutation_ref = key;
        b.subject = read_subject(r, me.subject_kind, me.subject_id);
        if (m->expected > holds.active_holds_per_result || m->entries > holds.resolution_entries)
            fail(HR::result_limit);
        // Actual counts were audited in mutation_meta, before either collection reserve.
        b.expected_active.reserve(size_t(m->expected));
        b.entries.reserve(size_t(m->entries));
        b.actor_ref = ref(r, me.actor_ref);
        b.decision_ref = ref(r, me.decision_ref);
        b.reason = string(r, me.reason);
        b.options = envelope(r, me.options);
        if (null(r, me.application_link_kind)) {
            all_null(r, me.application_scope, me.application_ref, me.application_receipt_id,
                     me.application_plan_ref, me.application_plan_revision, me.held_hold_ref,
                     me.held_version_ref, me.held_request_ordinal, me.held_component_kind,
                     me.remaining_units);
        } else {
            ApplicationHoldApplicationLink link{
                static_cast<ApplicationHoldApplicationLinkKind>(
                    enumeration(r, me.application_link_kind, 1)),
                {ref(r, me.application_scope), ref(r, me.application_ref)},
                {id(r, me.application_receipt_id, true)},
                {ref(r, me.application_plan_ref), id(r, me.application_plan_revision, true)},
                {}};
            if (null(r, me.held_hold_ref)) {
                all_null(r, me.held_version_ref, me.held_request_ordinal, me.held_component_kind,
                         me.remaining_units);
            } else {
                ApplicationHoldHeldOrigin o{
                    {ref(r, me.held_hold_ref), ref(r, me.held_version_ref)},
                    integer(r, me.held_request_ordinal),
                    static_cast<CK>(enumeration(r, me.held_component_kind, 5)),
                    optint(r, me.remaining_units)};
                link.held_origin = std::move(o);
            }
            b.application = std::move(link);
        }
        qint64 expected_seen = 0;
        auto xp = projection();
        const auto x_mutation = xp.ref("mutation_ref");
        const auto x_hold = xp.ref("hold_ref");
        const auto x_version = xp.ref("version_ref");
        keyed("subathon_hold_resolution_expected", xp, "mutation_ref=?", {bytes(key)}, "hold_ref",
              x_hold, [&](const SqlRow &v) {
                  if (ref(v, x_mutation) != key)
                      fail(HR::invalid_stored_data);
                  const auto h = ref(v, x_hold), token = ref(v, x_version);
                  auto a = selected() ? std::optional<Metadata>{} : metadata(h);
                  auto selected_anchor = selected() ? anchor(h) : std::optional<Anchor>{};
                  if (selected() ? !selected_anchor ||
                                       !hold_detail::same(selected_anchor->subject, b.subject)
                                 : !a || !hold_detail::same(a->anchor.subject, b.subject))
                      fail(HR::invalid_stored_data);
                  auto version_ = version(h, token);
                  if (version_.state != HS::active)
                      fail(HR::invalid_stored_data);
                  b.expected_active.push_back({h, token});
                  ++expected_seen;
              });
        if (expected_seen != m->expected)
            fail(HR::invalid_stored_data);
        // Derive complete replacement cardinality before allocating produced versions/full
        // replacements.
        auto tp = projection();
        const auto t_count = tp.computed("count(*)");
        const auto t_replacements = tp.computed(
            "coalesce(sum(CASE WHEN replacement_hold_ref IS NOT NULL THEN 1 ELSE 0 END),0)");
        const auto t_invalid =
            tp.computed("coalesce(max(CASE WHEN (replacement_hold_ref IS "
                        "NULL)<>(replacement_detection_ref IS NULL) THEN 1 ELSE 0 END),0)");
        auto totals = execute(tp.select(
            "FROM main.subathon_hold_resolution_entries WHERE mutation_ref=?", {bytes(key)}));
        if (totals.size() != 1)
            fail(HR::invalid_stored_data);
        shape(totals.front(), 3);
        auto replacements = integer(totals.front(), t_replacements);
        if (integer(totals.front(), t_count) != m->entries ||
            integer(totals.front(), t_invalid) != 0 || replacements < 0 ||
            replacements > m->entries)
            fail(HR::invalid_stored_data);
        out.produced_versions.reserve(add(size_t(m->entries), size_t(replacements)));
        qint64 entries_seen = 0;
        auto np = projection();
        const auto n_mutation = np.ref("mutation_ref");
        const auto n_hold = np.ref("hold_ref");
        const auto n_expected = np.ref("expected_version_ref");
        const auto n_proposed = np.ref("proposed_version_ref");
        const auto n_decision = envelope_entries(np, "decision_");
        const auto n_replacement = np.ref("replacement_hold_ref");
        const auto n_detection = np.ref("replacement_detection_ref");
        keyed("subathon_hold_resolution_entries", np, "mutation_ref=?", {bytes(key)}, "hold_ref",
              n_hold, [&](const SqlRow &v) {
                  ApplicationHoldResolutionEntry e{ref(v, n_hold),
                                                   ref(v, n_expected),
                                                   ref(v, n_proposed),
                                                   envelope(v, n_decision),
                                                   {}};
                  if (ref(v, n_mutation) != key || null(v, n_replacement) != null(v, n_detection))
                      fail(HR::invalid_stored_data);
                  auto a = selected() ? std::optional<Metadata>{} : metadata(e.hold_ref);
                  auto selected_anchor = selected() ? anchor(e.hold_ref) : std::optional<Anchor>{};
                  if (selected() ? !selected_anchor ||
                                       !hold_detail::same(selected_anchor->subject, b.subject)
                                 : !a || !hold_detail::same(a->anchor.subject, b.subject))
                      fail(HR::invalid_stored_data);
                  const auto old = version(e.hold_ref, e.expected_version_ref),
                             produced = version(e.hold_ref, e.proposed_version_ref);
                  if (old.state != HS::active ||
                      old.position == std::numeric_limits<qint64>::max() ||
                      produced.position != old.position + 1 ||
                      produced.parent_version_ref != std::optional{old.locator.version_ref} ||
                      produced.state != HS::resolved || produced.producer_mutation_ref != key)
                      fail(HR::invalid_stored_data);
                  if (std::none_of(b.expected_active.begin(), b.expected_active.end(),
                                   [&](const auto &x) {
                                       return x.hold_ref == e.hold_ref &&
                                              x.version_ref == e.expected_version_ref;
                                   }))
                      fail(HR::invalid_stored_data);
                  out.produced_versions.push_back(produced);
                  if (!null(v, n_replacement)) {
                      auto replacement = full_detection(ref(v, n_detection));
                      if (replacement.cause.hold_ref != ref(v, n_replacement) ||
                          replacement.cause.supersedes_hold_ref != std::optional{e.hold_ref} ||
                          replacement.request.expected_version_ref ||
                          !hold_detail::same(replacement.cause.source.subject, b.subject) ||
                          !produced.replacement ||
                          produced.replacement->hold_ref != replacement.cause.hold_ref ||
                          produced.replacement->detection_ref != replacement.request.mutation_ref)
                          fail(HR::invalid_stored_data);
                      auto initial = version(replacement.cause.hold_ref,
                                             replacement.request.proposed_version_ref);
                      if (initial.position != 1 ||
                          initial.producer_mutation_ref != replacement.request.mutation_ref)
                          fail(HR::invalid_stored_data);
                      out.produced_versions.push_back(initial);
                      e.replacement = std::move(replacement);
                  } else if (produced.replacement)
                      fail(HR::invalid_stored_data);
                  b.entries.push_back(std::move(e));
                  ++entries_seen;
              });
        if (entries_seen != m->entries)
            fail(HR::invalid_stored_data);
        stored_shape([&] { hold_detail::shape_resolution(b, holds); });
        if (b.application &&
            (b.entries.size() != b.expected_active.size() ||
             std::any_of(b.entries.begin(), b.entries.end(),
                         [](const auto &e) { return bool(e.replacement); }) ||
             std::any_of(b.expected_active.begin(), b.expected_active.end(), [&](const auto &x) {
                 return std::none_of(b.entries.begin(), b.entries.end(),
                                     [&](const auto &e) { return e.hold_ref == x.hold_ref; });
             })))
            fail(HR::invalid_stored_data);
        application_link(b, false);
        return out;
    }
    std::optional<ApplicationHoldView> find(const std::string &h,
                                            const Metadata *checked = nullptr) {
        const auto loaded = checked ? std::optional<Metadata>{} : metadata(h);
        const auto *m = checked ? checked : (loaded ? &*loaded : nullptr);
        if (!m)
            return {};
        auto cause = full_cause(h);
        auto first = full_data(m->anchor.first, cause);
        if (first.expected_version_ref ||
            first.proposed_version_ref != m->first.locator.version_ref)
            fail(HR::invalid_stored_data);
        ApplicationHoldView out{std::move(cause), std::move(first), m->first, m->current, {}};
        if (m->current.locator.version_ref == m->first.locator.version_ref) {
            if (!hold_detail::same(m->first, m->current))
                fail(HR::invalid_stored_data);
        } else {
            auto event = mutation_meta(m->current.producer_mutation_ref);
            if (!event)
                fail(HR::invalid_stored_data);
            if (event->kind == HM::detection)
                out.current_event = full_data(event->ref, out.cause);
            else
                out.current_event = full_resolution(event->ref);
        }
        return out;
    }
    std::vector<Metadata> active_metadata(const ApplicationHoldSubject &s) {
        const QString where = "subject_kind=? AND subject_id=?";
        const Values args{tag(s), encode_plan_revision_uint64(subject_id(s))};
        const auto total = count("subathon_hold_causes", where, args);
        qint64 seen = 0;
        bool over_limit = false;
        std::vector<Metadata> out;
        auto kp = projection();
        const auto hold_ref = kp.ref("hold_ref");
        keyed("subathon_hold_causes", kp, where, args, "hold_ref", hold_ref, [&](const SqlRow &r) {
            auto m = metadata(ref(r, hold_ref));
            if (!m || !hold_detail::same(m->anchor.subject, s) || seen == total)
                fail(HR::invalid_stored_data);
            ++seen;
            if (m->current.state == HS::active) {
                if (out.size() == size_t(holds.active_holds_per_result))
                    over_limit = true;
                else
                    out.push_back(std::move(*m));
            }
        });
        if (seen != total)
            fail(HR::invalid_stored_data);
        if (over_limit)
            fail(HR::result_limit);
        return out;
    }
    size_t occurrence_items(const std::string &h) {
        auto p = projection();
        const auto hold_ref = p.ref("hold_ref");
        const auto occurrence_count = p.scalar("occurrence_count");
        auto r = required("subathon_hold_causes", p, "hold_ref=?", {bytes(h)});
        if (ref(r, hold_ref) != h)
            fail(HR::invalid_stored_data);
        const auto n = integer(r, occurrence_count);
        collection("subathon_hold_occurrences", "hold_ref=?", {bytes(h)}, n, "ordinal");
        if (n > holds.known_occurrences_per_cause)
            fail(HR::result_limit);
        return size_t(n);
    }
    size_t resolution_items(const std::string &key) {
        auto m = mutation_meta(key);
        if (!m || m->kind != HM::resolution)
            fail(HR::invalid_stored_data);
        if (m->expected > holds.active_holds_per_result || m->entries > holds.resolution_entries)
            fail(HR::result_limit);
        size_t total = add(size_t(m->expected), size_t(m->entries));
        total = add(total, size_t(m->entries));
        auto np = projection();
        const auto n_mutation = np.ref("mutation_ref");
        const auto n_hold = np.ref("hold_ref");
        const auto n_replacement = np.ref("replacement_hold_ref");
        const auto n_detection = np.ref("replacement_detection_ref");
        keyed("subathon_hold_resolution_entries", np, "mutation_ref=?", {bytes(key)}, "hold_ref",
              n_hold, [&](const SqlRow &r) {
                  if (ref(r, n_mutation) != key || null(r, n_replacement) != null(r, n_detection))
                      fail(HR::invalid_stored_data);
                  if (!null(r, n_replacement)) {
                      const auto h = ref(r, n_replacement), d = ref(r, n_detection);
                      auto tp = projection();
                      const auto target_hold = tp.ref("hold_ref");
                      auto target =
                          required("subathon_hold_detections", tp, "mutation_ref=?", {bytes(d)});
                      if (ref(target, target_hold) != h)
                          fail(HR::invalid_stored_data);
                      total = add(total, add(1, occurrence_items(h)));
                  }
              });
        return total;
    }
    size_t view_items(const Metadata &m) {
        auto total = occurrence_items(m.current.locator.hold_ref);
        if (m.current.locator.version_ref != m.first.locator.version_ref) {
            auto event = mutation_meta(m.current.producer_mutation_ref);
            if (!event)
                fail(HR::invalid_stored_data);
            if (event->kind == HM::resolution)
                total = add(total, resolution_items(event->ref));
        }
        return total;
    }
    std::optional<ApplicationHoldView> find_output(const std::string &h) {
        auto m = metadata(h);
        if (!m)
            return {};
        if (view_items(*m) > size_t(holds.result_items))
            fail(HR::result_limit);
        return find(h, &*m);
    }
    ApplicationHoldActiveSet active(const ApplicationHoldSubject &s,
                                    review_detail::ActiveHoldReadCost *cost = nullptr) {
        const auto remaining = [&] {
            return detail::ContributionReviewWriterAccess::remaining(session_);
        };
        const auto before = cost ? remaining() : detail::ReviewReadCost{};
        const auto active = active_metadata(s);
        if (cost)
            cost->metadata = before - remaining();
        ApplicationHoldActiveSet out{s, {}};
        size_t total = active.size();
        for (const auto &m : active)
            total = add(total, view_items(m));
        if (total > size_t(holds.result_items))
            fail(HR::result_limit);
        out.holds.reserve(active.size());
        for (const auto &m : active) {
            auto h = find(m.current.locator.hold_ref, &m);
            if (!h)
                fail(HR::invalid_stored_data);
            out.holds.push_back(std::move(*h));
        }
        if (cost)
            cost->full = before - remaining();
        return out;
    }
    ApplicationHoldHistoryResult history(const ApplicationHoldHistoryQuery &q) {
        auto m = metadata(q.hold_ref);
        if (!m)
            return {SqliteHoldHistoryDisposition::missing_hold, {}};
        if (q.checked_version_ref && *q.checked_version_ref != m->current.locator.version_ref)
            return {SqliteHoldHistoryDisposition::stale_history, {}};
        if (q.after_position != 0 &&
            !one("subathon_hold_versions",
                 [&] {
                     auto p = projection();
                     p.scalar("position");
                     return p;
                 }(),
                 "hold_ref=? AND position=?", {bytes(q.hold_ref), qint64(q.after_position)}))
            return {SqliteHoldHistoryDisposition::cursor_conflict, {}};
        ApplicationHoldHistoryPage page{q.hold_ref, m->current.locator.version_ref, {}, {}, false};
        auto vp = projection();
        const auto ve = version_entries(vp);
        auto rows = execute(
            vp.select("FROM main.subathon_hold_versions WHERE hold_ref=? AND position>? "
                      "ORDER BY position LIMIT ?",
                      {bytes(q.hold_ref), qint64(q.after_position), qint64(q.page_count + 1)}));
        const auto take = std::min(q.page_count, rows.size());
        size_t total = size_t(take);
        std::optional<size_t> cause_items;
        for (qsizetype i = 0; i < take; ++i) {
            shape(rows[i], 8);
            auto v = read_version(rows[i], ve, q.hold_ref);
            auto event = mutation_meta(v.producer_mutation_ref);
            if (!event)
                fail(HR::invalid_stored_data);
            if (event->kind == HM::detection) {
                if (!cause_items)
                    cause_items = occurrence_items(q.hold_ref);
                total = add(total, *cause_items);
            } else
                total = add(total, resolution_items(event->ref));
        }
        if (total > size_t(holds.result_items))
            fail(HR::result_limit);
        page.entries.reserve(size_t(take));
        // One immutable cause and one complete metadata audit qualify this page.
        // Each returned event still owns its own copy; no caller budget is reset.
        std::optional<ApplicationHoldCause> checked_cause;
        for (qsizetype i = 0; i < take; ++i) {
            shape(rows[i], 8);
            auto v = read_version(rows[i], ve, q.hold_ref);
            auto event = mutation_meta(v.producer_mutation_ref);
            if (!event)
                fail(HR::invalid_stored_data);
            ApplicationHoldHistoryEntry e;
            e.version = v;
            if (event->kind == HM::detection) {
                if (!checked_cause)
                    checked_cause = full_cause(q.hold_ref);
                e.event = full_detection(event->ref, &*m, &*checked_cause);
            } else
                e.event = full_resolution(event->ref);
            page.entries.push_back(std::move(e));
        }
        page.has_more = rows.size() > q.page_count;
        if (page.has_more)
            page.next_position = page.entries.back().version.position;
        return {SqliteHoldHistoryDisposition::ready, std::move(page)};
    }
    ApplicationHoldMutationResult normal(HD d) { return {d, {}}; }
    ApplicationHoldMutationResult normal(HD d, const std::string &key, HM kind,
                                         std::vector<HV> versions) {
        return {d, ApplicationHoldMutationOutcome{key, kind, std::move(versions)}};
    }
    template <class T>
    std::optional<ApplicationHoldMutationResult> replay(const std::string &key, HM kind,
                                                        const T &request) {
        auto m = mutation_meta(key);
        if (!m)
            return {};
        if (m->kind == HM::detection) {
            auto old = full_detection(key);
            if constexpr (std::is_same_v<T, ApplicationHoldDetection>) {
                if (kind == HM::detection && hold_detail::same(old, request))
                    return normal(HD::already_recorded, key, HM::detection,
                                  {version(old.cause.hold_ref, old.request.proposed_version_ref)});
            }
        } else {
            auto old = full_resolution(key);
            if constexpr (std::is_same_v<T, ApplicationHoldResolutionBatch>) {
                if (kind == HM::resolution && hold_detail::same(old.request, request))
                    return normal(HD::already_recorded, key, HM::resolution,
                                  std::move(old.produced_versions));
            }
        }
        return normal(HD::mutation_conflict);
    }
    using Prepared = std::pair<SqlStatement, bool>;
    void append(std::vector<Prepared> &out, const QString &t, const QStringList &c, Values values) {
        out.emplace_back(insertion(t, c, std::move(values)), false);
    }
    static QVariant optional_value(const std::optional<std::string> &s) {
        return s ? QVariant(bytes(*s)) : QVariant{};
    }
    template <class T> static QVariant optional_number(const std::optional<T> &n) {
        return n ? QVariant(qint64(*n)) : QVariant{};
    }
    static QVariant optional_enum(const auto &n) { return n ? QVariant(int(*n)) : QVariant{}; }
    static QVariant id_value(const std::optional<ApplicationPlanKey> &p) {
        return p ? QVariant(encode_plan_revision_uint64(p->revision)) : QVariant{};
    }
    void prepare_observation(std::vector<Prepared> &out, const QString &t, const QStringList &cols,
                             const std::string &key, const ApplicationHoldObservation &o) {
        append(out, t, cols,
               {bytes(key), optional_value(o.persisted_state_token), bytes(o.annotation.format_ref),
                o.annotation.document, optional_value(o.policy_revision_ref),
                optional_value(o.permission_revision_ref), optional_value(o.actor_ref),
                optional_value(o.decision_ref), optional_number(o.observed_utc_ms),
                optional_number(o.elapsed_ms)});
    }
    void prepare_detection_registry(std::vector<Prepared> &out, const ApplicationHoldDetection &d) {
        Values v{bytes(d.request.mutation_ref),
                 0,
                 tag(d.cause.source.subject),
                 encode_plan_revision_uint64(subject_id(d.cause.source.subject)),
                 qint64(0),
                 qint64(1)};
        while (v.size() < hold_mutations_columns.size())
            v.append(QVariant{});
        append(out, "subathon_hold_mutations", hold_mutations_columns, std::move(v));
    }
    void prepare_cause(std::vector<Prepared> &out, const ApplicationHoldCause &c,
                       const std::string &first) {
        const auto &s = c.source;
        const auto &p = c.plan_evidence;
        Values v{bytes(c.hold_ref),
                 tag(s.subject),
                 encode_plan_revision_uint64(subject_id(s.subject)),
                 tag(s.subject) == 0 ? QVariant(encode_plan_revision_uint64(subject_id(s.subject)))
                                     : QVariant{},
                 encode_plan_revision_uint64(s.receipt_id.value),
                 optional_value(s.event_ref),
                 optional_value(s.parent_event_ref),
                 optional_value(s.root_event_ref),
                 bytes(s.configuration_ref),
                 bytes(s.arrival_context_ref),
                 bytes(c.command.operation.operation_scope),
                 bytes(c.command.operation.operation_ref),
                 bytes(c.command.intent.format_ref),
                 c.command.intent.document,
                 int(c.kind),
                 optional_value(c.supersedes_hold_ref),
                 bytes(first),
                 int(p.kind),
                 p.plan ? QVariant(bytes(p.plan->plan_ref)) : QVariant{},
                 id_value(p.plan),
                 int(p.extent),
                 optional_enum(p.stopped_for),
                 p.failed_capture ? QVariant(bytes(p.failed_capture->format_ref)) : QVariant{},
                 p.failed_capture ? QVariant(p.failed_capture->document) : QVariant{},
                 qint64(p.occurrences.size())};
        if (c.failure) {
            const auto &f = *c.failure;
            v.append(int(f.stage));
            v.append(optional_number(f.failing_ordinal));
            v.append(optional_value(f.failing_target_ref));
            if (f.attempted_units) {
                auto e = encode_plan_exact(*f.attempted_units, limits_.component_bytes);
                v.append(e.numerator);
                v.append(e.denominator);
            } else {
                v.append(QVariant{});
                v.append(QVariant{});
            }
            v.append(bytes(f.annotation.format_ref));
            v.append(f.annotation.document);
        } else
            for (int n = 0; n < 7; ++n)
                v.append(QVariant{});
        if (c.timer) {
            const auto &t = *c.timer;
            v.append(qint64(t.request_ordinal));
            v.append(int(t.component_kind));
            v.append(qint64(t.request_units));
            v.append(int(t.deficit_policy));
            v.append(int(t.deficit_disposition));
            v.append(qint64(t.unapplied_units));
            v.append(optional_enum(t.composition));
            v.append(bytes(t.composition_decision.format_ref));
            v.append(t.composition_decision.document);
        } else
            for (int n = 0; n < 9; ++n)
                v.append(QVariant{});
        v.append(optional_value(c.missing_policy_reason));
        if (c.timer && c.timer->associated) {
            const auto &a = *c.timer->associated;
            v.append(bytes(a.operation.operation_scope));
            v.append(bytes(a.operation.operation_ref));
            v.append(qint64(a.request_ordinal));
        } else
            for (int n = 0; n < 3; ++n)
                v.append(QVariant{});
        append(out, "subathon_hold_causes", hold_causes_columns, std::move(v));
        prepare_observation(out, "subathon_hold_cause_observations",
                            hold_cause_observations_columns, c.hold_ref, c.first_observation);
        for (const auto &o : p.occurrences) {
            Values values{bytes(c.hold_ref),
                          qint64(o.ordinal),
                          optional_value(o.action_ref),
                          optional_value(o.action_version_ref),
                          optional_value(o.rule_ref),
                          optional_value(o.target_ref),
                          optional_enum(o.unit)};
            if (o.attempted_units) {
                auto e = encode_plan_exact(*o.attempted_units, limits_.component_bytes);
                values.append(e.numerator);
                values.append(e.denominator);
            } else {
                values.append(QVariant{});
                values.append(QVariant{});
            }
            values.append(optional_number(o.finalized_units));
            values.append(optional_value(o.explanation));
            append(out, "subathon_hold_occurrences", hold_occurrences_columns, std::move(values));
        }
    }
    void prepare_detection(std::vector<Prepared> &out, const ApplicationHoldDetection &d) {
        const auto &r = d.request;
        append(out, "subathon_hold_detections", hold_detections_columns,
               {bytes(r.mutation_ref), bytes(d.cause.hold_ref),
                optional_value(r.expected_version_ref), bytes(r.proposed_version_ref),
                bytes(r.audit.format_ref), r.audit.document});
        prepare_observation(out, "subathon_hold_detection_observations",
                            hold_detection_observations_columns, r.mutation_ref, r.observation);
    }
    void prepare_version(std::vector<Prepared> &out, const HV &v) {
        append(out, "subathon_hold_versions", hold_versions_columns,
               {bytes(v.locator.hold_ref), bytes(v.locator.version_ref), qint64(v.position),
                optional_value(v.parent_version_ref), int(v.state), bytes(v.producer_mutation_ref),
                v.replacement ? QVariant(bytes(v.replacement->hold_ref)) : QVariant{},
                v.replacement ? QVariant(bytes(v.replacement->detection_ref)) : QVariant{}});
    }
    void prepare_head(std::vector<Prepared> &out, const HV &v,
                      const std::optional<Metadata> &previous) {
        if (previous)
            out.emplace_back(
                SqlStatement{
                    "UPDATE main.subathon_hold_heads SET version_ref=?,version_count=? WHERE "
                    "hold_ref=? AND version_ref=? AND version_count=?",
                    {bytes(v.locator.version_ref), qint64(v.position), bytes(v.locator.hold_ref),
                     bytes(previous->current.locator.version_ref), qint64(previous->count)}},
                false);
        else
            append(out, "subathon_hold_heads", hold_heads_columns,
                   {bytes(v.locator.hold_ref), bytes(v.locator.version_ref), qint64(v.position)});
        out.emplace_back(SqlStatement{"SELECT changes()", {}}, true);
    }
    void write(std::vector<Prepared> out) {
        wrote_ = true;
        for (const auto &[statement, check] : out) {
            const auto rows = execute(statement);
            if (check && (rows.size() != 1 || rows.front().size() != 1 ||
                          (rows.front().front().metaType().id() != QMetaType::Int &&
                           rows.front().front().metaType().id() != QMetaType::LongLong) ||
                          rows.front().front().toLongLong() != 1))
                fail(HR::invalid_stored_data);
        }
    }
    void incoming_detection_references(const ApplicationHoldDetection &d) {
        source_references(d.cause, true);
        known_state(d.request.observation.persisted_state_token, true);
    }
    bool reserved_financial_hold(const std::string &hold_ref) {
        return financial_sql::selected(session_) &&
               one("subathon_financial_refunds", refs<1>({"hold_ref"}).projection, "hold_ref=?",
                   {bytes(hold_ref)});
    }
    ApplicationHoldMutationResult record(const ApplicationHoldDetection &d) {
        if (auto r = replay(d.request.mutation_ref, HM::detection, d))
            return *r;
        if (reserved_financial_hold(d.cause.hold_ref))
            return normal(HD::hold_conflict);
        auto old = metadata(d.cause.hold_ref);
        if (old) {
            auto selected = find(d.cause.hold_ref);
            if (!selected)
                fail(HR::invalid_stored_data);
            if (old->current.state == HS::resolved)
                return normal(HD::closed_hold);
            if (!hold_detail::same(selected->cause, d.cause))
                return normal(HD::hold_conflict);
            if (d.request.expected_version_ref != std::optional{old->current.locator.version_ref})
                return normal(HD::stale_version);
            if (one("subathon_hold_versions", refs<1>({"version_ref"}).projection,
                    "hold_ref=? AND version_ref=?",
                    {bytes(d.cause.hold_ref), bytes(d.request.proposed_version_ref)}))
                return normal(HD::version_conflict);
        } else if (d.request.expected_version_ref)
            return normal(HD::stale_version);
        if (d.cause.supersedes_hold_ref) {
            auto before = metadata(*d.cause.supersedes_hold_ref);
            if (!before)
                reference_failure(true, true);
            if (!hold_detail::same(before->anchor.subject, d.cause.source.subject))
                reference_failure(true);
            if (before->current.state == HS::active)
                return normal(HD::hold_conflict);
        }
        incoming_detection_references(d);
        if (old && old->count == std::numeric_limits<qint64>::max())
            fail(HR::sequence_exhausted);
        HV v{{d.cause.hold_ref, d.request.proposed_version_ref},
             old ? old->count + 1 : 1,
             d.request.expected_version_ref,
             HS::active,
             d.request.mutation_ref,
             {}};
        auto result = normal(HD::recorded, d.request.mutation_ref, HM::detection, {v});
        returned(result);
        std::vector<Prepared> out;
        prepare_detection_registry(out, d);
        if (!old)
            prepare_cause(out, d.cause, d.request.mutation_ref);
        prepare_detection(out, d);
        prepare_version(out, v);
        prepare_head(out, v, old);
        write(std::move(out));
        return result;
    }
    void prepare_resolution_registry(std::vector<Prepared> &out,
                                     const ApplicationHoldResolutionBatch &b) {
        Values v{bytes(b.mutation_ref),
                 1,
                 tag(b.subject),
                 encode_plan_revision_uint64(subject_id(b.subject)),
                 qint64(b.expected_active.size()),
                 qint64(b.entries.size()),
                 bytes(b.actor_ref),
                 bytes(b.decision_ref),
                 bytes(b.reason),
                 bytes(b.options.format_ref),
                 b.options.document};
        if (b.application) {
            const auto &a = *b.application;
            v.append(int(a.kind));
            v.append(bytes(a.operation.operation_scope));
            v.append(bytes(a.operation.operation_ref));
            v.append(encode_plan_revision_uint64(a.receipt_id.value));
            v.append(bytes(a.plan.plan_ref));
            v.append(encode_plan_revision_uint64(a.plan.revision));
            if (a.held_origin) {
                const auto &h = *a.held_origin;
                v.append(bytes(h.version.hold_ref));
                v.append(bytes(h.version.version_ref));
                v.append(qint64(h.request_ordinal));
                v.append(int(h.component_kind));
                v.append(optional_number(h.remaining_units));
            } else
                for (int n = 0; n < 5; ++n)
                    v.append(QVariant{});
        } else
            for (int n = 0; n < 11; ++n)
                v.append(QVariant{});
        append(out, "subathon_hold_mutations", hold_mutations_columns, std::move(v));
    }
    // One financial hold candidate of the subject; main projected the bare `f.hold_ref`,
    // so the guard adds its companions after main's cell (C1 baseline shape).
    SqlStatement financial_hold_candidate(const ApplicationHoldSubject &s) {
        auto p = guarded_sql::Projection::bare(bounds(), 1);
        p.ref("f.hold_ref");
        return p.select((financial_sql::hold_candidates_for_subject + " LIMIT 1").trimmed(),
                        {encode_plan_revision_uint64(subject_id(s))});
    }
    ApplicationHoldMutationResult
    resolve(const ApplicationHoldResolutionBatch &b, bool mixed_set_checked = false,
            const review_detail::LinkedReviewReads *review = nullptr) {
        if (auto r = replay(b.mutation_ref, HM::resolution, b))
            return *r;
        // The checked financial owner resolves linked batches with unproven financial closures.
        if (!mixed_set_checked && b.application &&
            std::holds_alternative<core::ContributionId>(b.subject.id) &&
            financial_sql::selected(session_) &&
            !execute(financial_hold_candidate(b.subject)).empty())
            return normal(HD::stale_active_set);
        const auto active = active_metadata(b.subject);
        if (active.size() != b.expected_active.size() ||
            !std::equal(active.begin(), active.end(), b.expected_active.begin(),
                        [](const auto &a, const auto &v) {
                            return a.current.locator.hold_ref == v.hold_ref &&
                                   a.current.locator.version_ref == v.version_ref;
                        }))
            return normal(HD::stale_active_set);
        std::vector<std::optional<Metadata>> previous;
        previous.reserve(b.entries.size());
        std::vector<HV> produced;
        produced.reserve(add(b.entries.size(), b.entries.size()));
        for (const auto &e : b.entries) {
            const auto checked = std::ranges::find_if(
                active, [&](const auto &m) { return m.current.locator.hold_ref == e.hold_ref; });
            const auto other = checked == active.end() ? metadata(e.hold_ref) : std::nullopt;
            const auto *m = checked != active.end() ? &*checked : (other ? &*other : nullptr);
            if (!m)
                return normal(HD::missing_hold);
            if (m->current.state == HS::resolved)
                return normal(HD::closed_hold);
            if (m->current.locator.version_ref != e.expected_version_ref)
                return normal(HD::stale_version);
            if (one("subathon_hold_versions", refs<1>({"version_ref"}).projection,
                    "hold_ref=? AND version_ref=?",
                    {bytes(e.hold_ref), bytes(e.proposed_version_ref)}))
                return normal(HD::version_conflict);
            if (!hold_detail::same(m->anchor.subject, b.subject))
                reference_failure(true);
            if (m->count == std::numeric_limits<qint64>::max())
                fail(HR::sequence_exhausted);
            previous.push_back(*m);
            HV v{{e.hold_ref, e.proposed_version_ref},
                 m->count + 1,
                 e.expected_version_ref,
                 HS::resolved,
                 b.mutation_ref,
                 {}};
            if (e.replacement)
                v.replacement = ApplicationHoldReplacementLocator{
                    e.replacement->cause.hold_ref, e.replacement->request.mutation_ref};
            produced.push_back(std::move(v));
            if (e.replacement)
                produced.push_back(
                    {{e.replacement->cause.hold_ref, e.replacement->request.proposed_version_ref},
                     1,
                     {},
                     HS::active,
                     e.replacement->request.mutation_ref,
                     {}});
        }
        for (const auto &e : b.entries)
            if (e.replacement) {
                const auto &d = *e.replacement;
                if (reserved_financial_hold(d.cause.hold_ref))
                    return normal(HD::replacement_conflict);
                if (auto old = mutation_meta(d.request.mutation_ref)) {
                    if (old->kind == HM::detection)
                        (void)full_detection(old->ref);
                    else
                        (void)full_resolution(old->ref);
                    return normal(old->kind == HM::resolution ? HD::mutation_conflict
                                                              : HD::replacement_conflict);
                }
                if (metadata(d.cause.hold_ref))
                    return normal(HD::replacement_conflict);
            }
        if (b.application) {
            if (b.entries.size() != active.size() ||
                std::any_of(b.entries.begin(), b.entries.end(),
                            [](const auto &e) { return bool(e.replacement); }) ||
                std::any_of(active.begin(), active.end(), [&](const auto &x) {
                    return std::none_of(b.entries.begin(), b.entries.end(), [&](const auto &e) {
                        return x.current.locator.hold_ref == e.hold_ref;
                    });
                }))
                reference_failure(true);
        }
        for (const auto &e : b.entries)
            if (e.replacement)
                incoming_detection_references(*e.replacement);
        application_link(b, true, review);
        auto result = normal(HD::recorded, b.mutation_ref, HM::resolution, produced);
        returned(result);
        std::vector<Prepared> out;
        prepare_resolution_registry(out, b);
        for (const auto &e : b.entries)
            if (e.replacement)
                prepare_detection_registry(out, *e.replacement);
        for (const auto &e : b.entries)
            if (e.replacement) {
                prepare_cause(out, e.replacement->cause, e.replacement->request.mutation_ref);
                prepare_detection(out, *e.replacement);
            }
        // Replacement initial versions exist before old resolved versions name them.
        for (const auto &v : produced)
            if (v.state == HS::active)
                prepare_version(out, v);
        for (const auto &v : produced)
            if (v.state == HS::resolved)
                prepare_version(out, v);
        for (const auto &e : b.expected_active)
            append(out, "subathon_hold_resolution_expected", hold_resolution_expected_columns,
                   {bytes(b.mutation_ref), bytes(e.hold_ref), bytes(e.version_ref)});
        for (const auto &e : b.entries)
            append(out, "subathon_hold_resolution_entries", hold_resolution_entries_columns,
                   {bytes(b.mutation_ref), bytes(e.hold_ref), bytes(e.expected_version_ref),
                    bytes(e.proposed_version_ref), bytes(e.decision.format_ref),
                    e.decision.document,
                    e.replacement ? QVariant(bytes(e.replacement->cause.hold_ref)) : QVariant{},
                    e.replacement ? QVariant(bytes(e.replacement->request.mutation_ref))
                                  : QVariant{}});
        size_t index = 0;
        for (size_t i = 0; i < b.entries.size(); ++i) {
            prepare_head(out, produced[index++], previous[i]);
            if (b.entries[i].replacement)
                prepare_head(out, produced[index++], {});
        }
        write(std::move(out));
        return result;
    }
};
class SelectedHoldMetadata : public SelectedMetadata {
  public:
    SqliteHoldLimits holds;
    explicit SelectedHoldMetadata(const SqliteWorkSession &s, SqliteHoldLimits l)
        : SelectedMetadata(s, l.references), holds(l) {}
    // Hold output has its own independent byte/item ceilings. The source/profile
    // budgets in SelectedMetadata remain the complete supplied bundle profile.
    void hold_charge(Budget &b, size_t bytes_, size_t items = 0) {
        add(b.bytes, bytes_, size_t(holds.owned_bytes));
        add(b.items, items, size_t(holds.result_items));
    }
    void hold_row(Budget &b, const SqlRow &r, std::initializer_list<int> fields, size_t fixed = 0) {
        hold_charge(b, fixed);
        hold_charge(b, sum(r, fields));
    }
    std::map<std::pair<std::string, std::string>, SqlRow> version_plans;
    SqlRow version_meta(const std::string &h, const std::string &v) {
        const auto key = std::pair{h, v};
        if (auto it = version_plans.find(key); it != version_plans.end())
            return it->second;
        auto row = required_meta("subathon_hold_versions", hold_versions_columns, "rriRirRR",
                                 "hold_ref=? AND version_ref=?", {bytes(h), bytes(v)});
        version_plans.emplace(key, row);
        return row;
    }
    void version_output(Budget &out, const SqlRow &r) {
        hold_row(out, r, {0, 1, 2, 3, 5, 6, 7}, 1);
    }
    void observation_meta(Budget &out, const QString &t, const QString &key,
                          const std::string &ref) {
        const auto &cols = t == "subathon_hold_cause_observations"
                               ? hold_cause_observations_columns
                               : hold_detection_observations_columns;
        auto r = required_meta(t, cols, "rRrvRRRRII", key + "=?", {bytes(ref)});
        hold_row(out, r, {1, 2, 3, 4, 5, 6, 7, 8, 9});
        if (!null(r, 1)) {
            const auto token = refs<1>({"persisted_state_token"});
            auto route_ = route(t, token.projection, key + "=?", {bytes(ref)});
            state_source(string(route_, token.entries[0], true));
        }
    }
    std::map<std::string, Budget> detection_plans, cause_plans;
    void detection(Budget &result, const std::string &h, const std::string &d) {
        if (auto it = detection_plans.find(d); it != detection_plans.end()) {
            hold_charge(result, it->second.bytes, it->second.items);
            return;
        }
        Budget out;
        auto r = required_meta("subathon_hold_detections", hold_detections_columns, "rrRrrv",
                               "mutation_ref=?", {bytes(d)});
        hold_row(out, r, {0, 2, 3, 4, 5});
        required_meta("subathon_hold_mutations", hold_mutations_columns, "riiuiiRRVRVIRRURURRIII",
                      "mutation_ref=?", {bytes(d)});
        observation_meta(out, "subathon_hold_detection_observations", "mutation_ref", d);
        const auto keys = refs<2>({"hold_ref", "proposed_version_ref"});
        auto v = route("subathon_hold_detections", keys.projection, "mutation_ref=?", {bytes(d)});
        if (string(v, keys.entries[0], true) != h)
            throw Failure::invalid_data;
        version_meta(h, string(v, keys.entries[1], true));
        detection_plans.emplace(d, out);
        hold_charge(result, out.bytes, out.items);
    }
    void cause(Budget &result, const std::string &h) {
        if (auto it = cause_plans.find(h); it != cause_plans.end()) {
            hold_charge(result, it->second.bytes, it->second.items);
            return;
        }
        Budget out;
        auto r = required_meta("subathon_hold_causes", hold_causes_columns,
                               "riuUuRRRrrrrrviRriRUiIRViIIRCCRVIIIIIIIRVVRRI", "hold_ref=?",
                               {bytes(h)});
        // Source subject includes its one-byte variant tag. Stored first-detection
        // locator and occurrence_count are validation metadata, not returned fields.
        hold_row(out, r, {0,  2,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 15, 18, 19, 22,
                          23, 26, 27, 28, 29, 30, 31, 32, 34, 37, 39, 40, 41, 42, 43, 44},
                 1);
        for (int i : {14, 17, 20, 21, 25, 33, 35, 36, 38})
            if (!null(r, i))
                hold_charge(out, 1);
        auto n = integer(r, 24);
        if (n < 0)
            throw Failure::invalid_data;
        auto occurrences =
            rows("subathon_hold_occurrences", hold_occurrences_columns, "riRRRRICCIV", "hold_ref=?",
                 {bytes(h)}, holds.known_occurrences_per_cause);
        if (n != occurrences.size())
            throw Failure::invalid_data;
        hold_charge(out, 0, size_t(n));
        for (const auto &o : occurrences) {
            hold_row(out, o, {1, 2, 3, 4, 5, 7, 8, 9, 10});
            if (!null(o, 6))
                hold_charge(out, 1);
        }
        observation_meta(out, "subathon_hold_cause_observations", "hold_ref", h);
        auto lp = projection();
        const auto configuration_ref = lp.ref("configuration_ref");
        const auto arrival_context_ref = lp.ref("arrival_context_ref");
        const auto source_receipt = lp.id("source_receipt_id");
        const auto subject_kind = lp.scalar("subject_kind");
        const auto subject = lp.id("subject_id");
        const auto plan_ref = lp.ref("plan_ref");
        const auto plan_revision = lp.id("plan_revision");
        const auto associated_scope = lp.ref("associated_scope");
        const auto associated_ref = lp.ref("associated_ref");
        auto links = route("subathon_hold_causes", lp, "hold_ref=?", {bytes(h)});
        retained(string(links, configuration_ref, true));
        retained(string(links, arrival_context_ref, true), true);
        receipt(ReceiptId{id(links, source_receipt, true)});
        if (integer(links, subject_kind) == 0) {
            contribution(ContributionId{id(links, subject)}, true);
            observation_source(ReceiptId{id(links, source_receipt, true)});
        }
        if (!null(links, plan_ref))
            plan_source({string(links, plan_ref, true), id(links, plan_revision, true)});
        if (!null(links, associated_scope))
            application(
                {string(links, associated_scope, true), string(links, associated_ref, true)});
        cause_plans.emplace(h, out);
        hold_charge(result, out.bytes, out.items);
    }
    void anchor_meta(const std::string &h) {
        required_meta("subathon_hold_causes",
                      {"hold_ref", "subject_kind", "subject_id", "contribution_id",
                       "first_detection_ref", "supersedes_hold_ref"},
                      "riuUrR", "hold_ref=?", {bytes(h)});
    }
    void resolution(Budget &out, const std::string &d) {
        auto r = required_meta("subathon_hold_mutations", hold_mutations_columns,
                               "riiuiiRRVRVIRRURURRIII", "mutation_ref=?", {bytes(d)});
        const auto expected = integer(r, 4), entries = integer(r, 5);
        if (expected < 0 || entries < 1)
            throw Failure::invalid_data;
        auto es = rows("subathon_hold_resolution_expected", hold_resolution_expected_columns, "rrr",
                       "mutation_ref=?", {bytes(d)}, holds.active_holds_per_result);
        auto ns = rows("subathon_hold_resolution_entries", hold_resolution_entries_columns,
                       "rrrrrvRR", "mutation_ref=?", {bytes(d)}, holds.resolution_entries);
        if (es.size() != expected || ns.size() != entries)
            throw Failure::invalid_data;
        hold_row(out, r, {0, 3, 6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 17, 18, 19, 21}, 1);
        if (!null(r, 11))
            hold_charge(out, 1);
        if (!null(r, 20))
            hold_charge(out, 1);
        hold_charge(out, 0, size_t(expected) + size_t(entries));
        for (const auto &e : es)
            hold_row(out, e, {1, 2});
        for (const auto &e : ns)
            hold_row(out, e, {1, 2, 3, 4, 5});
        // All routing columns have been type/byte admitted above. Read only those
        // bounded keys; documents remain unowned until the whole plan completes.
        const auto expected_keys = refs<3>({"mutation_ref", "hold_ref", "version_ref"});
        auto er = execute(
            expected_keys.projection.select("FROM main.subathon_hold_resolution_expected WHERE "
                                            "mutation_ref=? ORDER BY hold_ref LIMIT ?",
                                            {bytes(d), qint64(holds.active_holds_per_result + 1)}));
        for (const auto &e : er) {
            const auto h = string(e, expected_keys.entries[1], true);
            anchor_meta(h);
            version_meta(h, string(e, expected_keys.entries[2], true));
        }
        const auto entry_keys = refs<5>({"hold_ref", "expected_version_ref", "proposed_version_ref",
                                         "replacement_hold_ref", "replacement_detection_ref"});
        const auto &[n_hold, n_expected, n_proposed, n_replacement, n_detection] =
            entry_keys.entries;
        auto nr =
            execute(entry_keys.projection.select("FROM main.subathon_hold_resolution_entries WHERE "
                                                 "mutation_ref=? ORDER BY hold_ref LIMIT ?",
                                                 {bytes(d), qint64(holds.resolution_entries + 1)}));
        for (const auto &e : nr) {
            const auto h = string(e, n_hold, true);
            anchor_meta(h);
            version_meta(h, string(e, n_expected, true));
            auto produced = version_meta(h, string(e, n_proposed, true));
            version_output(out, produced);
            hold_charge(out, 0, 1);
            if (!null(e, n_replacement)) {
                const auto next = string(e, n_replacement, true),
                           det = string(e, n_detection, true);
                cause(out, next);
                detection(out, next, det);
                const auto proposed = refs<1>({"proposed_version_ref"});
                auto dr = route("subathon_hold_detections", proposed.projection, "mutation_ref=?",
                                {bytes(det)});
                version_output(out, version_meta(next, string(dr, proposed.entries[0], true)));
                hold_charge(out, 0, 1);
            }
        }
        if (!null(r, 12)) {
            const auto link = refs<2>({"application_scope", "application_ref"});
            auto app =
                route("subathon_hold_mutations", link.projection, "mutation_ref=?", {bytes(d)});
            application({string(app, link.entries[0], true), string(app, link.entries[1], true)});
            // Owning application-link invariants inspect each directly selected cause.
            for (const auto &e : nr) {
                Budget local;
                cause(local, string(e, n_hold, true));
            }
        }
    }
    bool view(const std::string &h) {
        auto root = rows("subathon_hold_causes", {"hold_ref"}, "r", "hold_ref=?", {bytes(h)});
        if (root.isEmpty())
            return false;
        Budget out;
        cause(out, h);
        auto head = required_meta("subathon_hold_heads", hold_heads_columns, "rri", "hold_ref=?",
                                  {bytes(h)});
        auto first = required_meta("subathon_hold_versions", hold_versions_columns, "rriRirRR",
                                   "hold_ref=? AND position=1", {bytes(h)});
        const auto version_key = refs<1>({"version_ref"});
        const auto version_ref = version_key.entries[0];
        auto firstkey = route("subathon_hold_versions", version_key.projection,
                              "hold_ref=? AND position=1", {bytes(h)});
        version_plans.emplace(std::pair{h, string(firstkey, version_ref, true)}, first);
        auto hr = route("subathon_hold_heads", version_key.projection, "hold_ref=?", {bytes(h)});
        auto cr = version_meta(h, string(hr, version_ref, true));
        version_output(out, first);
        version_output(out, cr);
        const auto detection_key = refs<1>({"first_detection_ref"});
        auto keys =
            route("subathon_hold_causes", detection_key.projection, "hold_ref=?", {bytes(h)});
        const auto d = string(keys, detection_key.entries[0], true);
        detection(out, h, d);
        const auto chain = refs<3>({"parent_version_ref", "mutation_ref", "version_ref"});
        const auto &[c_parent, c_mutation, c_version] = chain.entries;
        auto current =
            route("subathon_hold_versions", chain.projection, "hold_ref=? AND version_ref=?",
                  {bytes(h), bytes(string(hr, version_ref, true))});
        if (!null(current, c_parent))
            version_meta(h, string(current, c_parent, true));

        if (string(firstkey, version_ref, true) != string(current, c_version, true)) {
            hold_charge(out, 1); // current_event variant discriminator
            const auto producer = string(current, c_mutation, true);
            auto m = required_meta("subathon_hold_mutations", {"mutation_kind"}, "i",
                                   "mutation_ref=?", {bytes(producer)});
            if (integer(m, 0) == 0)
                detection(out, h, producer);
            else
                resolution(out, producer);
        }
        (void)head;
        return true;
    }
};
} // namespace
MigrationManifest application_hold_repository_manifest() { return hold_detail::make_manifest(); }
SqliteApplicationHoldStore::SqliteApplicationHoldStore(SqliteWorkSession s, SqliteHoldLimits l)
    : session_(std::move(s)), limits_(l) {}
std::optional<ApplicationHoldView> SqliteApplicationHoldStore::find(const std::string &h) const {
    hold_detail::validate_find(h, limits_);
    HoldAccess a(session_, limits_);
    return a.guarded([&] {
        auto v = a.find_output(h);
        a.returned(v);
        return v;
    });
}
ApplicationHoldActiveSet SqliteApplicationHoldStore::active(const ApplicationHoldSubject &s) const {
    hold_detail::validate_active(s, limits_);
    HoldAccess a(session_, limits_);
    return a.guarded([&] {
        auto v = a.active(s);
        a.returned(v);
        return v;
    });
}
ApplicationHoldActiveSet review_detail::read_active_holds(const SqliteWorkSession &s,
                                                          ApplicationHoldSubject subject,
                                                          ActiveHoldReadCost &cost) {
    const SqliteHoldLimits limits;
    hold_detail::validate_active(subject, limits);
    HoldAccess access(s, limits);
    return access.guarded([&] {
        auto active = access.active(subject, &cost);
        access.returned(active);
        return active;
    });
}

ApplicationHoldHistoryResult
SqliteApplicationHoldStore::history(const ApplicationHoldHistoryQuery &q) const {
    hold_detail::validate_history(q, limits_);
    HoldAccess a(session_, limits_);
    return a.guarded([&] {
        auto v = a.history(q);
        a.returned(v);
        return v;
    });
}
ApplicationHoldMutationResult
SqliteApplicationHoldStore::record_detection(const ApplicationHoldDetection &d) const {
    hold_detail::validate_detection(d, limits_);
    HoldAccess a(session_, limits_);
    return a.guarded([&] {
        auto v = a.record(d);
        a.returned(v);
        return v;
    });
}
ApplicationHoldMutationResult
SqliteApplicationHoldStore::stage_resolution(const ApplicationHoldResolutionBatch &b) const {
    hold_detail::validate_resolution(b, limits_);
    HoldAccess a(session_, limits_);
    return a.guarded([&] {
        auto v = a.resolve(b);
        a.returned(v);
        return v;
    });
}
ApplicationHoldMutationResult
stage_checked_ordinary_resolution(const SqliteWorkSession &session,
                                  const ApplicationHoldResolutionBatch &batch,
                                  const review_detail::LinkedReviewReads *review) {
    const SqliteHoldLimits limits;
    hold_detail::validate_resolution(batch, limits);
    HoldAccess access(session, limits);
    return access.guarded([&] {
        auto result = access.resolve(batch, true, review);
        access.returned(result);
        return result;
    });
}
} // namespace subathon::server

namespace subathon::server::selected_record_read {
HoldResult read_hold(const SqliteWorkSession &session, const std::string &hold_ref,
                     const SqliteHoldLimits &limits) {
    hold_detail::validate_find(hold_ref, limits);
    try {
        SelectedHoldMetadata metadata(session, limits);
        if (!metadata.view(hold_ref))
            return Failure::missing;
        HoldAccess decoder(session, limits, Access::ReadPolicy::selected);
        auto view = decoder.find(hold_ref);
        decoder.returned(view);
        if (!view)
            return Failure::missing;
        return std::move(*view);
    } catch (Failure f) {
        return f;
    }
}
} // namespace subathon::server::selected_record_read
