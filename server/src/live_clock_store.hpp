// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #836 STORAGE-003: the live checkpoint store, i.e. the writer works of the checkpoint adapter's
// normal-entry live projection. The contract is this header plus the examples table
// (tests/qt/storage_836/EXAMPLES.md). Sources: STORAGE-003 r3 (#318 comment 7062487409)
// l.51-74 (cadence, generation, semantic revision), l.85-91 and l.109 (restore), l.183-198 (hot
// slot); C1 = docs/contracts/storage-041-keyed-*-v1.md. D-n names a decision of the #836
// report (build/evidence/836/contract-draft-857665fd/report.md) as accepted by advisor 836.1.
// Every entry is one ordinary SqliteWriter work at the open() limits, run on the writer's owner
// thread; nothing is published before COMMIT is acknowledged.
//
// Invariant I1: between two head moves the live time is
// advance_timer(head, cfg, [last durable heartbeat step], {rest, utc, paused}).
#include <subathon/core/downtime_recovery.hpp>
#include <subathon/server/sqlite_application_bundle.hpp>
#include <subathon/server/sqlite_writer.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace subathon::server::detail {

// One qualified observation of the live clock (D12, D17). `elapsed_ms` is monotonic time since
// the observation of the expected head (its anchor), never a UTC difference.
struct LiveObservation {
    std::string observation_ref; // 1-4,096 bytes, fresh per observation
    std::string clock_lineage;   // must equal the slot document's clock_lineage (anchor: new one)
    std::int64_t utc_ms{0};
    std::int64_t elapsed_ms{0}; // >= 0
};
// The timer configuration of the head's configuration_ref (D9). Main has no decoder of a
// retained configuration to TimerConfig, so it is a caller input bound by reference.
struct LiveConfig {
    std::string configuration_ref;
    core::TimerConfig config;
};
// The checked cut a caller expects: head token and semantic revision. A pure generation change
// (a heartbeat) never stales a request (r3 l.72-73); a semantic revision does (REVIEW.md:69).
struct LiveExpected {
    std::string head_token;
    qint64 revision{0};
};

enum class LiveRefusal : std::uint8_t {
    none,
    invalid_input,       // empty/oversize ref, negative elapsed; before any SQL
    stale_head,          // head token differs from expected
    stale_revision,      // slot revision differs from expected
    stale_configuration, // head configuration_ref differs from LiveConfig's
    stale_lineage,       // observation lineage differs from the slot document's (not anchor)
    regressed,           // elapsed below the slot's durable heartbeat elapsed (S3)
    review_pending,      // the slot has a pending pair: C1 owns the cut (C1a L4)
    finished,            // lifecycle Finished: no live write changes it (U1F, D14)
    unchanged,           // pause: Manual already in the requested state; no write
    contradictory,       // durable projection is not advance(head, slot step) (D17)
    policy_unavailable,  // anchor: a downtime policy other than Freeze (cut S5, D7)
};

enum class LiveWrite : std::uint8_t {
    none,      // nothing written (refusal, paused, finished)
    heartbeat, // generation-only slot CAS (D2): S(g, r) -> S(g+1, r); no evidence, no state
    semantic,  // head move + kind-0 root + slot CAS: S(g, r) -> S(g+1, r+1)
};

struct LiveOutcome {
    TransactionOutcome transaction{TransactionOutcome::not_started};
    WorkError error{WorkError::none};
    LiveRefusal refused{LiveRefusal::none};
    LiveWrite write{LiveWrite::none};
    bool paused{false};                           // checkpoint: a pause reason was active
    std::optional<ApplicationStateSnapshot> head; // the committed head after the work
    qint64 generation{0}, revision{0};            // the committed slot counters
    std::vector<core::TimerTransition> transitions;
};

// Semantic writes (D5, D6, D16). From the cut (o, S(g, r)):
// - P = o's timer, or, when g > the root's counters[2] (a durable heartbeat exists), o's timer
//   with the slot's Main and Grace; P must equal advance_timer(o, cfg, {slot elapsed, slot utc,
//   false}) and keep o's lifecycle, phase and awaiting flag, else `contradictory`.
// - n's timer = advance_timer(P, cfg, {elapsed - slot elapsed, utc, paused}) (0 slot elapsed
//   without a heartbeat). n's SAS1 = o's with basis o, the observation, and segments
//   [{slot elapsed, slot utc, false} when a heartbeat exists, {rest, utc, paused}], so that
//   applying them to o in order (application_service.cpp:989-993) reproduces n.
// - operation key: scope "clock.live.v1", ref = hex SHA-256(lineage | be64 g | be64 r), with the
//   observation's clock lineage; state token n = generated_ref(op, "clock-live-state")
//   (keyed_recovery_store.cpp:739, :1303).
// - C1b K4 N1-N3 and H1-H4 (the shared clock_head_move_p helper), root (r+1, 0) member_count 1
//   with envelope (g, r, g+1, r+1), slot CAS WHERE base_token, generation, revision equal the
//   cut's and pending_revision IS NULL, then the L7-style joined readback; changes() = 1 each.
// - slot document: observation, clock_lineage, utc = the observation's, elapsed 0, qualified 1.

// #1328 (N1, accepted by advisor 1328.1 as STOP A): the cut as stored, for the live clock
// runtime's entry and resync. `heartbeat` is the slot document's {elapsed, utc, false} when the
// slot generation is above the root's counters[2]; otherwise absent.
struct LiveStoredCut {
    ApplicationStateSnapshot head; // typed row and its SAS1 envelope
    qint64 generation{0}, revision{0}, cadence_ms{0};
    std::string clock_lineage; // the slot document's
    std::optional<core::TimerClockStep> heartbeat;
    core::PauseState pause;
    bool pending{false};
    std::string timer_lineage; // of the event, kept over restarts, unlike clock_lineage
};
// #1588: a semantic write of another owner, with its own operation, token purpose and debt.
struct LiveEdit {
    ApplicationOperationKey operation;
    std::string purpose;
    core::TimerState timer;
    qint64 debt{0};
    std::vector<core::TimerClockStep> segments; // from the head to the observation, in order
};
// #1877: the saved clock that a restored copy shows, with its heartbeat.
struct LiveSaved {
    std::string head_token;
    core::TimerState timer;
    core::PauseState pause;
    std::int64_t utc_ms{0}; // of the heartbeat, otherwise the observation of the head
};
struct LiveReadOutcome {
    TransactionOutcome transaction{TransactionOutcome::not_started};
    WorkError error{WorkError::none};
    std::optional<LiveStoredCut> cut; // absent: no head and no slot (an empty store)
};

namespace testing {
class LiveClockStoreFixture;
}

class LiveClockStore final {
  public:
    using Done = std::function<void(LiveOutcome)>;

    // W5 live cadence step. Refusal order: invalid_input, stale_head, stale_revision,
    // stale_configuration, review_pending, finished, stale_lineage, regressed, contradictory.
    // Then, with A = advance_timer(P, cfg, step):
    // - a pause reason is active and A has no transition: none (paused = true);
    // - A has no transition and keeps P's lifecycle/phase/awaiting: heartbeat. Slot Main/Grace
    //   = A's; document observation, utc, elapsed = the request's (elapsed is since o's anchor);
    // - otherwise: semantic, with A's transitions (MainExpired, GraceStarted, GraceExpired,
    //   HardEndReached, Finished, as core proposes).
    struct CheckpointRequest {
        LiveExpected expected;
        LiveConfig config;
        LiveObservation observation;
    };
    static StorageError checkpoint(SqliteWriter &, CheckpointRequest, Done);

    // Manual pause on/off (D8). Refusals as checkpoint, then unchanged. Always semantic:
    // n = advance(P, step) with the pause in force before the change, then the slot pause =
    // core::set_pause_reason(pause, Manual, on).
    struct PauseRequest {
        LiveExpected expected;
        LiveConfig config;
        LiveObservation observation;
        bool manual{false};
    };
    static StorageError set_manual_pause(SqliteWriter &, PauseRequest, Done);

    // Normal-entry restore anchor (D7), the first write of a new process. `observation` carries
    // the new clock lineage and elapsed 0. Refusal order: invalid_input, stale_head,
    // stale_revision, stale_configuration, policy_unavailable, review_pending, contradictory.
    // A pending pair gives review_pending and the live clock does not start (836.1 D10: no C1
    // reload route). Freeze through core::preview_downtime_recovery on P, the slot pause and
    // checkpoint observation (slot document), the restart observation, gap Unknown and empty
    // schedule coverage (#1308), except when the saved slot UTC is later than restart UTC. Then the
    // coverage is unavailable, and a slot with schedule evidence (a Schedule pause, a ledger, a
    // frontier or a coverage hold) is refused. Keep both actual observations. Freeze preserves the
    // durable countdown and observes the fixed end at restart UTC. A prior finish stands.
    // F = preview.freeze. Always semantic, even when
    // F's timer is P (the head's SAS1 must name the new lineage). The segments are the
    // heartbeat step when one exists, then {0, restart utc, paused} only when F proposes a
    // transition, so that they reproduce n (D5). Slot pause = clear_pause_pending_at_restart(
    // F.pause) (C1b M3). A Finished head stays Finished (U1F).
    struct AnchorRequest {
        LiveExpected expected;
        LiveConfig config;
        LiveObservation observation;
        core::DowntimePolicy policy{core::DowntimePolicy::Freeze};
    };
    static StorageError anchor(SqliteWriter &, AnchorRequest, Done);

    // #1328 (N1): the current cut, read-only. One ordinary work that runs the checked cut's
    // selects without the expected-cut checks, then rolls back; nothing is written and no SQL
    // schema changes. Absent on an empty store; a head without a slot, or any stored data that
    // the checked cut refuses, fails the unit as sql_failure.
    static StorageError read(SqliteWriter &, std::function<void(LiveReadOutcome)>);
    // The same read at once, in the caller's turn (#1681). not_started and busy when the writer is
    // not idle.
    static LiveReadOutcome read_now(SqliteWriter &);
    // For check-backup (#1871), on the caller's session and read-only: whether the saved clock
    // belongs to this installation and timer and agrees with the head, as before a live write. A
    // pending pair is sound. Without `config` it is whether the store has neither a head nor a
    // slot. Stored data that the checked cut refuses ends the session as sql_failure.
    // With `config` it is also whether `balances`, those of the state in effect, are exactly the
    // ones in its document, and whether the current root is as clock_follow_basis needs it.
    [[nodiscard]] static bool sound(const SqliteWorkSession &, const std::string &installation,
                                    const std::string &timer_ref, const LiveConfig *config,
                                    const std::vector<ApplicationBalance> &balances = {});
    // #1877, on the caller's session and read-only: the clock that sound() accepts. Absent without
    // a head and a slot. Everything else, a pending pair too, ends the session as sql_failure.
    [[nodiscard]] static std::optional<LiveSaved> saved(const SqliteWorkSession &,
                                                        const std::string &installation,
                                                        const std::string &timer_ref,
                                                        const LiveConfig &);
    // #1588, on the caller's session: the cut that a command may edit. Absent without a head and a
    // slot. Everything else that sound() refuses, a pending pair too, ends the session as
    // sql_failure.
    [[nodiscard]] static std::optional<LiveStoredCut> editable(const SqliteWorkSession &,
                                                               const std::string &installation,
                                                               const std::string &timer_ref,
                                                               const LiveConfig &);
    // Writes `edit` over that cut as set_manual_pause writes: S(g, r) -> S(g+1, r+1), with the
    // pause and the balances kept. False without a write when live_checks refuse or the document
    // is too large. The caller commits, and tells the clock after the acknowledged COMMIT.
    [[nodiscard]] static bool stage(const SqliteWorkSession &, const LiveStoredCut &,
                                    const LiveConfig &, const LiveObservation &, const LiveEdit &);
    // A committed state by its token, typed. A missing one ends the session as sql_failure.
    [[nodiscard]] static ApplicationStateSnapshot state(const SqliteWorkSession &,
                                                        const std::string &token);

    // Writer refusals (wrong_thread, busy, ...) are returned unchanged. An unknown outcome
    // (lost COMMIT acknowledgement) is fail-closed by the writer; the caller reopens and
    // compares the exact old or new closure (W6.2-W6.3) before any further write or publication.

  private:
    // Acceptance-only seam (the testing friend): a hook before the joined readback.
    struct Seams {
        std::function<void(const SqliteWorkSession &)> before_readback;
    };
    static StorageError checkpoint(SqliteWriter &, CheckpointRequest, Seams, Done);
    static StorageError set_manual_pause(SqliteWriter &, PauseRequest, Seams, Done);
    static StorageError anchor(SqliteWriter &, AnchorRequest, Seams, Done);
    friend class testing::LiveClockStoreFixture;
};

} // namespace subathon::server::detail

// D3 lives in sqlite_clock_follow.cpp (above clock_follow_basis): the follow accepts a slot
// whose Main/Grace differ from the head only in the heartbeat form, and only for a successor
// whose clock starts with the durable heartbeat step (836.1). The keyed store asks for the
// strict form and refuses the heartbeat form as a1_cut (D4).
