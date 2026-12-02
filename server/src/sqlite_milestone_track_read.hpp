// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_milestone_edit_detail.hpp"

#include <algorithm>
#include <tuple>

namespace subathon::server::milestone_edit_sql {

// Keep both owner operations on the same exact current definition and prefix reads.
inline constexpr auto track_match = "installation_ref=? AND track_ref=?";

inline QList<QVariant> track_args(const MilestoneTrackKey &key) {
    return {blob(key.installation_ref), blob(key.track_ref)};
}

inline bool reference_fields(std::initializer_list<std::string_view> refs) {
    return std::ranges::all_of(refs, bounded_ref);
}

inline bool same_completion(const core::MilestoneCompletion &a,
                            const core::MilestoneCompletion &b) {
    return std::tie(a.milestone_ref, a.definition_revision_ref, a.target_micro_points,
                    a.score_micro_points, a.completion_context_ref) ==
           std::tie(b.milestone_ref, b.definition_revision_ref, b.target_micro_points,
                    b.score_micro_points, b.completion_context_ref);
}

// The five completion cells of an application group or prefix member (C1 entries).
struct CompletionEntries {
    guarded_sql::Ref milestone, revision;
    guarded_sql::Scalar target, score;
    guarded_sql::Ref context;
};

inline CompletionEntries completion_entries(guarded_sql::Projection &p, const QString &revision) {
    return {ref_entry(p, "milestone_ref"), ref_entry(p, revision), p.scalar("target_micro_points"),
            p.scalar("score_micro_points"), ref_entry(p, "completion_context_ref")};
}

inline core::MilestoneCompletion read_completion(const SqlRow &r, const CompletionEntries &e) {
    return {reference(r, e.milestone), reference(r, e.revision), integer(r, e.target),
            integer(r, e.score), reference(r, e.context)};
}

inline bool application_member(const SqliteWorkSession &s, const MilestoneTrackSeed::Member &m) {
    if (!reference_fields({m.application.operation_scope, m.application.operation_ref,
                           m.occurrence.ref, m.completion.milestone_ref,
                           m.completion.definition_revision_ref,
                           m.completion.completion_context_ref}))
        return false;
    auto p = bare(6);
    const auto completion = completion_entries(p, "definition_revision_ref");
    const auto order = p.scalar("queue_order");
    const auto rows =
        s.execute(p.select("FROM main.subathon_milestone_groups g JOIN "
                           "main.subathon_app_operations o "
                           "USING(operation_scope,operation_ref) WHERE g.occurrence_ref=? "
                           "AND g.operation_scope=? AND g.operation_ref=?",
                           {blob(m.occurrence.ref), blob(m.application.operation_scope),
                            blob(m.application.operation_ref)}));
    if (const auto *row = unique(rows)) {
        check_application_identity(s, blob(m.occurrence.ref), integer(*row, order));
        if (terminal_partition::selected(s))
            verify_partitioned_origin(s, m.application);
        return same_completion(m.completion, read_completion(*row, completion)) &&
               m.completion.score_micro_points >= m.completion.target_micro_points;
    }
    return false;
}

struct Definition {
    std::string revision;
    std::string configuration;
    std::optional<std::string> predecessor;
    std::vector<core::MilestoneTarget> targets;
};

inline std::optional<Definition> definition(const SqliteWorkSession &s,
                                            const MilestoneTrackKey &track,
                                            const std::optional<std::string> &revision = {}) {
    auto args = track_args(track);
    QString where = track_match;
    if (revision) {
        where += " AND definition_revision=?";
        args.append(blob(*revision));
    }
    // A P site (750.49 Q2): main's ref_column cells stay as they are. The predecessor
    // gains the companions of its stored cell, so its presence reads typeof (C4; C7, 750.9).
    auto p = bare(3);
    const auto revision_cell = p.computed(ref_column("definition_revision"));
    const auto configuration = p.computed(ref_column("configuration_ref"));
    const auto predecessor = p.kept_ref("predecessor_revision", ref_column("predecessor_revision"));
    const auto rows = s.execute(
        p.select("FROM main.subathon_milestone_definition_versions " +
                     (revision ? QString{}
                               : "JOIN main.subathon_milestone_definition_heads "
                                 "USING(installation_ref,track_ref,definition_revision) ") +
                     "WHERE " + where,
                 args));
    const auto *row = unique(rows);
    if (!row)
        return {};
    Definition selected{reference((*row)[revision_cell.value]),
                        reference((*row)[configuration.value]),
                        absent(*row, predecessor) ? std::nullopt
                                                  : std::optional(reference(*row, predecessor)),
                        {}};
    args = track_args(track);
    args.append({blob(selected.revision), collection_limit + 1});
    auto t = bare(3);
    const auto ordinal = t.scalar("ordinal");
    const auto milestone = ref_entry(t, "milestone_ref");
    const auto target_points = t.scalar("target_micro_points");
    const auto targets = s.execute(
        t.select("FROM main.subathon_milestone_definition_targets WHERE " + QString(track_match) +
                     " AND definition_revision=? ORDER BY ordinal LIMIT ?",
                 args));
    if (targets.size() > collection_limit)
        corrupt();
    for (const auto &target : targets) {
        if (integer(target, ordinal) != qint64(selected.targets.size()) + 1)
            corrupt();
        selected.targets.push_back({reference(target, milestone), integer(target, target_points)});
    }
    return selected;
}

struct Prefix {
    std::string revision;
    std::vector<core::MilestoneCompletion> members;
    // Retain exact application/edit links when copying the old prefix.
    SqlRows origins;
};

inline std::optional<Prefix> prefix(const SqliteWorkSession &s, const MilestoneTrackKey &track,
                                    const std::optional<std::string> &revision = {}) {
    auto args = track_args(track);
    QString where = track_match;
    if (revision) {
        where += " AND prefix_revision=?";
        args.append(blob(*revision));
    }
    auto p = bare(2);
    const auto revision_entry = ref_entry(p, "prefix_revision");
    const auto length_entry = p.scalar("prefix_length");
    const auto rows =
        s.execute(p.select("FROM main.subathon_milestone_prefix_revisions " +
                               (revision ? QString{}
                                         : "JOIN main.subathon_milestone_prefix_heads "
                                           "USING(installation_ref,track_ref,prefix_revision) ") +
                               "WHERE " + where,
                           args));
    const auto *row = unique(rows);
    if (!row)
        return {};
    Prefix selected{reference(*row, revision_entry), {}, {}};
    const auto length = integer(*row, length_entry);
    if (length < 0 || length > collection_limit)
        corrupt();
    args = track_args(track);
    args.append({blob(selected.revision), length + 1});
    auto m = bare(12);
    const auto ordinal = m.scalar("ordinal");
    const auto completion_cells = completion_entries(m, "definition_revision");
    const auto origin_cell = m.scalar("origin");
    const auto scope = ref_entry(m, "operation_scope");
    const auto operation = ref_entry(m, "operation_ref");
    const auto application_occurrence = ref_entry(m, "application_occurrence_ref");
    const auto edit_ref = ref_entry(m, "edit_ref");
    const auto edit_occurrence = ref_entry(m, "edit_occurrence_ref");
    const auto members = s.execute(m.select("FROM main.subathon_milestone_prefix_members WHERE " +
                                                QString(track_match) +
                                                " AND prefix_revision=? ORDER BY ordinal LIMIT ?",
                                            args));
    if (members.size() != length)
        corrupt();
    for (const auto &member : members) {
        if (integer(member, ordinal) != qint64(selected.members.size()) + 1)
            corrupt();
        auto completion = read_completion(member, completion_cells);
        const auto origin = integer(member, origin_cell);
        // Each origin's foreign links must be absent by their typeof, so a withheld
        // link refuses instead of reading as absent (C4; C7, 750.9).
        if (origin == 0) {
            if (!absent(member, edit_ref) || !absent(member, edit_occurrence) ||
                !application_member(s, {completion,
                                        {reference(member, scope), reference(member, operation)},
                                        {reference(member, application_occurrence)}}))
                corrupt();
        } else if (origin == 1) {
            if (!absent(member, scope) || !absent(member, operation) ||
                !absent(member, application_occurrence))
                corrupt();
            const auto edit = occurrence(s, blob(reference(member, edit_occurrence)));
            if (!edit || edit->edit.track != track ||
                edit->edit.operation_ref != reference(member, edit_ref) ||
                !same_completion(edit->group.achievement, completion))
                corrupt();
        } else {
            corrupt();
        }
        selected.members.push_back(std::move(completion));
        selected.origins.push_back(member.mid(origin_cell.value, 6)); // main's cells only
    }
    return selected;
}

} // namespace subathon::server::milestone_edit_sql
