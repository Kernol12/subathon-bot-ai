// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_delivery_event_read.hpp"
#include "sqlite_milestone_detail.hpp"
#include <QDataStream>
#include <QIODevice>
#include <span>
#include <subathon/server/sqlite_milestone_target_edits.hpp>
#include <variant>

namespace subathon::server::milestone_edit_sql {

using namespace milestone_sql;
inline constexpr qint64 collection_limit = 4096;
inline constexpr qsizetype document_limit = 8'388'608;

struct Occurrence {
    MilestoneEditKey edit;
    CommittedMilestoneGroup group;
    MilestoneActionChoice choice;
    MilestoneDecisionEvidence evidence;
    qint64 order;
    bool released;
};

qint64 queue_tail(const SqliteWorkSession &);
std::optional<Occurrence> occurrence(const SqliteWorkSession &, const QByteArray &,
                                     bool actions = false,
                                     const MilestoneEditKey *expected = nullptr);
std::optional<std::pair<QByteArray, bool>> pending_head(const SqliteWorkSession &, bool interruptions);
std::vector<std::pair<qint64, CapturedMilestoneGroup>> pending(const SqliteWorkSession &, bool interruptions);
struct UnavailableRefundTarget {};
using RefundTarget = std::variant<std::monostate, qint64, UnavailableRefundTarget>;

RefundTarget current_target(const SqliteWorkSession &, const MilestoneOccurrenceKey &,
                            const std::string &installation, bool interruptions);

inline std::size_t membership_bytes(const MilestoneEditKey &origin,
                                    const MilestoneOccurrenceKey &occurrence, std::size_t jobs) {
    const auto origin_bytes = origin.track.installation_ref.size() + origin.track.track_ref.size() +
                              origin.operation_ref.size();
    return origin_bytes + jobs * (origin_bytes + occurrence.ref.size() + sizeof(std::int64_t));
}

struct GroupResultSize {
    std::size_t groups{};
    std::size_t actions{};
    std::size_t bytes{};

    void include(GroupResultSize next) {
        groups += next.groups;
        actions += next.actions;
        bytes += next.bytes;
        if (groups > std::size_t(collection_limit) || actions > std::size_t(collection_limit) ||
            bytes > std::size_t(document_limit))
            throw SqliteBundleStorageFailure(SqliteBundleStorageReason::result_limit);
    }
};

inline GroupResultSize group_result_size(const MilestoneEditKey &origin,
                                         const MilestoneOccurrenceKey &occurrence,
                                         const core::MilestoneCompletion &completion,
                                         std::span<const MilestoneAction> actions,
                                         std::size_t jobs) {
    auto bytes = membership_bytes(origin, occurrence, jobs) + occurrence.ref.size() +
                 completion.milestone_ref.size() + completion.definition_revision_ref.size() +
                 completion.completion_context_ref.size();
    for (const auto &action : actions)
        bytes += action.action_ref.size() + action.version_ref.size();
    return {1, actions.size(), bytes};
}

GroupResultSize pending_result_size(const SqliteWorkSession &, bool interruptions);
std::int64_t total_score(const ApplicationStateSnapshot &);
void check_application_identity(const SqliteWorkSession &, const QByteArray &, qint64 order);

inline const SqlRow *unique(const SqlRows &rows) {
    if (rows.size() > 1)
        corrupt();
    return rows.empty() ? nullptr : &rows.front();
}

template <typename Enum> Enum enumeration(const QVariant &cell, Enum last) {
    const auto value = integer(cell);
    if (value < 0 || value > qint64(last))
        corrupt();
    return Enum(value);
}
// The entry decoder (C1, C4): typeof first, through integer(row, e), then the range.
template <typename Enum> Enum enumeration(const SqlRow &row, guarded_sql::Scalar e, Enum last) {
    const auto value = integer(row, e);
    if (value < 0 || value > qint64(last))
        corrupt();
    return Enum(value);
}

class Decoding {
  public:
    explicit Decoding(const QVariant &cell) : data_(cell.toByteArray()), stream_(data_) {
        if (cell.metaType().id() != QMetaType::QByteArray || data_.size() > document_limit ||
            number() != 1)
            corrupt();
    }

    qint64 number() {
        qint64 value = 0;
        stream_ >> value;
        if (stream_.status() != QDataStream::Ok)
            corrupt();
        return value;
    }

    QByteArray bytes(qint64 maximum = document_limit) {
        const auto size = number();
        const auto pos = stream_.device()->pos();
        if (size < 0 || size > maximum || size > data_.size() - pos)
            corrupt();
        auto part = data_.sliced(pos, size);
        if (!stream_.device()->seek(pos + size))
            corrupt();
        return part;
    }

    std::string ref() { return reference(bytes(4096)); }

    void end() {
        if (!stream_.atEnd())
            corrupt();
    }

  private:
    QByteArray data_;
    QDataStream stream_;
};

inline const QString edit_event_source =
    "main.subathon_milestone_edit_events WHERE occurrence_ref=? AND action_ordinal=?";

// Join exact capture, job, occurrence and action. A missing automation
// enrollment is corruption, while an unassigned or bonus position is absent.
inline std::optional<MilestoneEditJob> job(const SqliteWorkSession &session,
                                           const Occurrence &selected, qint64 ordinal, bool body) {
    const auto occurrence_ref = blob(selected.group.occurrence->ref);
    // C1 entries; ref_column cells and the document CASE become C3 entries charged as
    // main's cells (C5 existing guards, 750.30; 750.49 Q2). The flag stays computed.
    auto p = bare(body ? 11 : 10);
    const auto kind_cell = p.scalar("a.kind");
    const auto action_ref = ref_entry(p, "a.action_ref");
    const auto version_ref = ref_entry(p, "a.version_ref");
    const auto captured_action = ref_entry(p, "c.action_ref");
    const auto captured_version = ref_entry(p, "c.version_ref");
    const auto route = ref_entry(p, "c.route_ref");
    const auto selection = p.scalar("c.sender_selection");
    const auto sender = ref_entry(p, "c.sender_ref");
    const auto job_ordinal = p.scalar("j.action_ordinal");
    const auto valid = p.computed(
        "CASE WHEN typeof(j.job_format)='blob' AND j.job_format=? "
        "AND typeof(j.action_document)='blob' AND length(j.action_document)<=262144 "
        "AND j.kind=0 AND (j.installation_ref,j.track_ref,j.edit_ref)=(?,?,?) THEN 1 ELSE 0 "
        "END");
    std::optional<guarded_sql::Document> document_cell;
    if (body)
        document_cell = p.existing_document(
            "j.action_document", "CASE WHEN typeof(j.action_document)='blob' AND "
                                 "length(j.action_document)<=262144 THEN j.action_document END");
    const auto rows = session.execute(p.select(
        "FROM main.subathon_milestone_edit_actions a "
        "LEFT JOIN main.subathon_milestone_edit_jobs j USING(occurrence_ref,action_ordinal) "
        "LEFT JOIN main.subathon_milestone_edit_captures c "
        "USING(occurrence_ref,action_ordinal) "
        "WHERE a.occurrence_ref=? AND a.action_ordinal=?",
        {blob(delivery_job_format), blob(selected.edit.track.installation_ref),
         blob(selected.edit.track.track_ref), blob(selected.edit.operation_ref), occurrence_ref,
         ordinal}));
    const auto *row = unique(rows);
    if (!row) {
        const auto orphan =
            session.execute({"SELECT 1 FROM main.subathon_milestone_edit_jobs WHERE "
                             "occurrence_ref=? AND action_ordinal=?",
                             {occurrence_ref, ordinal}});
        if (!orphan.empty())
            corrupt();
        return {};
    }
    const auto kind = enumeration(*row, kind_cell, MilestoneActionKind::bonus);
    if (kind == MilestoneActionKind::bonus) {
        if (!absent(*row, job_ordinal)) // a withheld ordinal is present (C4)
            corrupt();
        return {};
    }
    if (integer(*row, job_ordinal) != ordinal || integer((*row)[valid.value]) != 1 ||
        reference(*row, action_ref) != reference(*row, captured_action) ||
        reference(*row, version_ref) != reference(*row, captured_version))
        corrupt();
    QByteArray document;
    if (body) {
        // Type, then length (C4); the flag above already required a BLOB within 262144 B.
        if (!stored_type(*row, *document_cell, "blob") ||
            stored_length(*row, *document_cell) > document_cell->bound)
            corrupt();
        const auto &cell = (*row)[document_cell->value];
        if (cell.metaType().id() != QMetaType::QByteArray)
            corrupt();
        document = cell.toByteArray();
        if (document.isNull())
            document = QByteArray("", 0);
    }
    const auto event =
        delivery_sql::latest_event(session, edit_event_source, {occurrence_ref, ordinal});
    if (event.revision != 1 && !selected.released)
        corrupt();
    return MilestoneEditJob{
        {selected.edit, *selected.group.occurrence, ordinal},
        {reference(*row, route),
         enumeration(*row, selection, DeliverySenderSelection::explicit_identity),
         reference(*row, sender), reference(*row, captured_action),
         reference(*row, captured_version)},
        std::move(document),
        event.state,
        event.revision,
        event.attempt};
}

} // namespace subathon::server::milestone_edit_sql
