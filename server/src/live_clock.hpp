// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1328 STORAGE-003b: the live clock runtime. It samples time, drives LiveClockStore on the W5
// cadence, wakes at the hard end, anchors at normal entry and answers projections. Contract =
// this header + rows RT1-RT38 of tests/qt/storage_836/EXAMPLES.md. Design: #836 report part 2
// as accepted by advisor 836.1 (D7 without its reload route, D9-D13) and the #1328 report as
// accepted by advisor 1328.1 (N1-N17). N-n names a decision of the #1328 report. Everything runs
// on the writer's owner thread (sqlite_writer.hpp:174-175). The clock opens no SQL of its own:
// it only enqueues LiveClockStore works, and it answers or arms nothing that depends on a write
// before that write's COMMIT is acknowledged.
#include "live_clock_store.hpp"

#include <subathon/server/reference_runtime.hpp>
#include <subathon/server/rule_action_owner.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

class QTimer;

namespace subathon::server::detail {

// One single-shot wake on the owner thread; arm() replaces any armed wake (N6).
class LiveScheduler {
  public:
    virtual ~LiveScheduler() = default;
    virtual void arm(std::int64_t delay_ms, std::function<void()> wake) = 0; // delay >= 0
    virtual void cancel() = 0;
};
// Production: one QTimer, single-shot, Qt::PreciseTimer (N11), owned by the owner thread.
class QtLiveScheduler final : public LiveScheduler {
  public:
    QtLiveScheduler();
    ~QtLiveScheduler() override;
    void arm(std::int64_t delay_ms, std::function<void()> wake) override;
    void cancel() override;

  private:
    std::unique_ptr<QTimer> timer_;
    std::function<void()> wake_;
};

// Trusted ports composed by #1306; they outlive the clock.
struct LiveClockPorts {
    ReferenceClockSampler &sampler; // SystemReferenceClockSampler in production (D12, N17)
    ReferenceEntropy &entropy;      // read32() -> 64 hex chars: observation refs, new lineages
    LiveScheduler &scheduler;
    std::function<std::optional<LiveConfig>(const std::string &configuration_ref)> config; // D9
};

// Why the clock gives no cut. not_started and entering pass; the last four latch until the
// process restarts (N5): nothing is armed or written after them.
enum class LiveUnavailable : std::uint8_t {
    not_started,       // no head (before Start's W1), or a Ready head (R836-N3, N10)
    entering,          // the read after enter() or started() is not yet successful
    review_pending,    // a pending pair at entry (836.1 D10): the clock does not start
    unqualified,       // the sampler failed, or its monotonic reading decreased
    reanchor_required, // the head moved by an observation this clock did not issue (N4)
    configuration,     // no LiveConfig for the head's configuration_ref
    stopped,           // unknown COMMIT outcome, writer failure, other refusal but a pause finished
};

// What a writer applies to `head` to reach now (D5): its observation and segments, in order.
struct LiveCut {
    std::string head_token, clock_lineage, observation_ref; // observation_ref: fresh, issued
    std::int64_t utc_ms{0};
    // [the durable heartbeat step when one exists since the head's anchor, then
    //  {now - anchor elapsed - step elapsed, utc, paused}]; [] when the head is Finished.
    std::vector<core::TimerClockStep> segments;
    core::TimerState advanced; // advance_timer(head.timer, config, segments in order)
    std::vector<core::TimerTransition> transitions;
    bool paused{false}; // a pause reason is active in the slot
};
// What #1306's Start takes (TimerStartFacts::observed_utc_ms, issue_lineage) (N8).
struct LiveStartObservation {
    std::string observation_ref, clock_lineage;
    std::int64_t utc_ms{0};
};

class LiveClock final {
  public:
    LiveClock(SqliteWriter &, LiveClockPorts); // owner thread; arms and enqueues nothing
    ~LiveClock();                              // cancels the wake
    LiveClock(const LiveClock &) = delete;
    LiveClock &operator=(const LiveClock &) = delete;

    // Normal entry, once, before any project() (D7, 836.1 D10). One LiveClockStore::read
    // (N1), then: no head -> not_started; Ready head -> not_started (N10); pending ->
    // review_pending; no LiveConfig -> configuration; otherwise one anchor (Freeze) at a fresh
    // sample with a new lineage and elapsed 0, Finished heads included (N9). After its COMMIT
    // the anchor's sample is the head's anchor; Active heads are armed (Cadence below).
    void enter();
    // Start (N8): a fresh sample and a new lineage, recorded in the journal. #1306 stages W1
    // with them and calls started() after its COMMIT; started() resyncs (Resync below). #1588: so
    // does a manual correction after its acknowledged COMMIT, at the observation of its project().
    std::variant<LiveStartObservation, LiveUnavailable> issue_start();
    void started();
    // After another owner's committed credit (#1681): the same read and arming within this call, so
    // that no other turn finds the clock without its cut. False when it gives none afterwards, or
    // when the writer is not idle: then the clock keeps its state and reads at its next wake.
    [[nodiscard]] bool reread();

    // Projection for a writer about to move `head` (D11), inside that writer's work. A fresh
    // sample; head.token == the clock's head -> the cut from the clock's anchor; otherwise
    // the head's SAS1 observation_ref is looked up in the journal: found -> the clock adopts
    // that head with the journal sample as its anchor and no heartbeat, and re-reads the
    // revision before its next store request; not found -> reanchor_required (N14). Every
    // answered cut records its observation in the journal. Reads no SQL; writes nothing.
    std::variant<LiveCut, LiveUnavailable> project(const ApplicationStateSnapshot &head);

    // Manual pause on/off for #988's command (D8): LiveClockStore::set_manual_pause at a fresh
    // sample; `done` gets the store outcome on the owner thread. A semantic outcome moves the
    // anchor to that sample and re-arms (Cadence below).
    void set_manual_pause(bool on, LiveClockStore::Done done);

    // #1783: `resumed` runs on the owner thread each time an acknowledged pause change or a resync
    // shows that the last pause reason has ended, once the clock gives an unpaused cut again. The
    // read at entry is no such end. It runs inside a writer completion: it may only queue work.
    // One receiver, the latest. A later producer of pause changes must end in the same signal.
    void on_resumed(std::function<void()> resumed);

    // The latched or passing state; nullopt while running.
    std::optional<LiveUnavailable> unavailable() const;

    // Cadence (D13, N6, N7). due = the monotonic of the sample of the last acknowledged write
    // of this clock (anchor, heartbeat, semantic, pause) or of an adopted head's journal entry
    // + the slot's cadence_ms. One wake is armed, delay = min(due - now, hard_end - utc),
    // floored at 0, the hard-end term only when the LiveConfig enables a hard end:
    // - Active, no pause reason: both terms;
    // - Active with a pause reason: the hard-end term only (nothing when disabled);
    // - Ready, Finished, review_pending, latched: nothing is armed.
    // A wake samples once. It writes only when now >= due or utc >= hard end; otherwise it
    // re-arms. Its one checkpoint carries elapsed = now - anchor (since the head's anchor),
    // the clock's lineage and a fresh observation ref; a late wake uses its actual elapsed,
    // and missed dues are never written (no catch-up).
    // Outcome -> heartbeat: keep the step {elapsed, utc}; semantic: the head and revision of
    // the outcome, anchor = this sample, no step; none (paused): unchanged; finished: nothing
    // armed. Each acknowledged write clears the journal (N13). Writer busy or queue_full:
    // re-arm at now + cadence, for an Active timer only. stale_head or stale_revision: Resync.
    // Resync: one LiveClockStore::read; the head is the clock's, or its SAS1 observation_ref
    // is in the journal (adopt); otherwise reanchor_required. Then the due rule above. A running
    // clock keeps answering project() from its cut until that read, and writes nothing (#1690).
    // Asked again meanwhile, it queues no second read: the waiting read sets the wake, and a pause
    // is refused as writer_unavailable.
    // Failed read (#1692): it read nothing and changed nothing. Passing are busy and queue_full at
    // admission, and WorkError::busy with not_started or rolled_back. A passing failure replaces
    // the wake by one retry a cadence later (default_checkpoint_cadence_ms before the first
    // successful read), also while paused, Finished or entering; that wake reads before anything
    // else. The 60th failure in a row, or any other failure at once, latches `stopped` and logs
    // clock.resync.stopped. Each queued read counts once; only a successful read sets the count
    // back. reread()'s own busy read is only noted.
    // Until a read succeeds the clock is as during the read: with a cut it answers project(), so
    // support is credited or recorded once, at its own time, and it starts no write; without a cut
    // it stays `entering`. The cut stays right because in this program the pause changes only with
    // the head; keyed recovery (keyed_recovery_store.cpp) is the exception and is not part of it.
    // A write admitted earlier still counts, and its completion leaves the retry. A pause is
    // refused once as writer_unavailable and never replayed: the one whose read failed, and every
    // one while a retry is set, at once and without a read.
    // After the successful read the due rule applies at once. The time comes from the anchor and
    // the stored heartbeat, never from the time of the retry. If the server ends before that read,
    // the time since the last stored value is lost, as after any end.

  private:
    struct State;
    std::shared_ptr<State> state_; // completions hold it weakly
};

// D11, #1121's port (PR #1327). advance() answers project(head): `advanced` = head with the
// cut's timer and an SAS1 envelope {basis head.token, the cut's lineage, observation, UTC
// and segments, the head's own policy ref} (N15); advance_explanation "clock-observation-v1"
// (application_service.cpp:1554); the cut's transitions and paused. nullopt for every
// LiveUnavailable. It reads nothing from the session. (STOP B, the host's after-state: #1336.)
class LiveRuleCreditClock final : public RuleCreditClock {
  public:
    explicit LiveRuleCreditClock(LiveClock &);
    std::optional<RuleCreditCut> advance(const SqliteWorkSession &,
                                         const ApplicationStateSnapshot &head) override;

  private:
    LiveClock &clock_;
};

} // namespace subathon::server::detail
