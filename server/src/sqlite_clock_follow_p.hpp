// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #834 governed checkpoint follow of the #312 application stage on the routed
// successor heads (routed_successor: 22, 23, v24 and v25); any other governing head
// refuses.
// Access::stage checks the selected slot before its writes; after its head CAS
// the owner appends the kind-0 root, moves the slot by CAS and reads the full
// closure back in the same session, before the caller's COMMIT.
#include "sqlite_application_bundle_access_p.hpp"

#include <optional>

namespace subathon::server::bundle_access {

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

// Selects and checks the slot against the current head before any write. The
// selected root's installation, timer and lineage must equal the slot
// document's, which binds them for this follow (r5 correction 03).
// Absent on a legacy store or when the store has no slot (the slotless head
// keeps its trigger refusal); a slot without its root refuses. Drift fails the
// unit as sql_failure before any write; counter exhaustion fails it as the
// writer's own resource_limit, also before any write.
std::optional<ClockFollow> clock_follow_basis(Access &access, const ApplicationStateSnapshot &head,
                                              const PreparedApplicationBundle &bundle);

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

} // namespace subathon::server::bundle_access

#ifdef SUBATHON_STORAGE_003_W2_W5_TEST_ACCESS
namespace subathon::server::detail {
// Acceptance-only W2–W4 owner variant (sqlite_clock_checkpoint.cpp). The fixture
// service object calls these in place of the ordinary stage and around COMMIT.
ApplicationBundleStageResult clock_fixture_stage(const SqliteWorkSession &session,
                                                 const SqliteBundleLimits &limits,
                                                 const PreparedApplicationBundle &bundle);
void clock_fixture_commit_failed(const SqliteWorkSession &session);
} // namespace subathon::server::detail
#endif
