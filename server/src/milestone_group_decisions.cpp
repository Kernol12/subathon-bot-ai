// SPDX-License-Identifier: GPL-3.0-or-later
#include <subathon/server/milestone_group_decisions.hpp>

#include "sqlite_milestone_edit_detail.hpp"

#include <algorithm>
#include <set>
#include <tuple>

namespace subathon::server {
namespace {

using namespace milestone_sql;
namespace ed = milestone_edit_sql;
using Choice = MilestoneActionChoice;
using Mode = PausedAcceptanceMode;
using Policy = MilestoneRefundPolicy;
using Resolution = MilestoneHoldResolution;
using Cause = MilestoneHoldCause;
using Disposition = MilestonePendingDisposition;
using SkipOrigin = MilestoneSkipOrigin;
using Occurrences = std::set<std::string_view>;

constexpr std::size_t list_limit = 4096;

bool valid_evidence(const MilestoneDecisionEvidence &evidence) {
    return bounded_ref(evidence.actor_ref) && bounded_ref(evidence.decision_ref);
}

bool valid_acceptance(const PausedMilestoneAcceptance &acceptance) {
    return (acceptance.mode == Mode::normal || acceptance.mode == Mode::silent) &&
           valid_evidence(acceptance.evidence) && acceptance.choices.size() <= list_limit;
}

bool exact_choices(const PausedMilestoneAcceptance &acceptance, Occurrences affected) {
    if (acceptance.choices.size() != affected.size())
        return false;
    return std::ranges::all_of(acceptance.choices, [&](const auto &entry) {
        return (entry.choice == Choice::run || entry.choice == Choice::defer ||
                entry.choice == Choice::skip) &&
               affected.erase(entry.occurrence.ref) == 1;
    });
}

const SqlRow *unique_row(const SqlRows &rows) {
    if (rows.size() > 1)
        corrupt();
    return rows.empty() ? nullptr : &rows.front();
}

// Use exact stored bytes and a validated enum range when decoding an audit.
template <typename Enum> Enum read_enum(const QVariant &value, Enum upper) {
    const auto raw = integer(value);
    if (raw < 0 || raw > qint64(upper))
        corrupt();
    return Enum(raw);
}
// The entry decoder (C4): typeof first, then the same range.
template <typename Enum> Enum read_enum(const SqlRow &row, guarded_sql::Scalar e, Enum upper) {
    if (!stored_type(row, e, "integer"))
        corrupt();
    return read_enum(row[e.value], upper);
}

struct DecisionLane {
    QString groups = "main.subathon_milestone_groups";
    QString choices = "main.subathon_milestone_acceptance_decisions";
    QString refunds = "main.subathon_milestone_refund_decisions";
    bool edit = false;
    bool interruptions = false;
};

DecisionLane lane(const SqliteWorkSession &session, const QByteArray &key) {
    bool interruptions = false;
    const auto current = catalog(session, &interruptions);
    if (current < Catalog::decisions)
        corrupt();
    if (current == Catalog::edits) {
        if (ed::occurrence(session, key))
            return {"main.subathon_milestone_edit_occurrences",
                    "main.subathon_milestone_edit_choices",
                    "main.subathon_milestone_edit_refund_decisions", true, interruptions};
        auto p = bare(1);
        const auto order = p.scalar("queue_order");
        const auto app = session.execute(
            p.select("FROM main.subathon_milestone_groups WHERE occurrence_ref=?", {key}));
        if (const auto *row = unique_row(app))
            ed::check_application_identity(session, key, integer(*row, order));
    }
    DecisionLane result;
    result.interruptions = interruptions;
    return result;
}

Disposition disposition(const SqliteWorkSession &session, const QByteArray &occurrence,
                        const DecisionLane &selected) {
    auto p = bare(3);
    const auto released_cell = p.scalar("g.released");
    const auto skipped_cell = p.computed(
        "(EXISTS(SELECT 1 FROM " + selected.choices +
        " d WHERE d.occurrence_ref=g.occurrence_ref AND (d.choice=2 OR d.resolution=1)) OR "
        "EXISTS(SELECT 1 FROM " +
        selected.refunds +
        " d WHERE d.occurrence_ref=g.occurrence_ref AND (d.policy=2 OR d.resolution=1)))");
    const auto held_cell = p.computed(
        "(EXISTS(SELECT 1 FROM " + selected.choices +
        " d WHERE d.occurrence_ref=g.occurrence_ref AND d.choice=1 AND " + active +
        ") OR EXISTS(SELECT 1 FROM " + selected.refunds +
        " d WHERE d.occurrence_ref=g.occurrence_ref AND d.policy=1 AND " + active + "))");
    const auto rows = session.execute(
        p.select("FROM " + selected.groups + " g WHERE g.occurrence_ref=?", {occurrence}));
    const auto *row = unique_row(rows);
    if (!row)
        return Disposition::absent_or_released;
    const auto released = integer(*row, released_cell);
    if (released == 1)
        return Disposition::absent_or_released;
    if (released != 0)
        corrupt();
    if (integer((*row)[skipped_cell.value]) == 1)
        return Disposition::skipped;
    return integer((*row)[held_cell.value]) == 1 ? Disposition::held : Disposition::ready;
}

void end_other_holds(const SqliteWorkSession &session, const DecisionLane &lane,
                     const QByteArray &occurrence, SkipOrigin origin, const QByteArray &source) {
    const QList<QVariant> args{int(origin), source, occurrence};
    (void)session.execute({"UPDATE " + lane.choices +
                               " SET ended_by_skip_kind=?,ended_by_skip_ref=? WHERE "
                               "occurrence_ref=? AND choice=1 AND " +
                               active,
                           args});
    (void)session.execute({"UPDATE " + lane.refunds +
                               " SET ended_by_skip_kind=?,ended_by_skip_ref=? WHERE "
                               "occurrence_ref=? AND policy=1 AND " +
                               active,
                           args});
}

struct HoldHistory {
    std::optional<Resolution> resolution;
    std::optional<MilestoneDecisionEvidence> evidence;
    std::optional<MilestoneSkipProvenance> ended;
};

// The five hold-history cells of an acceptance or refund decision (C1 entries).
struct HistoryEntries {
    guarded_sql::Scalar resolution;
    guarded_sql::Ref actor, decision;
    guarded_sql::Scalar skip_kind;
    guarded_sql::Ref skip_ref;
};

HistoryEntries history_entries(guarded_sql::Projection &p) {
    return {p.scalar("resolution"), ref_entry(p, "resolution_actor_ref"),
            ref_entry(p, "resolution_ref"), p.scalar("ended_by_skip_kind"),
            ref_entry(p, "ended_by_skip_ref")};
}

// Every presence decision reads the typeof companion, so a withheld non-NULL cell
// refuses instead of reading as absent (C4; C7, 750.11).
HoldHistory hold_history(const SqlRow &row, const HistoryEntries &e, bool can_hold) {
    HoldHistory result;
    if (!absent(row, e.resolution)) {
        if (!can_hold || !absent(row, e.skip_kind) || !absent(row, e.skip_ref))
            corrupt();
        result.resolution = read_enum(row, e.resolution, Resolution::skip);
        result.evidence =
            MilestoneDecisionEvidence{reference(row, e.actor), reference(row, e.decision)};
    } else if (!absent(row, e.actor) || !absent(row, e.decision)) {
        corrupt();
    }
    if (!absent(row, e.skip_kind)) {
        if (!can_hold)
            corrupt();
        result.ended = MilestoneSkipProvenance{
            read_enum(row, e.skip_kind, SkipOrigin::refund_policy), reference(row, e.skip_ref)};
    } else if (!absent(row, e.skip_ref)) {
        corrupt();
    }
    return result;
}

void validate_skip_source(const SqliteWorkSession &session, const DecisionLane &selected,
                          const QByteArray &occurrence, const HoldHistory &history) {
    if (!selected.edit || !history.ended)
        return;
    const auto &ending = *history.ended;
    const auto deferred = ending.origin == SkipOrigin::deferred_resolution;
    const auto &table = deferred ? selected.choices : selected.refunds;
    const QString match = deferred ? "decision_ref=? AND choice=1 AND resolution=1"
                          : ending.origin == SkipOrigin::refund_policy
                              ? "refund_ref=? AND policy=2 AND resolution IS NULL"
                              : "refund_ref=? AND policy=1 AND resolution=1";
    const auto rows =
        session.execute({"SELECT 1 FROM " + table + " WHERE occurrence_ref=? AND " + match,
                         {occurrence, blob(ending.source_ref)}});
    if (!unique_row(rows))
        corrupt();
}

// A refund decision row: scores, target, policy and its hold history.
struct RefundEntries {
    guarded_sql::Scalar before, after, target, policy;
    HistoryEntries history;
};

SqlRows refund_rows(const SqliteWorkSession &session, const QByteArray &occurrence,
                    const QByteArray &refund, const DecisionLane &lane, RefundEntries &e) {
    auto p = bare(9);
    e = {p.scalar("score_before_micro_points"), p.scalar("score_after_micro_points"),
         p.scalar("current_target_micro_points"), p.scalar("policy"), history_entries(p)};
    return session.execute(p.select(
        "FROM " + lane.refunds + " WHERE occurrence_ref=? AND refund_ref=?", {occurrence, refund}));
}

} // namespace

MigrationManifest milestone_group_decisions_repository_manifest() {
    auto manifest = milestone_groups_repository_manifest();
    MigrationStep step{
        13, "milestone-group-decisions-v1", {}, manifest.steps.back().expected_schema};
    step.sql = {
        "CREATE TABLE subathon_milestone_acceptance_decisions(occurrence_ref BLOB NOT NULL, "
        "mode INTEGER NOT NULL CHECK(typeof(mode)='integer' AND mode IN (0,1)), choice "
        "INTEGER NOT NULL CHECK(typeof(choice)='integer' AND choice IN (0,1,2)), actor_ref "
        "BLOB NOT NULL CHECK(typeof(actor_ref)='blob' AND length(actor_ref) BETWEEN 1 AND "
        "4096), decision_ref BLOB NOT NULL CHECK(typeof(decision_ref)='blob' AND "
        "length(decision_ref) BETWEEN 1 AND 4096), resolution INTEGER, resolution_actor_ref "
        "BLOB, resolution_ref BLOB, ended_by_skip_kind INTEGER, ended_by_skip_ref BLOB, "
        "CHECK((resolution IS NULL AND resolution_actor_ref IS NULL AND resolution_ref IS "
        "NULL) OR (choice=1 AND typeof(resolution)='integer' AND resolution IN (0,1) AND "
        "typeof(resolution_actor_ref)='blob' AND length(resolution_actor_ref) BETWEEN 1 AND "
        "4096 AND typeof(resolution_ref)='blob' AND length(resolution_ref) BETWEEN 1 AND "
        "4096)), CHECK((ended_by_skip_kind IS NULL AND ended_by_skip_ref IS NULL) OR "
        "(choice=1 AND resolution IS NULL AND typeof(ended_by_skip_kind)='integer' AND "
        "ended_by_skip_kind IN (0,1,2) AND typeof(ended_by_skip_ref)='blob' AND "
        "length(ended_by_skip_ref) BETWEEN 1 AND 4096)), PRIMARY KEY(occurrence_ref), "
        "FOREIGN KEY(occurrence_ref) REFERENCES subathon_milestone_groups(occurrence_ref))",
        "CREATE TABLE subathon_milestone_refund_decisions(occurrence_ref BLOB NOT NULL, "
        "refund_ref BLOB NOT NULL CHECK(typeof(refund_ref)='blob' AND length(refund_ref) "
        "BETWEEN 1 AND 4096), score_before_micro_points INTEGER NOT NULL "
        "CHECK(typeof(score_before_micro_points)='integer'), score_after_micro_points "
        "INTEGER NOT NULL CHECK(typeof(score_after_micro_points)='integer'), "
        "current_target_micro_points INTEGER NOT NULL "
        "CHECK(typeof(current_target_micro_points)='integer'), policy INTEGER NOT NULL "
        "CHECK(typeof(policy)='integer' AND policy IN (0,1,2)), resolution INTEGER, "
        "resolution_actor_ref BLOB, resolution_ref BLOB, ended_by_skip_kind INTEGER, "
        "ended_by_skip_ref BLOB, CHECK((resolution IS NULL AND resolution_actor_ref IS NULL "
        "AND resolution_ref IS NULL) OR (policy=1 AND typeof(resolution)='integer' AND "
        "resolution IN (0,1) AND typeof(resolution_actor_ref)='blob' AND "
        "length(resolution_actor_ref) BETWEEN 1 AND 4096 AND typeof(resolution_ref)='blob' "
        "AND length(resolution_ref) BETWEEN 1 AND 4096)), CHECK((ended_by_skip_kind IS NULL "
        "AND ended_by_skip_ref IS NULL) OR (policy=1 AND resolution IS NULL AND "
        "typeof(ended_by_skip_kind)='integer' AND ended_by_skip_kind IN (0,1,2) AND "
        "typeof(ended_by_skip_ref)='blob' AND length(ended_by_skip_ref) BETWEEN 1 AND "
        "4096)), PRIMARY KEY(occurrence_ref,refund_ref), FOREIGN KEY(occurrence_ref) "
        "REFERENCES subathon_milestone_groups(occurrence_ref))",
    };
    const QStringList tables{"subathon_milestone_acceptance_decisions",
                             "subathon_milestone_refund_decisions"};
    for (qsizetype i = 0; i < tables.size(); ++i) {
        const auto &table = tables[i];
        step.expected_schema.append({"table", table, table, step.sql[i]});
        step.expected_schema.append({"index", "sqlite_autoindex_" + table + "_1", table, {}});
    }
    std::sort(step.expected_schema.begin(), step.expected_schema.end(),
              [](const auto &left, const auto &right) {
                  return std::tie(left.type, left.name) < std::tie(right.type, right.name);
              });
    manifest.steps.append(std::move(step));
    manifest.supported_starting_versions.append(13);
    return manifest;
}

std::optional<PausedMilestoneActionPlan>
plan_paused_milestone_actions(const PausedMilestoneAcceptance &acceptance,
                              const std::vector<MilestoneOccurrenceKey> &affected,
                              const std::vector<std::string> &ordinary) {
    if (!valid_acceptance(acceptance) || affected.size() > list_limit ||
        ordinary.size() > list_limit || !std::ranges::all_of(ordinary, bounded_ref))
        return std::nullopt;
    Occurrences keys;
    for (const auto &key : affected) {
        if (!bounded_ref(key.ref))
            return std::nullopt;
        keys.insert(key.ref);
    }
    if (!exact_choices(acceptance, std::move(keys)))
        return std::nullopt;
    return PausedMilestoneActionPlan{
        acceptance, acceptance.mode == Mode::normal ? ordinary : std::vector<std::string>{}};
}

void SqliteMilestoneGroupDecisions::record_acceptance(
    const ApplicationOperationKey &origin, const PausedMilestoneAcceptance &acceptance) const {
    guarded(session_, [&] {
        if (!valid_acceptance(acceptance))
            invalid();
        const auto current = catalog(session_);
        if (current < Catalog::decisions)
            corrupt();
        if (current == Catalog::edits && terminal_partition::selected(session_))
            verify_partitioned_origin(session_, origin);
        auto p = bare(5);
        const auto present = p.computed("g.occurrence_ref IS NOT NULL");
        const auto occurrence = ref_entry(p, "g.occurrence_ref");
        const auto released = p.scalar("g.released");
        const auto refunded =
            p.computed("EXISTS(SELECT 1 FROM main.subathon_milestone_refund_decisions AS d "
                       "WHERE d.occurrence_ref=g.occurrence_ref)");
        const auto order = p.scalar("g.queue_order");
        const auto groups = session_.execute(
            p.select("FROM main.subathon_app_operations AS o "
                     "LEFT JOIN main.subathon_milestone_groups AS g "
                     "ON g.operation_scope=o.operation_scope AND g.operation_ref=o.operation_ref "
                     "WHERE o.operation_scope=? AND o.operation_ref=?",
                     {blob(origin.operation_scope), blob(origin.operation_ref)}));
        if (groups.empty() || groups.size() > qsizetype(list_limit))
            invalid();

        std::vector<std::string> refs;
        refs.reserve(std::size_t(groups.size()));
        for (const auto &group : groups) {
            if (integer(group[present.value]) == 0)
                continue; // The originating operation has no groups.
            // Paused acceptance is initial enrollment, before release/refund.
            if (integer(group, released) != 0 || integer(group[refunded.value]) != 0)
                invalid();
            auto key = reference(group, occurrence);
            if (current == Catalog::edits)
                ed::check_application_identity(session_, blob(key), integer(group, order));
            refs.push_back(std::move(key));
        }
        if (!exact_choices(acceptance, Occurrences(refs.begin(), refs.end())))
            invalid();

        const auto actor = blob(acceptance.evidence.actor_ref);
        const auto decision = blob(acceptance.evidence.decision_ref);
        for (const auto &entry : acceptance.choices) {
            (void)session_.execute(
                {"INSERT INTO main.subathon_milestone_acceptance_decisions"
                 "(occurrence_ref,mode,choice,actor_ref,decision_ref) VALUES(?,?,?,?,?)",
                 {blob(entry.occurrence.ref), int(acceptance.mode), int(entry.choice), actor,
                  decision}});
        }
    });
}

void SqliteMilestoneGroupDecisions::observe_refund(const MilestoneRefundObservation &input) const {
    guarded(session_, [&] {
        if (input.policy != Policy::continue_actions && input.policy != Policy::review &&
            input.policy != Policy::skip)
            invalid();

        const auto occurrence = blob(input.occurrence.ref);
        const auto selected = lane(session_, occurrence);
        const auto refund = blob(input.refund_ref);
        RefundEntries e;
        const auto existing = refund_rows(session_, occurrence, refund, selected, e);
        if (const auto *row = unique_row(existing)) {
            if (integer(*row, e.before) != input.score_before_micro_points ||
                integer(*row, e.after) != input.score_after_micro_points ||
                integer(*row, e.target) != input.current_target_micro_points ||
                read_enum(*row, e.policy, Policy::skip) != input.policy)
                invalid();
            return;
        }

        if (input.score_before_micro_points < input.current_target_micro_points ||
            input.score_after_micro_points >= input.current_target_micro_points)
            return;
        const auto state = disposition(session_, occurrence, selected);
        if (state == Disposition::absent_or_released || state == Disposition::skipped ||
            (selected.interruptions && fenced(session_, selected.edit, occurrence,
                                              stopped(selected.edit))))
            return;

        (void)session_.execute(
            {"INSERT INTO " + selected.refunds +
                 "(occurrence_ref,refund_ref,score_before_micro_points,score_after_micro_points,"
                 "current_target_micro_points,policy) VALUES(?,?,?,?,?,?)",
             {occurrence, refund, qint64(input.score_before_micro_points),
              qint64(input.score_after_micro_points), qint64(input.current_target_micro_points),
              int(input.policy)}});
        if (input.policy == Policy::skip)
            end_other_holds(session_, selected, occurrence, SkipOrigin::refund_policy, refund);
    });
}

bool SqliteMilestoneGroupDecisions::resolve(const MilestoneOccurrenceKey &key,
                                            const MilestoneHoldKey &hold, Resolution resolution,
                                            const MilestoneDecisionEvidence &evidence) const {
    return guarded(session_, [&] {
        if ((hold.cause != Cause::deferred_acceptance && hold.cause != Cause::refund_review) ||
            (resolution != Resolution::continue_actions && resolution != Resolution::skip) ||
            !valid_evidence(evidence))
            invalid();
        const auto occurrence = blob(key.ref);
        const auto selected = lane(session_, occurrence);
        const auto source = blob(hold.source_ref);
        if (disposition(session_, occurrence, selected) != Disposition::held)
            return false;

        const auto deferred = hold.cause == Cause::deferred_acceptance;
        const auto &table = deferred ? selected.choices : selected.refunds;
        const QString match =
            deferred ? "choice=1 AND decision_ref=?" : "policy=1 AND refund_ref=?";
        (void)session_.execute({"UPDATE " + table +
                                    " SET resolution=?,resolution_actor_ref=?,resolution_ref=? "
                                    "WHERE occurrence_ref=? AND " +
                                    match + " AND " + active,
                                {int(resolution), blob(evidence.actor_ref),
                                 blob(evidence.decision_ref), occurrence, source}});
        const auto changed = session_.execute({"SELECT changes()", {}});
        const auto *row = unique_row(changed);
        if (!row)
            corrupt();
        const auto count = integer(row->front());
        if (count == 0)
            return false;
        if (count != 1)
            corrupt();

        if (resolution == Resolution::skip)
            end_other_holds(
                session_, selected, occurrence,
                deferred ? SkipOrigin::deferred_resolution : SkipOrigin::refund_resolution, source);
        return true;
    });
}

std::vector<MilestoneHoldKey>
SqliteMilestoneGroupDecisions::active_holds(const MilestoneOccurrenceKey &key) const {
    return guarded(session_, [&] {
        const auto occurrence = blob(key.ref);
        const auto selected = lane(session_, occurrence);
        std::vector<MilestoneHoldKey> result;
        if (disposition(session_, occurrence, selected) != Disposition::held)
            return result;

        auto p = bare(2);
        const auto cause = p.computed("cause");
        const auto source = ref_entry(p, "source");
        const auto rows = session_.execute(
            p.select("FROM (SELECT 0 AS cause,decision_ref AS source FROM " + selected.choices +
                         " WHERE occurrence_ref=? AND choice=1 AND " + active +
                         " UNION ALL SELECT 1,refund_ref FROM " + selected.refunds +
                         " WHERE occurrence_ref=? AND policy=1 AND " + active +
                         ") ORDER BY cause,source LIMIT 4097",
                     {occurrence, occurrence}));
        if (rows.size() > qsizetype(list_limit))
            throw SqliteBundleStorageFailure(SqliteBundleStorageReason::result_limit);
        result.reserve(std::size_t(rows.size()));
        for (const auto &row : rows)
            result.push_back(
                {read_enum(row[cause.value], Cause::refund_review), reference(row, source)});
        return result;
    });
}

MilestonePendingDisposition
SqliteMilestoneGroupDecisions::pending_disposition(const MilestoneOccurrenceKey &key) const {
    return guarded(session_, [&] {
        const auto occurrence = blob(key.ref);
        return disposition(session_, occurrence, lane(session_, occurrence));
    });
}

std::optional<MilestoneAcceptanceAudit>
SqliteMilestoneGroupDecisions::acceptance_audit(const MilestoneOccurrenceKey &key) const {
    return guarded(session_, [&]() -> std::optional<MilestoneAcceptanceAudit> {
        if (lane(session_, blob(key.ref)).edit)
            return std::nullopt; // Edits have no paused-input disposition.
        auto p = bare(9);
        const auto mode = p.scalar("mode");
        const auto choice_cell = p.scalar("choice");
        const auto actor = ref_entry(p, "actor_ref");
        const auto decision = ref_entry(p, "decision_ref");
        const auto history_cells = history_entries(p);
        const auto rows = session_.execute(
            p.select("FROM main.subathon_milestone_acceptance_decisions WHERE occurrence_ref=?",
                     {blob(key.ref)}));
        const auto *row = unique_row(rows);
        if (!row)
            return std::nullopt;
        const auto choice = read_enum(*row, choice_cell, Choice::skip);
        auto history = hold_history(*row, history_cells, choice == Choice::defer);
        return MilestoneAcceptanceAudit{read_enum(*row, mode, Mode::silent),
                                        choice,
                                        {reference(*row, actor), reference(*row, decision)},
                                        history.resolution,
                                        std::move(history.evidence),
                                        std::move(history.ended)};
    });
}

std::optional<MilestoneRefundAudit>
SqliteMilestoneGroupDecisions::refund_audit(const MilestoneOccurrenceKey &key,
                                            const std::string &refund) const {
    return guarded(session_, [&]() -> std::optional<MilestoneRefundAudit> {
        const auto occurrence = blob(key.ref);
        const auto selected = lane(session_, occurrence);
        RefundEntries e;
        const auto rows = refund_rows(session_, occurrence, blob(refund), selected, e);
        const auto *row = unique_row(rows);
        if (!row)
            return std::nullopt;
        const auto before = integer(*row, e.before);
        const auto after = integer(*row, e.after);
        const auto target = integer(*row, e.target);
        if (before < target || after >= target)
            corrupt();
        // For ordered signed operands this unsigned difference is exact,
        // including INT64_MAX - INT64_MIN.
        const auto deficit = std::uint64_t(target) - std::uint64_t(after);
        const auto policy = read_enum(*row, e.policy, Policy::skip);
        auto history = hold_history(*row, e.history, policy == Policy::review);
        validate_skip_source(session_, selected, occurrence, history);
        return MilestoneRefundAudit{policy,
                                    target,
                                    deficit,
                                    history.resolution,
                                    std::move(history.evidence),
                                    std::move(history.ended)};
    });
}

} // namespace subathon::server
