// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #834 governed checkpoint follow of the #312 application stage on the routed
// successor heads (routed_successor: 22, 23, v24 and v25); any other governing head
// refuses.
// Access::stage checks the selected slot before its writes; after its head CAS
// the owner appends the kind-0 root, moves the slot by CAS and reads the full
// closure back in the same session, before the caller's COMMIT.
// #949: the financial refund acceptance and the financial timer resolution, the other
// direct writers of subathon_app_head, follow through the same owner path.
#include "sqlite_application_bundle_access_p.hpp"
#include "sqlite_guarded_projection.hpp"

#include <functional>
#include <optional>
#include <vector>

namespace subathon::server::bundle_access {

// STORAGE-025 C11: the clock checkpoint readers' guarded rows. Every selected column is
// one bare entry, so value cells keep main's positions 0..n-1 and each column's typeof
// and length companions follow (C1). `kinds` holds one letter per column: s (scalar),
// r (ref, reference_bytes) or d (document, clock_document_bytes).
struct ClockCell {
    qsizetype value, type, length;
};
struct ClockSelect {
    SqlStatement statement;
    QList<ClockCell> cells;
};
inline ClockSelect clock_select(const QStringList &columns, const char *kinds, const QString &tail,
                                QList<QVariant> bindings = {}) {
    Q_ASSERT(qsizetype(std::char_traits<char>::length(kinds)) == columns.size());
    guarded_sql::Bounds bounds;
    bounds.document = guarded_sql::clock_document_bytes;
    auto p = guarded_sql::Projection::bare(bounds, columns.size());
    ClockSelect out;
    for (qsizetype i = 0; i < columns.size(); ++i) {
        const auto &c = columns[i];
        if (kinds[i] == 's') {
            const auto e = p.scalar(c);
            out.cells.append({e.value, e.type, e.length});
        } else if (kinds[i] == 'r') {
            const auto e = p.ref(c);
            out.cells.append({e.value, e.type, e.length});
        } else {
            const auto e = p.document(c);
            out.cells.append({e.value, e.type, e.length});
        }
    }
    out.statement = p.select(tail, std::move(bindings));
    return out;
}
// A row's main cells: its width counts main's cells only (C11), never the companions.
inline qsizetype main_width(const SqlRow &row, const ClockSelect &select) {
    return row.size() - 2 * select.cells.size();
}
inline SqlRow main_cells(const SqlRow &row, const ClockSelect &select) {
    return row.first(std::min(row.size(), select.cells.size()));
}
inline bool stored_as(const SqlRow &row, ClockCell cell, const char *type) {
    const auto &t = row[cell.type];
    return t.metaType().id() == QMetaType::QString && t.toString() == type;
}
// The stored byte length from the length companion, or -1 when it is not an integer.
inline qint64 stored_bytes(const SqlRow &row, ClockCell cell) {
    const auto id = row[cell.length].metaType().id();
    return id == QMetaType::Int || id == QMetaType::LongLong ? row[cell.length].toLongLong() : -1;
}
// C4 for the C11 consumers: an expected NULL matches only typeof 'null', an expected
// integer only typeof 'integer' with an equal value, an expected BLOB only typeof 'blob'
// with equal bytes, so a withheld value never matches.
inline bool same_cells(const SqlRow &actual, const ClockSelect &select, const SqlRow &expected) {
    if (expected.size() != select.cells.size() || main_width(actual, select) != expected.size())
        return false;
    for (qsizetype i = 0; i < expected.size(); ++i) {
        const auto cell = select.cells[i];
        const auto &have = actual[cell.value];
        const auto &want = expected[i];
        if (want.isNull()) {
            if (!stored_as(actual, cell, "null"))
                return false;
        } else if (want.metaType().id() == QMetaType::LongLong) {
            if (!stored_as(actual, cell, "integer") || have.toLongLong() != want.toLongLong())
                return false;
        } else if (!stored_as(actual, cell, "blob") || have.metaType() != want.metaType() ||
                   have != want) {
            return false;
        }
    }
    return true;
}

// One statement's rows and the result value bytes the writer metered for it.
struct ClockWitness {
    SqlRows rows;
    qsizetype value_bytes{0};
};

// The checked transition from the selected slot S(g, r) to S(g+1, r+1).
struct ClockFollow {
    ApplicationStateSnapshot head; // The checked persisted head the stage moves.
    // The selected joined head/slot/root row, read before any stage write.
    SqlRow before;
    SqlRow root;      // The kind-0 root row appended at revision r+1.
    SqlStatement cas; // The slot CAS from the checked basis.
    SqlRow after;     // The joined row the readback must observe.
};

// Whole-closure readback in the adopted session: the joined row and the typed
// #312 record of the staged operation, both checked before return. A mismatch
// fails the unit as sql_failure.
struct ClockReadback {
    ClockWitness joined;
    RecordedApplicationBundle closure;
};

struct ClockFollowWitness {
    ClockWitness head_changes;
    ClockWitness root_changes;
    ClockWitness slot_changes;
    ClockReadback readback;
};

// The frozen inline root envelope over the typed operation and its transition.
QByteArray clock_root_document(const ApplicationOperationKey &operation, const QByteArray &before,
                               const QByteArray &after, qint64 generation, qint64 revision,
                               qint64 next_generation, qint64 next_revision);

// Its fields. Absent when the bytes are not exactly one such envelope.
struct RootBody {
    QByteArray scope, operation, before, after;
    qint64 counters[4]{};
};
std::optional<RootBody> decode_root(const QByteArray &root);
// The kind-0 root at `revision`, read by its primary key, carries exactly the
// slot document's installation, timer and lineage.
bool root_identity_matches(const SqliteWorkSession &session, qint64 revision,
                           const QByteArray &installation, const QByteArray &timer,
                           const QByteArray &lineage);

// #836 D3/D4: `successor` accepts the heartbeat form below; `strict` keeps slot = head
// (the keyed recovery store, which refuses that form as a1_cut).
enum class ClockFollowForm { successor, strict };

// Selects and checks the slot against the current head before any write. The
// selected root's installation, timer and lineage must equal the slot
// document's, which binds them for this follow (r5 correction 03).
// Absent on a legacy store or when the store has no slot (the slotless head
// keeps its trigger refusal); a slot without its root refuses. Drift fails the
// unit as sql_failure before any write; counter exhaustion fails it as the
// writer's own resource_limit, also before any write.
// #836 D3: the slot's Main/Grace equal the head's, or the slot is in heartbeat form: its
// generation is above the selected root's counters[2] (a heartbeat since that root), the
// head is Active and not awaiting, and the slot keeps the head's phase (Main phase: Grace
// equal; Grace phase: Main 0). With the 836.1 condition, the after-state is then an SAS1
// document whose basis is the head and whose first clock segment is exactly the slot
// document's heartbeat step {elapsed, UTC, not paused}, and that step advances the head to
// the slot's Main/Grace inside its phase. Otherwise the follow refuses as drift. No new
// statement, row or bound byte.
std::optional<ClockFollow> clock_follow_basis(Access &access, const ApplicationStateSnapshot &head,
                                              const PreparedApplicationBundle &bundle);
// #949 H1: the same basis for a head writer with no #312 bundle (the financial timer
// resolution): the operation that moves the head and the after-state it moves to.
std::optional<ClockFollow> clock_follow_basis(Access &access, const ApplicationStateSnapshot &head,
                                              const ApplicationOperationKey &operation,
                                              const ApplicationStateSnapshot &after,
                                              ClockFollowForm form = ClockFollowForm::successor);

// The single steps after the head CAS. Each changes() witness must be exactly
// one row, one cell, value 1. Statement failures use the writer's own path.
ClockWitness clock_changes(const SqliteWorkSession &session);
void clock_append_root(const SqliteWorkSession &session, const ClockFollow &follow);
void clock_move_slot(const SqliteWorkSession &session, const ClockFollow &follow);
ClockWitness clock_joined(const SqliteWorkSession &session);
ClockReadback clock_readback(Access &access, const ClockFollow &follow,
                             const PreparedApplicationBundle &bundle);

// The owner's complete follow: head witness, root, slot and readback. Every
// governed stage uses it; the acceptance-only arms reuse it or its steps.
ClockFollowWitness clock_follow(Access &access, const ClockFollow &follow,
                                const PreparedApplicationBundle &bundle);
// The same follow after the caller took the head witness itself, directly after the head
// CAS: root, slot and readback. #949 H2: the financial acceptance takes the witness at once
// and completes the follow after its refund row, which the readback's lookup needs.
ClockFollowWitness clock_follow(Access &access, const ClockFollow &follow,
                                const PreparedApplicationBundle &bundle, ClockWitness head_changes);
// #949 H1: the follow of a head writer with no #312 record. After head witness, root, slot
// and the joined readback, `own_record` reads the caller's own typed record back in the same
// session and returns whether it is exactly the staged one; false fails the unit as
// sql_failure.
ClockWitness clock_follow(Access &access, const ClockFollow &follow,
                          const std::function<bool()> &own_record);

// Retained-result fence (brief P1/P2), after a successful lookup and before
// disclosure: on the routed heads the record's own root, selected by key, must
// exactly echo it. A record needs no root only on a store with no slot and no
// kind-0 root. Contradiction fails the unit as {rolled_back, sql_failure}.
// The own root's installation, timer and lineage must equal the slot
// document's (r5 correction 03); `installation`, when the caller's work carries
// it in typed form, must equal both.
void clock_closure_fence(const SqliteWorkSession &session, const SqliteBundleLimits &limits,
                         const RecordedApplicationBundle &record,
                         const std::optional<std::string> &installation = std::nullopt);
// #949 H1 replay fence: the same fence over a retained record with no #312 bundle (the
// financial timer resolution): its operation, the head it moved from and the after-state it
// moved to.
void clock_closure_fence(const SqliteWorkSession &session, const SqliteBundleLimits &limits,
                         const ApplicationOperationKey &operation,
                         const ApplicationStateSnapshot &before,
                         const ApplicationStateSnapshot &after,
                         const std::optional<std::string> &installation = std::nullopt);

} // namespace subathon::server::bundle_access

#ifdef SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS
namespace subathon::server::detail {
// Acceptance-only W2–W4 owner variant (sqlite_clock_checkpoint.cpp). The fixture
// service object calls these in place of the ordinary stage and around COMMIT.
ApplicationBundleStageResult clock_fixture_stage(const SqliteWorkSession &session,
                                                 const SqliteBundleLimits &limits,
                                                 const PreparedApplicationBundle &bundle);
void clock_fixture_commit_failed(const SqliteWorkSession &session);

// #949 T2 (advisor 949.3), acceptance-only, after #834's V834-3b/K834-2 readback receipt
// (ClockFixtureArmReceipt::readback). One entry per same-session readback that the financial
// refund acceptance's follow completes before COMMIT: the operation it followed, the main
// cells of its joined head/slot/root read and the typed #312 closure it read back. Defined
// only in the fixture owner variant; take() returns the entries recorded since the last take
// and clears them. The fixture variant of sqlite_financial_refunds.cpp records each entry at
// the acceptance's real readback call.
struct ClockFinancialReadback {
    ApplicationOperationKey operation;
    SqlRow joined;
    RecordedApplicationBundle closure;
};
void record_clock_financial_readback(ClockFinancialReadback readback);
std::vector<ClockFinancialReadback> take_clock_financial_readbacks();
} // namespace subathon::server::detail
#endif
