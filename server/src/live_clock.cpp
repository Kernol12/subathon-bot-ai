// SPDX-License-Identifier: GPL-3.0-or-later
// #1328 STORAGE-003b live clock runtime: the contract is live_clock.hpp and rows RT1-RT38 of
// tests/qt/storage_836/EXAMPLES.md. The clock's state lives in one State object on the owner
// thread; every store completion and every wake holds it weakly, so a destroyed clock ignores
// late completions.
#include "live_clock.hpp"

#include "clock_head_move_p.hpp"
#include "clock_start_checkpoint.hpp"

#include <QTimer>
#include <QtLogging>
#include <algorithm>
#include <chrono>
#include <deque>
#include <limits>
#include <stdexcept>
#include <subathon/core/pause_policy.hpp>
#include <subathon/core/timer_lifecycle.hpp>
#include <utility>

namespace subathon::server::detail {
namespace {
constexpr std::size_t journal_cap = 1024; // N13
constexpr int max_failed_reads = 60;      // in a row (#1692)

// The ref of one entropy read: its 32 bytes as 64 lowercase hex characters.
std::optional<std::string> fresh_ref(ReferenceEntropy &entropy) {
    const auto read = entropy.read32();
    if (read.error != ReferenceEntropyError::none || read.received != read.bytes.size())
        return std::nullopt;
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (const auto b : read.bytes) {
        out += digits[b >> 4];
        out += digits[b & 0x0f];
    }
    return out;
}

// The writer's report of a body that rolled back by itself: the read's success.
bool read_ok(const LiveReadOutcome &o) {
    return o.transaction == TransactionOutcome::rolled_back && o.error == WorkError::not_committed;
}
// The store was locked and the outcome is known: a passing failure (#1692).
bool read_busy(const LiveReadOutcome &o) {
    return o.error == WorkError::busy && (o.transaction == TransactionOutcome::not_started ||
                                          o.transaction == TransactionOutcome::rolled_back);
}
} // namespace

// ---- QtLiveScheduler ----
QtLiveScheduler::QtLiveScheduler() : timer_(std::make_unique<QTimer>()) {
    timer_->setSingleShot(true);
    timer_->setTimerType(Qt::PreciseTimer); // N11
    QObject::connect(timer_.get(), &QTimer::timeout, [this] {
        auto wake = std::move(wake_);
        wake_ = nullptr;
        if (wake)
            wake();
    });
}
QtLiveScheduler::~QtLiveScheduler() = default;
void QtLiveScheduler::arm(std::int64_t delay_ms, std::function<void()> wake) {
    wake_ = std::move(wake);
    // A delay beyond QTimer's int range wakes early; the wake rule then re-arms (N6).
    const auto delay = std::clamp<std::int64_t>(delay_ms, 0, std::numeric_limits<int>::max());
    timer_->start(std::chrono::milliseconds(delay));
}
void QtLiveScheduler::cancel() {
    timer_->stop();
    wake_ = nullptr;
}

// ---- LiveClock ----
struct LiveClock::State : std::enable_shared_from_this<LiveClock::State> {
    // One observation the clock issued: its ref, lineage and monotonic reading (N3, N13).
    struct Issued {
        std::string observation_ref, lineage;
        std::int64_t monotonic_ms{0};
    };

    State(SqliteWriter &w, LiveClockPorts p) : writer(w), ports(std::move(p)) {}

    SqliteWriter &writer;
    LiveClockPorts ports;
    bool entered{false};
    std::optional<LiveUnavailable> unavailable{LiveUnavailable::not_started};
    // The running cut.
    std::string head_token, lineage;
    qint64 revision{0}, cadence_ms{default_checkpoint_cadence_ms}; // the default until a read
    bool reread{false};       // read the head again before the next store request (N14, resync)
    bool reading{false};      // a read of resync() waits at the writer
    bool retry{false};        // the armed wake tries a failed read again (#1692)
    int failed_reads{0};      // queued reads of resync() that failed in a row
    std::int64_t anchor_m{0}; // the monotonic reading of the head's anchor (elapsed base)
    std::int64_t ack_m{0};    // the monotonic reading of the last acknowledged write (N7)
    std::optional<core::TimerClockStep> step; // the durable heartbeat since the anchor
    core::TimerState timer;
    core::PauseState pause;
    LiveConfig config;
    std::optional<std::int64_t> last_m; // the last monotonic reading
    std::deque<Issued> journal;
    std::function<void()> resumed; // on_resumed() (#1783)

    bool latched() const {
        return unavailable && *unavailable != LiveUnavailable::not_started &&
               *unavailable != LiveUnavailable::entering;
    }
    // Stops the clock visibly: nothing is armed or written afterwards (N5).
    void latch(LiveUnavailable why) {
        unavailable = why;
        retry = false;
        ports.scheduler.cancel();
    }
    // One sample; a failed sampler or a decreasing monotonic reading latches unqualified.
    std::optional<ReferenceClockSample> sample() {
        const auto result = ports.sampler.sample();
        const auto *s = std::get_if<ReferenceClockSample>(&result);
        if (!s || (last_m && s->monotonic_ms < *last_m)) {
            latch(LiveUnavailable::unqualified);
            return std::nullopt;
        }
        last_m = s->monotonic_ms;
        return *s;
    }
    // A fresh ref; an entropy failure leaves no qualified observation (unqualified).
    std::optional<std::string> ref() {
        auto r = fresh_ref(ports.entropy);
        if (!r)
            latch(LiveUnavailable::unqualified);
        return r;
    }
    void record(std::string observation_ref, std::string issued_lineage, std::int64_t m) {
        journal.push_back({std::move(observation_ref), std::move(issued_lineage), m});
        if (journal.size() > journal_cap)
            journal.pop_front();
    }
    // The journal entry of the observation that produced `head`, if this clock issued it.
    std::optional<Issued> issued(const ApplicationStateSnapshot &head) const {
        const auto decoded = clock_head::decode_sas1(head.envelope.document);
        if (!decoded)
            return std::nullopt;
        for (const auto &entry : journal)
            if (entry.observation_ref == decoded->clock.observation_ref)
                return entry;
        return std::nullopt;
    }
    std::weak_ptr<State> weak() { return weak_from_this(); }
    // Called where `pause` was set, with its state before and after the clock is armed again.
    void signal_resumed(bool was_paused) const {
        if (was_paused && pause.reasons.empty() && !unavailable && resumed)
            resumed();
    }

    // ---- Cadence (N6, N7) ----
    // While a retry is set its wake stays; an earlier write that completes late must not move it.
    void arm() {
        if (retry)
            return;
        if (unavailable || timer.lifecycle != core::TimerLifecycle::Active) {
            ports.scheduler.cancel();
            return;
        }
        const auto now = sample();
        if (!now)
            return;
        std::optional<std::int64_t> delay;
        if (pause.reasons.empty())
            delay = ack_m + cadence_ms - now->monotonic_ms;
        if (const auto &end = config.config.hard_end_utc_ms) {
            const auto until = *end - now->utc_ms;
            delay = delay ? std::min(*delay, until) : until;
        }
        if (!delay) {
            ports.scheduler.cancel();
            return;
        }
        arm_wake(std::max<std::int64_t>(0, *delay));
    }
    // The way back of a write that found the writer busy. A retry reads first, and a timer that
    // is not Active has no checkpoint.
    void rearm_after_cadence() {
        if (!retry && timer.lifecycle == core::TimerLifecycle::Active)
            arm_wake(cadence_ms);
    }
    void arm_wake(std::int64_t delay) {
        ports.scheduler.arm(delay, [w = weak()] {
            if (const auto s = w.lock())
                s->wake();
        });
    }
    void wake() {
        if (std::exchange(retry, false)) { // also while entering
            resync();
            return;
        }
        if (unavailable)
            return;
        if (reread) {
            resync();
            return;
        }
        const auto now = sample();
        if (!now)
            return;
        const auto &end = config.config.hard_end_utc_ms;
        if (now->monotonic_ms < ack_m + cadence_ms && !(end && now->utc_ms >= *end)) {
            arm(); // early: re-arm without a write (RT16)
            return;
        }
        const auto observation = ref();
        if (!observation)
            return;
        LiveClockStore::CheckpointRequest request{
            {head_token, revision},
            config,
            {*observation, lineage, now->utc_ms, now->monotonic_ms - anchor_m}};
        const auto admitted = LiveClockStore::checkpoint(writer, std::move(request),
                                                         [w = weak(), at = *now](LiveOutcome o) {
                                                             if (const auto s = w.lock())
                                                                 s->checkpointed(o, at);
                                                         });
        refused_admission(admitted);
    }
    // Writer busy or queue_full only re-arm; any other admission refusal stops (N5).
    void refused_admission(StorageError e) {
        if (e == StorageError::none)
            return;
        if (e == StorageError::busy || e == StorageError::queue_full)
            rearm_after_cadence();
        else
            latch(LiveUnavailable::stopped);
    }
    // A write's acknowledged outcome: heartbeat keeps a step; semantic moves the anchor.
    void acknowledged(const LiveOutcome &o, const ReferenceClockSample &at) {
        journal.clear(); // N13
        ack_m = at.monotonic_ms;
        if (o.write == LiveWrite::heartbeat) {
            step = core::TimerClockStep{at.monotonic_ms - anchor_m, at.utc_ms, false};
            return;
        }
        head_token = o.head->token;
        revision = o.revision;
        timer = o.head->timer;
        anchor_m = at.monotonic_ms;
        step.reset();
    }
    void checkpointed(const LiveOutcome &o, const ReferenceClockSample &at) {
        if (latched())
            return;
        if (o.transaction == TransactionOutcome::committed && o.head) {
            acknowledged(o, at);
            arm();
            return;
        }
        // none: a pause reason was active and nothing was written.
        if (o.transaction == TransactionOutcome::rolled_back &&
            o.error == WorkError::not_committed && o.refused == LiveRefusal::none) {
            arm();
            return;
        }
        unacknowledged(o);
    }
    // A refusal or a writer failure (N5): stale cuts resync; busy re-arms; others stop.
    void unacknowledged(const LiveOutcome &o) {
        if (o.refused == LiveRefusal::stale_head || o.refused == LiveRefusal::stale_revision) {
            resync();
            return;
        }
        if (o.transaction != TransactionOutcome::outcome_unknown && o.error == WorkError::busy &&
            o.refused == LiveRefusal::none) {
            rearm_after_cadence();
            return;
        }
        if (o.refused == LiveRefusal::review_pending) {
            latch(LiveUnavailable::review_pending);
            return;
        }
        latch(LiveUnavailable::stopped);
    }

    // ---- Resync: one read, then the clock's own head or a journal hit (N3, N4) ----
    // A running clock keeps its cut until the read, so support that arrives meanwhile is not
    // refused (#1690); `reread` keeps it from writing with that cut. Without a cut it is entering.
    // A successful read sets the wake by the due rule. The clock never waits for two reads: while
    // one waits or a retry is set, a caller queues nothing, and only its `failed` runs.
    // Only the pause path passes callbacks (R988-4). `then` runs once after a successful resync,
    // `failed` once on every other path: a failed read, the state gone, a latch or not_started.
    void resync(std::function<void()> then = {}, std::function<void()> failed = {}) {
        if (reading || retry) {
            if (failed)
                failed();
            return;
        }
        if (unavailable)
            unavailable = LiveUnavailable::entering;
        else
            reread = true;
        const auto admitted = LiveClockStore::read(
            writer, [w = weak(), then = std::move(then), failed](LiveReadOutcome o) {
                if (const auto s = w.lock()) {
                    s->reading = false;
                    s->resynced(o, then, failed);
                } else if (failed)
                    failed();
            });
        reading = admitted == StorageError::none;
        if (!reading) {
            read_failed(admitted == StorageError::busy || admitted == StorageError::queue_full);
            if (failed)
                failed();
        }
    }
    // A failed read of resync() (#1692): one retry a cadence later, or the stop.
    void read_failed(bool passing) {
        if (!passing || ++failed_reads == max_failed_reads) {
            latch(LiveUnavailable::stopped);
            qWarning("clock.resync.stopped");
            return;
        }
        retry = true;
        arm_wake(cadence_ms);
    }
    void resynced(const LiveReadOutcome &o, const std::function<void()> &then,
                  const std::function<void()> &failed) {
        const auto fail = [&failed] {
            if (failed)
                failed();
        };
        if (latched())
            return fail();
        if (!read_ok(o)) {
            read_failed(read_busy(o));
            return fail();
        }
        retry = false; // an immediate read may come before it
        failed_reads = 0;
        if (!o.cut || o.cut->head.timer.lifecycle == core::TimerLifecycle::Ready) {
            unavailable = LiveUnavailable::not_started;
            ports.scheduler.cancel();
            return fail(); // the pause answers not_started (TL G2)
        }
        const auto &cut = *o.cut;
        if (cut.pending) {
            latch(LiveUnavailable::review_pending);
            return fail();
        }
        if (cut.head.token != head_token) {
            const auto entry = issued(cut.head);
            // A head this clock did not observe, or one with a heartbeat it did not write.
            if (!entry || cut.heartbeat || cut.clock_lineage != entry->lineage) {
                latch(LiveUnavailable::reanchor_required);
                return fail();
            }
            head_token = cut.head.token;
            lineage = entry->lineage;
            anchor_m = ack_m = entry->monotonic_ms;
            step.reset();
            journal.clear(); // N13: an adopted head
        } else {
            if (cut.clock_lineage != lineage) {
                latch(LiveUnavailable::reanchor_required);
                return fail();
            }
            step = cut.heartbeat;
        }
        const auto resolved = ports.config(cut.head.configuration_ref);
        if (!resolved) {
            latch(LiveUnavailable::configuration);
            return fail();
        }
        config = *resolved;
        revision = cut.revision;
        cadence_ms = cut.cadence_ms;
        const bool was_paused = !pause.reasons.empty();
        pause = cut.pause;
        timer = cut.head.timer;
        reread = false;
        unavailable.reset();
        arm();
        signal_resumed(was_paused);
        if (then)
            then();
    }

    // ---- Entry (D7, 836.1 D10, N9, N10) ----
    void enter() {
        if (entered)
            return;
        entered = true;
        unavailable = LiveUnavailable::entering;
        const auto admitted = LiveClockStore::read(writer, [w = weak()](LiveReadOutcome o) {
            if (const auto s = w.lock())
                s->entry_read(o);
        });
        if (admitted != StorageError::none)
            latch(LiveUnavailable::stopped);
    }
    void entry_read(const LiveReadOutcome &o) {
        if (latched())
            return;
        if (!read_ok(o)) {
            latch(LiveUnavailable::stopped);
            return;
        }
        if (!o.cut || o.cut->head.timer.lifecycle == core::TimerLifecycle::Ready) {
            unavailable = LiveUnavailable::not_started;
            return;
        }
        const auto cut = *o.cut;
        if (cut.pending) {
            latch(LiveUnavailable::review_pending);
            return;
        }
        const auto resolved = ports.config(cut.head.configuration_ref);
        if (!resolved) {
            latch(LiveUnavailable::configuration);
            return;
        }
        const auto now = sample();
        if (!now)
            return;
        const auto new_lineage = ref();
        const auto observation = new_lineage ? ref() : std::nullopt;
        if (!observation)
            return;
        LiveClockStore::AnchorRequest request{{cut.head.token, cut.revision},
                                              *resolved,
                                              {*observation, *new_lineage, now->utc_ms, 0},
                                              core::DowntimePolicy::Freeze};
        const auto admitted = LiveClockStore::anchor(
            writer, std::move(request),
            [w = weak(), at = *now, anchored_lineage = *new_lineage](LiveOutcome a) {
                if (const auto s = w.lock())
                    s->anchored(a, at, anchored_lineage);
            });
        if (admitted != StorageError::none)
            latch(LiveUnavailable::stopped);
    }
    // After the anchor's COMMIT its sample is the head's anchor. One read then gives the slot
    // pause that Freeze left, and the clock arms (Finished heads arm nothing).
    void anchored(const LiveOutcome &o, const ReferenceClockSample &at,
                  const std::string &anchored_lineage) {
        if (latched())
            return;
        if (o.transaction != TransactionOutcome::committed || !o.head) {
            latch(o.refused == LiveRefusal::review_pending ? LiveUnavailable::review_pending
                                                           : LiveUnavailable::stopped);
            return;
        }
        lineage = anchored_lineage;
        acknowledged(o, at);
        resync();
    }

    // ---- Start (N8) ----
    std::variant<LiveStartObservation, LiveUnavailable> issue_start() {
        if (latched() || unavailable == LiveUnavailable::entering)
            return *unavailable;
        const auto now = sample();
        if (!now)
            return LiveUnavailable::unqualified;
        const auto start_lineage = ref();
        const auto observation = start_lineage ? ref() : std::nullopt;
        if (!observation)
            return LiveUnavailable::unqualified;
        record(*observation, *start_lineage, now->monotonic_ms);
        return LiveStartObservation{*observation, *start_lineage, now->utc_ms};
    }
    void started() {
        if (latched())
            return;
        resync();
    }
    bool read_again() {
        if (latched())
            return false;
        const auto o = LiveClockStore::read_now(writer);
        if (read_busy(o)) {
            reread = true; // for the next wake; not counted
            return false;
        }
        resynced(o, {}, {});
        return !unavailable;
    }

    // ---- Projection (D11, N14) ----
    std::variant<LiveCut, LiveUnavailable> project(const ApplicationStateSnapshot &head) {
        if (unavailable)
            return *unavailable;
        const auto now = sample();
        if (!now)
            return LiveUnavailable::unqualified;
        if (head.token != head_token) {
            const auto entry = issued(head);
            if (!entry) {
                latch(LiveUnavailable::reanchor_required);
                return LiveUnavailable::reanchor_required;
            }
            if (head.configuration_ref != config.configuration_ref) {
                const auto resolved = ports.config(head.configuration_ref);
                if (!resolved) {
                    latch(LiveUnavailable::configuration);
                    return LiveUnavailable::configuration;
                }
                config = *resolved;
            }
            head_token = head.token;
            lineage = entry->lineage;
            anchor_m = ack_m = entry->monotonic_ms;
            step.reset();
            timer = head.timer;
            reread = true;
            journal.clear(); // N13: an adopted head
        }
        LiveCut cut;
        cut.head_token = head.token;
        cut.clock_lineage = lineage;
        cut.utc_ms = now->utc_ms;
        cut.paused = !pause.reasons.empty();
        cut.advanced = head.timer;
        if (head.timer.lifecycle != core::TimerLifecycle::Finished) {
            const auto elapsed = now->monotonic_ms - anchor_m;
            if (step)
                cut.segments.push_back(*step);
            cut.segments.push_back(
                {elapsed - (step ? step->elapsed_ms : 0), now->utc_ms, cut.paused});
            try {
                for (const auto &segment : cut.segments) {
                    auto advanced = core::advance_timer(cut.advanced, config.config, segment);
                    cut.advanced = advanced.state;
                    cut.transitions.insert(cut.transitions.end(), advanced.transitions.begin(),
                                           advanced.transitions.end());
                }
            } catch (const std::invalid_argument &) {
                latch(LiveUnavailable::stopped); // a head core cannot advance
                return LiveUnavailable::stopped;
            }
        }
        const auto observation = ref();
        if (!observation)
            return LiveUnavailable::unqualified;
        cut.observation_ref = *observation;
        record(*observation, lineage, now->monotonic_ms);
        return cut;
    }

    // ---- Manual pause (D8) ----
    void set_manual_pause(bool on, LiveClockStore::Done done) {
        if (unavailable) {
            LiveOutcome refused;
            refused.error = WorkError::writer_unavailable; // the clock cannot serve the pause
            done(std::move(refused));
            return;
        }
        if (reread) {
            // R988-4 (TL G2): the request completes exactly once. A resync that does not
            // succeed answers writer_unavailable; the caller then reads unavailable():
            // not_started (no head or a Ready head) or the latch.
            auto shared_done = std::make_shared<LiveClockStore::Done>(std::move(done));
            resync([this, on, shared_done] { set_manual_pause(on, std::move(*shared_done)); },
                   [shared_done] {
                       LiveOutcome refused;
                       refused.error = WorkError::writer_unavailable;
                       (*shared_done)(std::move(refused));
                   });
            return;
        }
        const auto now = sample();
        const auto observation = now ? ref() : std::nullopt;
        if (!observation) {
            LiveOutcome refused;
            refused.error = WorkError::writer_unavailable;
            done(std::move(refused));
            return;
        }
        LiveClockStore::PauseRequest request{
            {head_token, revision},
            config,
            {*observation, lineage, now->utc_ms, now->monotonic_ms - anchor_m},
            on};
        auto shared_done = std::make_shared<LiveClockStore::Done>(std::move(done));
        const auto admitted = LiveClockStore::set_manual_pause(
            writer, std::move(request), [w = weak(), at = *now, on, shared_done](LiveOutcome o) {
                if (const auto s = w.lock())
                    s->paused(o, at, on);
                (*shared_done)(std::move(o));
            });
        if (admitted != StorageError::none) {
            refused_admission(admitted);
            LiveOutcome refused;
            refused.error = WorkError::writer_unavailable;
            (*shared_done)(std::move(refused));
        }
    }
    void paused(const LiveOutcome &o, const ReferenceClockSample &at, bool on) {
        if (latched())
            return;
        if (o.transaction == TransactionOutcome::committed && o.head) {
            acknowledged(o, at);
            const bool was_paused = !pause.reasons.empty();
            pause = core::set_pause_reason(pause, core::PauseReason::Manual, on);
            arm();
            signal_resumed(was_paused);
            return;
        }
        if (o.refused == LiveRefusal::unchanged || o.refused == LiveRefusal::finished)
            return; // nothing written; the clock is unchanged (S2, TL G2)
        unacknowledged(o);
    }
};

LiveClock::LiveClock(SqliteWriter &writer, LiveClockPorts ports)
    : state_(std::make_shared<State>(writer, std::move(ports))) {}
LiveClock::~LiveClock() { state_->ports.scheduler.cancel(); }
void LiveClock::enter() { state_->enter(); }
std::variant<LiveStartObservation, LiveUnavailable> LiveClock::issue_start() {
    return state_->issue_start();
}
void LiveClock::started() { state_->started(); }
bool LiveClock::reread() { return state_->read_again(); }
std::variant<LiveCut, LiveUnavailable> LiveClock::project(const ApplicationStateSnapshot &head) {
    return state_->project(head);
}
void LiveClock::set_manual_pause(bool on, LiveClockStore::Done done) {
    state_->set_manual_pause(on, std::move(done));
}
void LiveClock::on_resumed(std::function<void()> resumed) { state_->resumed = std::move(resumed); }
std::optional<LiveUnavailable> LiveClock::unavailable() const { return state_->unavailable; }

// ---- LiveRuleCreditClock (D11, N15) ----
LiveRuleCreditClock::LiveRuleCreditClock(LiveClock &clock) : clock_(clock) {}
std::optional<RuleCreditCut> LiveRuleCreditClock::advance(const SqliteWorkSession &,
                                                          const ApplicationStateSnapshot &head) {
    auto projected = clock_.project(head);
    auto *cut = std::get_if<LiveCut>(&projected);
    if (!cut)
        return std::nullopt;
    auto sas1 = clock_head::decode_sas1(head.envelope.document);
    if (!sas1)
        return std::nullopt;
    // The head's own configuration, policy ref, debt and balances; the cut's clock and timer.
    sas1->basis = head.token;
    sas1->clock.clock_lineage_ref = cut->clock_lineage;
    sas1->clock.observation_ref = cut->observation_ref;
    sas1->clock.observed_utc_ms = cut->utc_ms;
    sas1->clock.segments = cut->segments;
    sas1->timer = cut->advanced;
    RuleCreditCut out;
    out.advanced = head;
    out.advanced.timer = cut->advanced;
    out.advanced.envelope.document = clock_head::encode_sas1(*sas1);
    out.advance_explanation = "clock-observation-v1"; // application_service.cpp:1554
    out.transitions = std::move(cut->transitions);
    out.paused = cut->paused;
    return out;
}

} // namespace subathon::server::detail
