// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 tests stage PR2b (#1020, advisor 1020.14): wake, stop and close notice. Rows
// OC21-OC28, OC35, OC36, OC47-OC52, OC56, OC58, OC62, OC63, OC70, OC71 of PR #1037,
// plus the inherited C040P1-1 and C040P1-2.
#include "fixture.hpp"
#include <limits>

using namespace api040;
namespace {
constexpr std::uint64_t ms = 1000000, t = 1000 * ms; // elapsed instant t = 1000 ms
const host::CloseFrame c4401{4401, "auth"}, c4409{4409, "perm"};
bool same(const std::optional<host::CloseFrame> &a, const host::CloseFrame &b) {
    return a && a->code == b.code && a->reason == b.reason;
}
void require_requested(const host::OrderedStep &s, const host::CloseFrame &c, const char *where) {
    require(s.kind == Kind::close && s.cause == host::LatchCause::requested && same(s.close, c),
            where);
}
// The base §5 server Close of cause stop; its code is the native profile's, not asserted.
void require_stop_close(const host::OrderedStep &s, const char *where) {
    require(s.kind == Kind::close && s.cause == host::LatchCause::stop && s.close, where);
}
void require_woken(ORig &r, unsigned before, const char *where) {
    require(r.wakes.load() > before, where);
}
// Qt-only elapsed failure: elapsed is unavailable around the Qt call only (C040P1-6).
template <class F> auto qt_without_time(ORig &r, F f) {
    r.elapsed->available = false;
    auto result = f();
    r.elapsed->available = true;
    return result;
}
// Latches missed through a native refusal of a pushed head; callers assert the latch.
void latch_missed(ORig &r, const host::PeerLease &p, host::ConnectionRef &ref) {
    (void)ref.push(reply("M"));
    r.native.refuse_next = 1;
    (void)r.turn(p);
}
// Lets Qt owner turns run for a bounded wall time (fixture supervision only), so a
// due or undue wake has the chance to show.
void pump() { QTest::qWait(50); }
bool woke(ORig &r, unsigned n) {
    return QTest::qWaitFor([&] { return r.script->woke == n; }, wait_ms);
}
// Waits until no association is held: commands ended or released (a disconnect or a
// latch may release a queued command without a cancellation event, as in HL04).
void settled(ORig &r) {
    require(QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; }, wait_ms),
            "Commands and leases settled");
}
// The stop fence with the fake IO owner kept alive for the following IO steps.
void stop_fence(ORig &r) {
    r.transport->hold_network = true;
    r.instance->request_stop();
    require(QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
            "Stop fence");
}
// Moves elapsed to `at` and waits for an owner (Qt) sample of exactly `at` (§1.20 tick).
bool owner_sampled(ORig &r, std::uint64_t at) {
    const auto before = r.elapsed->owner_reads.load();
    r.elapsed->now = at;
    return QTest::qWaitFor(
        [&] {
            return r.elapsed->owner_reads.load() > before && r.elapsed->owner_last.load() == at;
        },
        wait_ms);
}
// Runs every owner turn already queued, e.g. the follow-up turn the host posts after a
// command ends (Engine::wake): a marker queued later on the Qt owner runs after them.
// Twice, in case one of them queues one more turn.
void drain_owner() {
    for (int i = 0; i < 2; ++i) {
        QObject context; // cancels the marker if the wait fails
        bool reached = false;
        QMetaObject::invokeMethod(&context, [&] { reached = true; }, Qt::QueuedConnection);
        require(QTest::qWaitFor([&] { return reached; }, wait_ms), "Owner turns drained");
    }
}
// Releases the held fake network once the host has handed the barrier over.
void release_network(ORig &r) {
    require(QTest::qWaitFor([&] { return bool(r.transport->barrier); }, wait_ms),
            "Network barrier handed over");
    r.transport->acknowledge();
}
struct Peer {
    host::PeerLease p;
    host::ConnectionRef ref;
};
// V1020I-1: an elapsed source that, once armed, runs `action` inside the first Qt-owner
// sample at or after `at`, then delegates to the fixture's source. Passed through the
// existing Hooks.elapsed seam; the action runs while the host holds no lock.
class Tripwire final : public native_ws::ElapsedSource {
  public:
    std::shared_ptr<Elapsed> inner;
    std::uint64_t at = 0;
    std::function<void()> action;
    mutable std::atomic<bool> armed{false}, fired{false};
    const std::thread::id owner = std::this_thread::get_id();
    std::variant<native_ws::ElapsedInstant, native_ws::ElapsedUnavailable>
    sample() const noexcept override {
        if (std::this_thread::get_id() == owner && inner->now.load() >= at &&
            armed.exchange(false)) {
            action();
            fired = true;
        }
        return inner->sample();
    }
};
// Replaces r's cold host by one whose elapsed source is `trip` (the Hooks.elapsed seam),
// as ORig builds it otherwise.
void use_tripwire(ORig &r, const std::shared_ptr<Tripwire> &trip) {
    trip->inner = r.elapsed;
    host::Options o;
    o.store_path = r.store.path.toStdString();
    o.writer_limits = account_sessions_fixture::limits();
    o.writer_limits.pending_batches = 128;
    o.ordered_close = miss_close;
    r.instance.reset();
    r.instance =
        hooks::HostAccess::create(std::move(o), std::make_unique<TransportOwner>(r.transport),
                                  std::make_unique<ScriptDispatcher>(r.script),
                                  {trip, [l = r.log, w = r.wake_count](const auto &e) {
                                       (void)w;
                                       l->add(e);
                                   }});
}
Peer ordered(ORig &r) {
    r.start();
    auto p = r.peer();
    success(r.mark(p), "Mark P");
    auto ref = r.ref_of(p);
    r.elapsed->now = t;
    return {std::move(p), std::move(ref)};
}
} // namespace
// Wake rows rely on §1.20 (advisor 1020.16): while a wake is armed or pending, the
// owner's 10 ms tick samples the elapsed source, so a due wake fires within wait_ms.
class Api040StopTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void OC21_wake_in_elapsed_domain() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(60000), "arm_wake(60000) at t");
            r.elapsed->now = t + 59999 * ms;
            pump();
            require(r.script->woke == 0, "No wake before t+60000");
            r.elapsed->now = t + 60000 * ms;
            require(woke(r, 1), "Wake command at t+60000 (elapsed domain)");
            r.stop();
        });
    }
    void OC22_rearm_and_latch_data() {
        QTest::addColumn<bool>("latch");
        QTest::newRow("replace") << false;
        QTest::newRow("latch") << true;
    }
    void OC22_rearm_and_latch() {
        QFETCH(bool, latch);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(1000), "Wake at t+1000");
            if (latch) {
                success(ref.fence(c4401, std::nullopt, std::nullopt), "Latch requested");
                failure(ref.arm_wake(1), host::Failure::disconnected, "arm_wake after a latch");
            } else
                success(ref.arm_wake(3000), "Re-arm at t+3000");
            r.elapsed->now = t + 1000 * ms;
            pump();
            require(r.script->woke == 0, "The first deadline no longer fires");
            if (!latch) {
                r.elapsed->now = t + 3000 * ms;
                require(woke(r, 1), "Only the second deadline remains");
                pump();
                require(r.script->woke == 1, "It fires once");
            }
            r.stop();
        });
    }
    void OC23_wake_pending_for_association_data() {
        QTest::addColumn<int>("mode"); // 0 frees one; 1 re-arms; 2 elapsed failure
        QTest::newRow("free") << 0;
        QTest::newRow("rearm") << 1;
        QTest::newRow("elapsed") << 2;
    }
    void OC23_wake_pending_for_association() {
        QFETCH(int, mode);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(1000), "Wake at t+1000");
            for (int i = 0; i < 8; ++i)
                success(ref.push(reply("M")), "Pushes hold P's 8 associations");
            require(owner_sampled(r, t + 1000 * ms), "Owner tick samples the old deadline (§1.20)");
            require(r.instance->inspect().associations == 8 && r.script->woke == 0,
                    "Wake pending while P holds all 8");
            if (mode == 2) { // failure stays injected until IO's wake is observed
                const unsigned woken = r.wakes;
                r.elapsed->available = false;
                const bool io_woken = QTest::qWaitFor([&] { return r.wakes > woken; }, wait_ms);
                r.elapsed->available = true;
                require(io_woken, "Elapsed failure while pending wakes IO");
                require_missed({r.step(p)}, "Elapsed failure while pending: missed");
                r.elapsed->now = t + 2000 * ms;
                pump();
                require(r.script->woke == 0, "The pending wake never runs");
                return r.stop();
            }
            if (mode == 1) // replaces the pending wake: deadline (t+1000)+5000
                success(ref.arm_wake(5000), "Re-arm while pending, all eight held");
            (void)r.step(p); // IO admits one push: one association frees
            if (mode == 1) {
                require(owner_sampled(r, t + 5999 * ms) &&
                            r.instance->inspect().associations == 7 && r.script->woke == 0,
                        "Sampled at t+5999: the replacement neither stamped nor run early");
                r.elapsed->now = t + 6000 * ms;
            }
            require(woke(r, 1), mode == 1 ? "The replacement fires at t+6000"
                                          : "Wake admitted when an association frees");
            r.stop();
        });
    }
    void OC24_elapsed_failure_with_armed_wake() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(1), "Wake armed");
            const unsigned woken = r.wakes;
            r.elapsed->available = false; // held until IO's wake is observed
            const bool io_woken = QTest::qWaitFor([&] { return r.wakes > woken; }, wait_ms);
            r.elapsed->available = true;
            require(io_woken, "The missed latch wakes IO");
            require_missed({r.step(p)}, "Elapsed failure with a wake armed: missed");
            r.elapsed->now = t + 2 * ms; // past the wake's deadline
            pump();
            require(r.script->woke == 0, "The wake is not run after the failure");
            r.stop();
        });
    }
    void OC25_wake_command_pushes() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M0")), "Earlier lease");
            struct Seen { // owned: written on the Qt owner, outlives this frame
                bool has_ref = false;
                std::optional<host::Result<host::Admitted>> pushed;
            };
            const auto seen = std::make_shared<Seen>();
            r.script->on_wake = [seen](host::CommandHandle &h, host::ConnectionRef &w) {
                seen->has_ref = h.connection().has_value();
                seen->pushed = w.push(reply("M"));
            };
            success(ref.arm_wake(1), "Wake at t+1");
            r.elapsed->now = t + 1 * ms;
            require(woke(r, 1), "Wake command runs");
            require(seen->has_ref && seen->pushed, "The wake handle yields P's ConnectionRef");
            success(*seen->pushed, "Push from the wake command (C040P1-5)");
            r.turn(p);
            require(r.native.items == std::vector<Item>{push_item("M0"), push_item("M")},
                    "M after earlier leases; no reply of the wake");
            r.stop();
        });
    }
    void OC26_disconnect_close_notice() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            struct Notice { // owned, synchronized: outlives this frame if a late notice comes
                std::mutex m;
                unsigned count = 0, during = 1;
                std::size_t ended = 0;
                bool on_owner = false;
            };
            const auto n = std::make_shared<Notice>();
            r.script->on_closed = [n, log = r.log, owner = std::this_thread::get_id()] {
                std::lock_guard lock(n->m);
                ++n->count;
                n->ended = log->count(K::command_ended);
                n->on_owner = std::this_thread::get_id() == owner;
            };
            const auto seen = [n] {
                std::lock_guard lock(n->m);
                return std::tuple(n->count, n->during, n->ended, n->on_owner);
            };
            r.script->on['1'] = [&r, &p, n](host::CommandHandle &h) {
                r.disconnect(p);
                {
                    std::lock_guard lock(n->m);
                    n->during = n->count;
                }
                success(h.finish(), "C1 ends");
            };
            r.submit_all(p, {"1", "2"});
            r.resolved(2); // R and C1 ended
            require(QTest::qWaitFor([&] { return std::get<0>(seen()) == 1; }, wait_ms),
                    "Close notice after C1 ended");
            const auto [count, during, ended, on_owner] = seen();
            require(during == 0 && ended == 2 && on_owner,
                    "Notice after C1's actual end (R and C1 ended), on the Qt owner");
            require(r.script->entered.back() == "1", "C2 cancelled");
            pump();
            require(std::get<0>(seen()) == 1, "Exactly once");
            failure(ref.push(reply("N")), host::Failure::disconnected, "Later push");
            require(QTest::qWaitFor([&] { return r.instance->inspect().diagnostic_reserves == 0; },
                                    wait_ms),
                    "Owner cleanup");
            failure(ref.push(reply("N")), host::Failure::disconnected, "Inert after cleanup");
            r.stop();
        });
    }
    void OC27_stop_with_output_and_wake() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const auto cleanup_at_notice = std::make_shared<std::atomic<std::size_t>>(1); // owned
            r.script->on_closed = [cleanup_at_notice, log = r.log] {
                *cleanup_at_notice = log->count(K::owner_cleanup);
            };
            success(ref.push(reply("M1")), "M1");
            (void)r.step(p); // M1 admitted
            success(ref.push(reply("M2")), "M2 unadmitted");
            success(ref.arm_wake(1000), "Armed wake");
            success(r.submit(p, "4"), "C4 queued"); // no Qt turn before the stop fence
            stop_fence(r);
            require_stop_close(r.step(p), "First turn after stop: server Close");
            require(r.native.items == std::vector<Item>{push_item("M1")} &&
                        r.native.attempts == std::vector<std::string>{"M1"},
                    "M2 discarded, never tried");
            failure(ref.push(reply("N")), host::Failure::stopping,
                    "stopping precedes disconnected (V040P1-5)");
            r.elapsed->now = t + 2000 * ms;
            release_network(r);
            require(QTest::qWaitFor([&] { return r.instance->inspect().owner_cleanup; }, wait_ms),
                    "Shutdown completes");
            require(r.script->closed == 1 && cleanup_at_notice->load() == 0,
                    "One close notice, before owner cleanup");
            failure(ref.push(reply("N")), host::Failure::stopping, "Also after the notice");
            require(r.script->woke == 0 && r.script->entered.back() == "R",
                    "C4 and the wake cancelled");
        });
    }
    void OC28_ref_after_host_cleanup() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            r.stop();
            failure(ref.push(reply("N")), host::Failure::stopping, "push after stop");
            failure(ref.arm_wake(1), host::Failure::disconnected, "arm_wake after cleanup");
            failure(ref.fence(std::nullopt, 1000, std::nullopt), host::Failure::disconnected,
                    "fence after cleanup");
            r.instance.reset();
            require(std::holds_alternative<host::Failure>(ref.push(reply("N"))) &&
                        std::holds_alternative<host::Failure>(ref.arm_wake(1)) &&
                        std::holds_alternative<host::Failure>(
                            ref.fence(std::nullopt, 1000, std::nullopt)),
                    "Inert after the host is gone");
        });
    }
    void OC35_missed_close_from_queue_deadline() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            r.script->on['1'] = [e = r.elapsed](host::CommandHandle &h) {
                e->now = t + 5000 * ms; // C2, admitted at t, reaches its deadline
                success(h.finish(), "C1 ends without reply: only the latch can wake IO");
            };
            const unsigned woken = r.wakes;
            r.submit_all(p, {"1", "2"});
            r.resolved(3);
            require_woken(r, woken, "The missed latch wakes IO");
            require_missed({r.step(p)}, "First turn: the supplied ordered Close 4500");
            require(r.native.attempts.empty(), "Nothing tried after the latch");
            require(r.script->entered.back() == "1", "C2 cancelled before entry");
            r.stop();
        });
    }
    void OC36_stop_close_on_first_turn() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Unadmitted M");
            const unsigned woken = r.wakes;
            stop_fence(r);
            require_woken(r, woken, "The stop fence wakes IO");
            require_stop_close(r.step(p), "First turn after the delay: server Close");
            require(r.native.attempts.empty(), "M discarded, never tried");
        });
    }
    void OC47_refs_after_cleanup_data() {
        QTest::addColumn<bool>("stopped");
        QTest::newRow("before_stop") << false;
        QTest::newRow("after_stop") << true;
    }
    void OC47_refs_after_cleanup() {
        QFETCH(bool, stopped);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            if (stopped)
                r.stop();
            else {
                r.disconnect(p);
                require(
                    QTest::qWaitFor([&] { return r.instance->inspect().diagnostic_reserves == 0; },
                                    wait_ms),
                    "Owner cleanup");
            }
            failure(ref.fence(std::nullopt, 1000, std::nullopt), host::Failure::disconnected,
                    "fence after cleanup");
            failure(ref.push(reply("N")),
                    stopped ? host::Failure::stopping : host::Failure::disconnected,
                    "push after cleanup");
            failure(ref.arm_wake(1000), host::Failure::disconnected, "arm_wake after cleanup");
            if (!stopped)
                r.stop();
        });
    }
    void OC48_io_latch_cancels_queued_data() {
        QTest::addColumn<bool>("queued");
        QTest::newRow("queued") << true;
        QTest::newRow("idle") << false; // nothing else for Qt: only the latch's Qt wake helps
    }
    void OC48_io_latch_cancels_queued() {
        QFETCH(bool, queued);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Head M");
            r.native.refuse_next = 1;
            if (!queued) {     // §1.6 Wake: a latch set by IO posts a Qt wake
                drain_owner(); // no setup turn left to deliver the notice
                require_missed(r.turn(p), "IO latches missed");
                require(QTest::qWaitFor([&] { return r.script->closed == 1; }, wait_ms),
                        "IO's latch posts a Qt wake: close notice");
                pump();
                require(r.script->closed == 1, "Close notice once");
                return r.stop();
            }
            const auto s = r.transport->on_io([&] { // Qt idle throughout
                success(r.transport->ingress->try_submit(p, bytes("2"), host::RouteId::installation,
                                                         bytes("d")),
                        "C2 queued");
                return success(r.transport->ingress->ordered_step(p, r.native), "IO step");
            });
            require_missed({s}, "IO latches missed");
            settled(r);
            require(r.script->entered.back() == "R", "Qt cancels C2 without entry");
            require(QTest::qWaitFor([&] { return r.script->closed == 1; }, wait_ms),
                    "Close notice");
            pump();
            require(r.script->closed == 1, "Close notice once");
            r.stop();
        });
    }
    void OC49_transport_failure_then_disconnect() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Head M");
            r.transport->on_io([&] {
                success(r.transport->ingress->try_submit(p, bytes("2"), host::RouteId::installation,
                                                         bytes("d")),
                        "C2 queued");
                r.transport->ingress->transport_closed(p);
                r.transport->ingress->disconnected(p);
            });
            r.native.refuse_next = 1;
            const auto s = r.step(p);
            require(s.kind == Kind::close && s.cause == host::LatchCause::transport && !s.close,
                    "transport once; no Close of ours; missed adds nothing");
            require(r.native.attempts.empty(), "Head never tried");
            settled(r);
            require(r.script->entered.back() == "R", "C2 cancelled (base effects)");
            require(QTest::qWaitFor([&] { return r.script->closed == 1; }, wait_ms),
                    "Close notice");
            pump();
            require(r.script->closed == 1, "Close notice once");
            r.stop();
        });
    }
    void OC50_latch_against_entry_data() {
        QTest::addColumn<bool>("latch_first");
        QTest::newRow("latch_first") << true;
        QTest::newRow("entry_first") << false;
    }
    void OC50_latch_against_entry() {
        QFETCH(bool, latch_first);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Head M");
            host::OrderedStep s;
            if (latch_first) {
                r.native.refuse_next = 1;
                s = r.transport->on_io([&] {
                    success(r.transport->ingress->try_submit(
                                p, bytes("2"), host::RouteId::installation, bytes("d")),
                            "C2 queued");
                    return success(r.transport->ingress->ordered_step(p, r.native), "IO step");
                });
            } else {
                r.submit_all(p, {"2"});
                r.resolved(2); // C2 ran; its reply waits behind M
                r.native.refuse_next = 1;
                s = r.step(p);
            }
            require_missed({s}, "The latch section");
            if (latch_first)
                settled(r);
            require(r.script->entered.back() == (latch_first ? "R" : "2"),
                    latch_first ? "Latch first: C2 cancelled" : "Entry first: C2 ran");
            require(r.native.items.empty() && r.native.attempts == std::vector<std::string>{"M"},
                    "C2's reply never admitted; never both");
            r.stop();
        });
    }
    void OC51_wake_without_deadline_data() {
        QTest::addColumn<int>("kind"); // 0 ms->ns product, 1 t + d sum, 2 no sample
        QTest::newRow("overflow") << 0;
        QTest::newRow("addition") << 1;
        QTest::newRow("unavailable") << 2;
    }
    void OC51_wake_without_deadline() {
        QFETCH(int, kind);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(1000), "W1 armed");
            if (kind == 1) // t + d*1e6 = 18446744073709000000 still fits
                success(ref.arm_wake(18446744072709), "Largest representable deadline");
            const unsigned woken = r.wakes;
            failure(kind == 0   ? ref.arm_wake(std::numeric_limits<std::uint64_t>::max())
                    : kind == 1 ? ref.arm_wake(18446744072710) // product fits, sum overflows
                                : qt_without_time(r, [&] { return ref.arm_wake(1000); }),
                    host::Failure::elapsed_unavailable, "Deadline not representable or sampled");
            require_woken(r, woken, "The missed latch wakes IO");
            require_missed({r.step(p)}, "First turn: missed");
            r.elapsed->now = t + 2000 * ms;
            pump();
            require(r.script->woke == 0, "Earlier wake cancelled");
            r.stop();
        });
    }
    void OC52_arm_wake_refusals() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(1000), "W armed");
            failure(r.transport->on_io([&] { return ref.arm_wake(1); }),
                    host::Failure::wrong_thread, "Off owner");
            r.elapsed->now = t + 1 * ms;
            pump();
            require(r.script->woke == 0, "The off-owner call installed nothing");
            r.elapsed->now = t + 1000 * ms;
            require(woke(r, 1), "The original W still fires at t+1000");
            success(ref.arm_wake(1000), "Fresh wake W2 at t+2000");
            success(ref.fence(c4401, std::nullopt, std::nullopt), "Latch");
            failure(r.transport->on_io([&] { return ref.arm_wake(1); }),
                    host::Failure::wrong_thread, "wrong_thread precedes disconnected");
            failure(ref.arm_wake(1), host::Failure::disconnected, "After a latch");
            failure(qt_without_time(r, [&] { return ref.arm_wake(1); }),
                    host::Failure::disconnected, "disconnected precedes elapsed_unavailable");
            r.elapsed->now = t + 3000 * ms;
            pump();
            require(r.script->woke == 1, "The latch cancelled W2");
            r.stop();
        });
    }
    void OC56_stop_keeps_requested_close() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4409, 1000, bytes("E")), "requested 4409 with E");
            stop_fence(r);
            require_requested(r.step(p), c4409, "First turn: the 4409 Close, not stop's");
            require(r.native.attempts.empty(), "E discarded untried");
            require(r.instance->inspect().diagnostic_reserves == 1,
                    "Reserve still charged before retirement");
            release_network(r);
            require(QTest::qWaitFor([&] { return r.instance->inspect().owner_cleanup; }, wait_ms),
                    "Owner cleanup after stop");
            require(r.instance->inspect().diagnostic_reserves == 0, "Reserve returned at stop");
            pump();
            require(r.instance->inspect().diagnostic_reserves == 0, "Returned once");
        });
    }
    void OC58_reserve_returned_at_cleanup_data() {
        QTest::addColumn<bool>("held");
        QTest::newRow("free") << false;
        QTest::newRow("held") << true;
    }
    void OC58_reserve_returned_at_cleanup() {
        QFETCH(bool, held);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            require(r.instance->inspect().diagnostic_reserves == 1, "Reserve taken at the mark");
            if (held)
                success(ref.fence(c4409, std::nullopt, bytes("E")), "E held");
            r.disconnect(p);
            require(QTest::qWaitFor([&] { return r.instance->inspect().diagnostic_reserves == 0; },
                                    wait_ms),
                    "Reserve returned at owner cleanup");
            pump();
            require(r.instance->inspect().diagnostic_reserves == 0 && r.native.attempts.empty(),
                    "Returned once; E never sent");
            r.stop();
        });
    }
    void OC62_diagnostic_before_stop() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const unsigned woken = r.wakes;
            success(ref.fence(c4409, 1000, bytes("E")), "requested 4409 with E and D");
            require_woken(r, woken, "The latch and cutoff wake IO");
            const auto first = r.step(p);
            require(first.kind == Kind::admitted &&
                        r.native.items ==
                            std::vector<Item>{{host::OutputKind::diagnostic, "", "E"}},
                    "IO's attempt first: E admitted");
            stop_fence(r);
            require_requested(r.step(p), c4409, "Stop discards nothing; Close 4409");
            require(r.native.attempts == std::vector<std::string>{"E"}, "E sent once");
        });
    }
    void OC63_stop_before_diagnostic() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const unsigned woken = r.wakes;
            success(ref.fence(c4409, 1000, bytes("E")), "requested 4409 with E and D");
            require_woken(r, woken, "The latch and cutoff wake IO");
            stop_fence(r);
            require_requested(r.step(p), c4409, "Stop first: Close 4409");
            require(r.native.attempts.empty(), "E never sent");
        });
    }
    void OC70_rearm_after_stamp() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(1000), "W at t+1000");
            struct Gate { // owned: one accepted unit stays pending until the test opens it
                bool open = false, c1_done = false, w_after_c1 = false;
                std::function<void()> next;
            };
            const auto g = std::make_shared<Gate>();
            r.script->on_wake = [g](auto &, auto &) { g->w_after_c1 = g->c1_done; };
            // The pending completion owns the Script (the host's dispatcher shares it), so a
            // drain in ~Rig after ORig's members are gone still finds it; weak links: no cycle.
            g->next = [w = std::weak_ptr<Gate>(g), ws = std::weak_ptr<Script>(r.script)] {
                const auto s = ws.lock();
                if (!s)
                    return;
                admitted(s->active->forward([](auto c) { return read_installation(c); },
                                            [w, s](auto) {
                                                s->failures.call([&] {
                                                    const auto g = w.lock();
                                                    if (g && !g->open)
                                                        return g->next(); // next held unit
                                                    if (g)
                                                        g->c1_done = true;
                                                    success(s->active->finish(), "C1 ends");
                                                });
                                            }));
            };
            r.script->on['1'] = [g, e = r.elapsed](host::CommandHandle &) {
                e->now = t + 1000 * ms; // W's deadline: the §1.20 tick stamps W
                g->next();
            };
            r.submit_all(p, {"1"});
            const bool stamped = QTest::qWaitFor(
                [&] { return r.instance->inspect().associations >= 2; }, wait_ms); // C1 + W
            const auto rearmed = ref.arm_wake(1000);
            g->open = true; // release the held unit: C1 ends
            require(stamped, "W stamped behind active C1 before the re-arm");
            success(rearmed, "arm_wake while W is stamped");
            const auto w_after_c1 = [&] { return g->w_after_c1; };
            require(woke(r, 1) && w_after_c1(), "W runs in order after C1");
            require(owner_sampled(r, t + 1999 * ms) && r.instance->inspect().associations == 0 &&
                        r.script->woke == 1,
                    "Sampled at t+1999: the new wake neither stamped nor run early");
            r.elapsed->now = t + 2000 * ms;
            require(woke(r, 2), "A new wake armed for t+2000");
            r.stop();
        });
    }
    void OC71_stop_after_close_notice() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            r.disconnect(p);
            const bool notice = QTest::qWaitFor([&] { return r.script->closed == 1; }, wait_ms);
            stop_fence(r);
            failure(ref.push(reply("N")), host::Failure::stopping,
                    "push: stopping precedes disconnected (V040P1-5)");
            failure(ref.arm_wake(1), host::Failure::disconnected, "arm_wake: disconnected");
            require(notice, "Close notice ran before the stop fence");
        });
    }
    // C040P1-1 with C040P1-6: Qt-only elapsed failure around the push, restored before
    // IO steps, so only push's own sample fails (IO's sampling stays intact).
    void C040P1_1_push_without_time() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const unsigned woken = r.wakes;
            failure(qt_without_time(r, [&] { return ref.push(reply("M")); }),
                    host::Failure::elapsed_unavailable, "push without time");
            require_woken(r, woken, "The missed latch wakes IO");
            require_missed({r.step(p)}, "First turn: missed and the ordered Close");
            require(r.native.attempts.empty(), "Nothing admitted or tried");
            r.stop();
        });
    }
    void C040P1_2_refusal_order_pairs_data() {
        QTest::addColumn<bool>("mark");
        QTest::newRow("mark") << true;
        QTest::newRow("push") << false;
    }
    void C040P1_2_refusal_order_pairs() {
        QFETCH(bool, mark);
        scenario([&] {
            if (mark) { // no startup ordered Close: every first mark could be unavailable
                ORig r({}, false);
                r.start();
                auto a = r.peer();
                r.submit_all(a, {"1"});
                failure(r.mark(a), host::Failure::invalid_completion,
                        "invalid_completion precedes unavailable");
                auto b = r.peer();
                success(hooks::HostAccess::refuse_next_diagnostic_reserve(*r.instance), "Fault");
                failure(r.mark(b), host::Failure::unavailable,
                        "unavailable precedes resource_limit");
                r.resolved(1);
                return r.stop();
            }
            ORig r([](host::Options &o) { o.limits.response_bytes = 4; });
            r.start();
            auto u = r.peer();
            std::vector<host::PeerLease> ps;
            std::vector<host::ConnectionRef> refs;
            for (int i = 0; i < 3; ++i) {
                ps.push_back(r.peer());
                success(r.mark(ps.back()), "Mark");
                refs.push_back(r.ref_of(ps.back()));
            }
            latch_missed(r, ps[0], refs[0]);
            struct Pushes { // owned: the body runs on the Qt owner, possibly in a teardown drain
                std::optional<host::Result<host::Admitted>> latched, open;
            };
            const auto out = std::make_shared<Pushes>();
            r.script->on['1'] = [out, a = refs[0], b = refs[1],
                                 ws = std::weak_ptr<Script>(r.script)](host::CommandHandle &h) {
                admitted(h.forward(
                    [out, a, b](auto c) mutable -> QVariant {
                        out->latched = a.push(reply("12345"));
                        out->open = b.push(reply("12345"));
                        return read_installation(c);
                    },
                    [ws](auto) {
                        if (const auto s = ws.lock())
                            s->failures.call([&] { success(s->active->finish(), "Body ends"); });
                    }));
            };
            r.submit_all(u, {"1"});
            r.resolved(4);
            require(out->latched && out->open, "Body ran");
            failure(*out->latched, host::Failure::disconnected,
                    "disconnected precedes invalid_completion");
            failure(*out->open, host::Failure::invalid_completion,
                    "invalid_completion precedes resource_limit");
            failure(qt_without_time(r, [&] { return refs[2].push(reply("12345")); }),
                    host::Failure::resource_limit, "resource_limit precedes elapsed_unavailable");
            r.stop();
        });
    }
    // Fix round 2, V1020I-3: push and mark refuse stopping only at or after the stop fence
    // (corrections §1.4 table, §1.2; corrections-2 §1.12). The test thread is the Qt owner
    // and runs no event between request_stop and the call, so the fence has not run yet.
    void STOP_FENCE_ORDER_data() {
        QTest::addColumn<bool>("mark");
        QTest::newRow("push") << false;
        QTest::newRow("mark") << true;
    }
    void STOP_FENCE_ORDER() {
        QFETCH(bool, mark);
        scenario([&] {
            ORig r;
            r.start();
            auto p = r.peer();
            std::optional<host::ConnectionRef> ref;
            if (!mark) {
                success(r.mark(p), "Mark P");
                ref.emplace(r.ref_of(p));
            }
            r.transport->hold_network = true;
            r.instance->request_stop();
            require(r.log->count(K::stop_consumed) == 0, "Stop requested, fence not yet run");
            const auto result = mark ? r.mark(p) : ref->push(reply("M"));
            require(std::holds_alternative<host::Admitted>(result),
                    "Before the stop fence: admitted on an open peer with capacity");
            require(QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
                    "Stop fence");
            const auto s = r.step(p);
            require(s.kind == Kind::close && s.cause == host::LatchCause::stop &&
                        r.native.attempts.empty(),
                    "The fence latches stop; nothing is tried");
        });
    }
    // Fix round 2, V1020I-1: IO latches transport between the Qt wake service's open check
    // and its stamp (the Tripwire runs it inside the Qt sample). The latch cancels the wake:
    // no wake command is stamped or announced (corrections §1.6 Qt side, §1.7).
    void WAKE_STAMP_AFTER_IO_LATCH() {
        scenario([] {
            ORig r;
            const auto trip = std::make_shared<Tripwire>();
            trip->inner = r.elapsed;
            {
                host::Options o;
                o.store_path = r.store.path.toStdString();
                o.writer_limits = account_sessions_fixture::limits();
                o.writer_limits.pending_batches = 128;
                o.ordered_close = miss_close;
                r.instance.reset();
                r.instance = hooks::HostAccess::create(
                    std::move(o), std::make_unique<TransportOwner>(r.transport),
                    std::make_unique<ScriptDispatcher>(r.script),
                    {trip, [l = r.log, w = r.wake_count](const auto &e) {
                         (void)w;
                         l->add(e);
                     }});
            }
            auto [p, ref] = ordered(r);
            struct Disarm { // the action borrows this frame
                Tripwire &t;
                ~Disarm() { t.armed = false; }
            } disarm{*trip};
            trip->at = t + 1000 * ms;
            trip->action = [&r, &p] {
                r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            };
            success(ref.arm_wake(1000), "Wake at t+1000");
            const auto admitted = r.log->count(K::command_admitted);
            trip->armed = true;
            r.elapsed->now = t + 1000 * ms;
            require(QTest::qWaitFor([&] { return trip->fired.load() && r.script->closed == 1; },
                                    wait_ms),
                    "IO latched inside the Qt sample; close notice");
            pump();
            require(r.log->count(K::command_admitted) == admitted && r.script->woke == 0,
                    "The latch cancels the wake: no wake command stamped");
            r.stop();
        });
    }
    // Fix round 3, V1020I-5 and V1020I-6: a stop request the Qt owner has not consumed yet
    // changes nothing for an ordered peer. "The first consumed stop request closes
    // application admission" (api-host-lifecycle-v1.md l.237-238), and the stop fence
    // latches stop on every open ordered peer (corrections §1.8, l.236-238; first cause,
    // §1.6 l.154-155). submit: try_submit after request_stop, before the fence, on an open
    // peer with capacity is admitted (corrections §1.3 l.72-73: stopping finds the latch
    // already set). entry: a request arriving inside entry's own sample (between
    // consume_stop and the entry section) latches no missed; the fence then latches stop.
    void STOP_REQUEST_RACE_data() {
        QTest::addColumn<bool>("entry");
        QTest::newRow("submit") << false;
        QTest::newRow("entry") << true;
    }
    void STOP_REQUEST_RACE() {
        QFETCH(bool, entry);
        scenario([&] {
            ORig r;
            const auto trip = std::make_shared<Tripwire>();
            if (entry)
                use_tripwire(r, trip);
            // entry (advisor 1020.31): P's IO wake records the consumed stop fences each time
            // the host wakes P's IO owner, so a Close started before the fence shows. Static:
            // it outlives every post of this process's host; `rig` gates it to this frame.
            struct WakeProbe {
                std::atomic<ORig *> rig{nullptr};
                std::atomic<unsigned> posts{0}, before_fence{0};
                static void post(void *c) noexcept {
                    auto &w = *static_cast<WakeProbe *>(c);
                    if (auto *rig = w.rig.load()) {
                        ++w.posts;
                        if (rig->instance->inspect().stop_fences == 0)
                            ++w.before_fence;
                    }
                }
            };
            static WakeProbe probe;
            r.start();
            auto p = r.peer();
            success(r.transport->on_io([&] {
                return r.transport->ingress->mark_ordered(
                    p, entry ? host::OrderedWake{&probe, &WakeProbe::post} : r.wake_binding());
            }),
                    "Mark P");
            auto ref = r.ref_of(p);
            r.elapsed->now = t;
            struct Disarm { // the action and the probe borrow this frame
                Tripwire &t;
                ~Disarm() {
                    t.armed = false;
                    probe.rig = nullptr;
                }
            } disarm{*trip};
            r.transport->hold_network = true;
            // entry: IO steps inside C1's cancellation event, IO's first turn after the
            // fence's wake (V1020I-8, 1020.31).
            std::optional<host::Result<host::OrderedStep>> early;
            if (entry) {
                probe.rig = &r;
                trip->at = t;
                trip->action = [&r] { r.instance->request_stop(); };
                r.log->set_observer([&](const hooks::Event &e) {
                    if (e.kind != K::command_cancelled || early)
                        return;
                    early = r.transport->on_io(
                        [&] { return r.transport->ingress->ordered_step(p, r.native); });
                });
                trip->armed = true; // the next Qt sample is entry's, for C1
                success(r.submit(p, "1"), "C1 admitted before any stop request");
                require(QTest::qWaitFor([&] { return trip->fired.load() && early; }, wait_ms),
                        "Stop requested inside entry's sample; IO stepped at C1's cancellation");
                r.log->set_observer({});
            } else {
                r.instance->request_stop();
                require(r.log->count(K::stop_consumed) == 0, "Stop requested, fence not yet run");
                require(std::holds_alternative<host::Admitted>(r.submit(p, "1")),
                        "Before the stop fence: ordered try_submit admitted");
            }
            require(QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
                    "Stop fence");
            if (entry) {
                // The fence comes first: admission closes and the fence increments, then
                // queued commands are cancelled (api-host-lifecycle-v1.md l.237-239;
                // corrections §1.8 l.236-237).
                require(r.log->position(K::stop_consumed) < r.log->position(K::command_cancelled),
                        "Order: stop_consumed before C1's command_cancelled");
                // No Close starts before the fence: IO is woken for P only after it (§1.8
                // l.239-241, "on its first turn after the wake at the fence").
                require(probe.posts > 0 && probe.before_fence == 0,
                        "No Close before the fence: every IO wake of P follows it");
                require(std::holds_alternative<host::OrderedStep>(*early),
                        "IO stepped at C1's cancellation");
            }
            const auto s = entry ? std::get<host::OrderedStep>(*early) : r.step(p);
            require(s.kind == Kind::close && s.cause == host::LatchCause::stop,
                    "The fence latches stop, not missed");
            // The base §5 server Close, no status and no reason (api-host-lifecycle-v1.md
            // l.247-248 "the native profile's bounded server Close"; corrections §1.8 l.239-240).
            require(s.close && !s.close->code && s.close->reason.empty(),
                    "Stop's Close: present, no status, empty reason");
            require(r.script->entered.back() == "R", "C1 never entered");
        });
    }
};
QTEST_GUILESS_MAIN(Api040StopTests)
#include "stop_tests.moc"
