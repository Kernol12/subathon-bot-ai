// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sqlite_milestone_edit_detail.hpp"
#include <subathon/server/sqlite_milestone_interruption.hpp>

namespace subathon::server::milestone_interruption::detail {

using milestone_edit_sql::unique;
using milestone_sql::absent;
using milestone_sql::blob;
using milestone_sql::corrupt;
using milestone_sql::guarded;
using milestone_sql::integer;
using milestone_sql::ref_entry;
using milestone_sql::reference;
using milestone_sql::stored_length;
using milestone_sql::stored_type;

inline constexpr qint64 member_limit = 4096;
inline constexpr qsizetype document_limit = milestone_edit_sql::document_limit;
inline constexpr qsizetype automation_limit = 262144;

inline bool ref(QByteArrayView value) { return value.size() > 0 && value.size() <= 4096; }
inline QByteArray verified_ref(const QVariant &cell) { return blob(reference(cell)); }
inline QByteArray verified_ref(const SqlRow &row, guarded_sql::Ref e) {
    return blob(reference(row, e));
}

// STORAGE-025 (C1): a bare guarded projection of main's `cells` with the reference bound
// and `document` as the document entries' bound (C2: automation_limit, document_limit or
// the 8-byte bonus payload).
inline guarded_sql::Projection projection(qsizetype cells, qsizetype document = automation_limit) {
    guarded_sql::Bounds bounds;
    bounds.document = document;
    return guarded_sql::Projection::bare(bounds, cells);
}
// C4 for a document entry whose caller then applies main's own checks to the value: a
// TEXT cell or a BLOB over the bound was withheld, and main's decoder refused both (a
// non-BLOB type, or a size over its limit), so it refuses here from the companions.
inline const QVariant &document_cell(const SqlRow &row, guarded_sql::Document e) {
    if (stored_type(row, e, "text") ||
        (stored_type(row, e, "blob") && stored_length(row, e) > e.bound))
        corrupt();
    return row[e.value];
}
inline Decision answer(Disposition disposition) { return {disposition, {}, {}, {}, {}, {}}; }
inline QList<QVariant> scope(const MilestoneTrackKey &track) {
    return {blob(track.installation_ref), blob(track.track_ref)};
}
inline const FixtureStorageBytes *fixture(const AdmissionProfile *profile) {
    return profile ? profile->fixture_bytes : nullptr;
}

struct Origin {
    int kind;
    QByteArray scope, operation, occurrence;

    QList<QVariant> at(const MilestoneTrackKey &track) const {
        auto args = detail::scope(track);
        args.append({kind, scope, operation, occurrence});
        return args;
    }
};

bool valid(const MilestoneTrackKey &, const Occurrence &);
Origin origin(const Occurrence &, const AdmissionProfile *);
bool same(const Occurrence &, const Occurrence &);
void require_catalog(const SqliteWorkSession &);
QByteArray allocate(const QByteArray &fixture_value = {});
QByteArray numeric_payload(qint64);

struct Target {
    qint64 order;
    bool released, skipped;
    QByteArray definition, prefix, stop;
    bool deferred;
    qsizetype reviews;
};
std::optional<Target> target(const SqliteWorkSession &, const Occurrence &, const Origin &,
                             bool include_terminal = false);

struct Slot {
    MilestoneActionKind kind;
    QByteArray version;
    QVariant revision, payload_size, route_size, sender_size;
    bool applied;
    // From the revision's typeof companion (C4): a withheld revision is present, so
    // integer(revision) refuses it as main's integer() refused the fetched value.
    bool revision_present{false};
};
std::optional<Slot> slot(const SqliteWorkSession &, const Occurrence &, const Origin &, qint64);
bool started(const Slot &);
struct AttemptCharge {
    qsizetype statements{}, peak{}, binds{}, rows{}, values{};
    qsizetype version_bytes{};
};
std::optional<qint64> attempt_state(const SqliteWorkSession &, const Occurrence &, const Origin &,
                                    qint64 ordinal, const QByteArray &version, qint64 revision,
                                    bool playback, AttemptCharge *charge = nullptr);

struct PlaybackRecord {
    PlaybackInstance observation;
    QByteArray instance, attempt;
};
std::vector<PlaybackRecord> initial_playback(const SqliteWorkSession &, const Occurrence &,
                                             const Origin &, qint64 ordinal, const Slot &,
                                             qint64 state, const CommandAuthority::Facts &,
                                             const AdmissionProfile *);
qint64 playback_capacity(const Origin &, const MilestoneTrackKey &, const QByteArray &stop,
                         const QByteArray &decision, const std::vector<PlaybackRecord> &,
                         const std::vector<AttemptCharge> &, const AdmissionProfile *);
void save_playback(const SqliteWorkSession &, const MilestoneTrackKey &, const QByteArray &stop,
                   const PlaybackRecord &);

} // namespace subathon::server::milestone_interruption::detail
