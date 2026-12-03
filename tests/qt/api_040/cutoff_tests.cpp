// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 tests stage PR3 (#1020, advisors 1020.11 and 1020.24): IO cutoff at D, peer
// Close and native seams, plus I1020-WAKE-4. Rows OC29-OC34, OC39 (kernel half), OC46c,
// OC53 (host side), OC55, OC59-OC61, OC65-OC67 and OC73-OC76 of PR #1037. IO's write
// decisions go through Ingress::write_gate with the native state the contract names
// (#1023 seams as preconditions); only the first decision at each cutoff point and
// "no second Close" are asserted (1020.24).
#include "fixture.hpp"

using namespace api040;
namespace {
constexpr std::uint64_t ms = 1000000, t = 1000 * ms, D = t + 1000 * ms;
const host::CloseFrame c4401{4401, "auth"}, c4409{4409, "perm"};
using Action = host::WriteGate::Action;
struct Peer {
    host::PeerLease p;
    host::ConnectionRef ref;
};
Peer ordered(ORig &r) {
    r.start();
    auto p = r.peer();
    success(r.mark(p), "Mark P");
    auto ref = r.ref_of(p);
    r.elapsed->now = t;
    return {std::move(p), std::move(ref)};
}
// One kernel-handoff check by IO in its own fence section (§1.9, §1.17).
host::WriteGate gate(ORig &r, const host::PeerLease &p, host::NativeWriteState s = {}) {
    return r.transport->on_io(
        [&] { return success(r.transport->ingress->write_gate(p, s), "IO write check"); });
}
bool same(const std::optional<host::CloseFrame> &a, const host::CloseFrame &b) {
    return a && a->code == b.code && a->reason == b.reason;
}
// Moves elapsed to `at` and waits for an owner (Qt) sample of exactly `at` (§1.20 tick).
bool owner_sampled(ORig &r, std::uint64_t at) {
    const auto before = r.elapsed->owner_reads.load();
    r.elapsed->now = at;
    return QTest::qWaitFor(
        [&] { return r.elapsed->owner_reads > before && r.elapsed->owner_last == at; }, wait_ms);
}
// Removal of the torn-down peer, then exactly one close notice (C040C-3 wire outcome).
void require_one_notice_after_removal(ORig &r, const host::PeerLease &p) {
    r.disconnect(p);
    require(QTest::qWaitFor([&] { return r.script->closed == 1; }, wait_ms), "Close notice");
    QTest::qWait(50);
    require(r.script->closed == 1, "Close notice once");
}
} // namespace
class Api040CutoffTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // Control: a documented limitation (§1.9), not new behaviour.
    void OC29_check_before_cutoff() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            r.elapsed->now = D - 1;
            require(gate(r, p).action == Action::write, "Check at D-1 passes");
            r.stop();
        });
    }
    void OC30_next_chunk_at_cutoff() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            r.elapsed->now = D - 1;
            (void)gate(r, p);       // the paused chunk passed its check before D
            r.elapsed->now = D + 1; // the first cutoff check lands after D
            require(gate(r, p).action == Action::abort, "Next chunk at D+1: not written (abort)");
            r.stop();
        });
    }
    void OC31_admitted_output_discarded_at_cutoff() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            for (auto m : {"M1", "M2"})
                success(ref.push(reply(m)), "Push");
            r.turn(p); // M1 and M2 admitted before D
            r.elapsed->now = D;
            require(gate(r, p).action == Action::abort, "Wake at D: M1 and M2 not written (abort)");
            require(r.native.items == std::vector<Item>{push_item("M1"), push_item("M2")} &&
                        r.instance->inspect().associations == 0,
                    "Host charges ended at admission");
            r.stop();
        });
    }
    void OC32_started_close_handed_once() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4401, 1000, std::nullopt), "requested 4401, D");
            (void)r.step(p); // IO starts the Close before D
            r.elapsed->now = D;
            require(gate(r, p, {.close_requested = true}).action == Action::close_only,
                    "At D: the started Close only");
            r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            const auto later = gate(r, p, {.close_handed_off = true});
            require(later.action != Action::close_only && later.action != Action::write,
                    "Later wake and cause: no second Close, no write");
            r.stop();
        });
    }
    void OC33_partial_frame_aborts() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000, latch open");
            r.elapsed->now = D;
            require(gate(r, p, {.frame_partial = true}).action == Action::abort,
                    "Partial frame at D: abort (SO_LINGER {1,0}, #1023 N-a)");
            require_one_notice_after_removal(r, p);
            r.stop();
        });
    }
    // V040-OC34 (1020.24): "may still drain" only with an eligible Close or (ii).
    void OC34_accepted_bytes_at_cutoff_data() {
        QTest::addColumn<bool>("eligible");
        QTest::newRow("eligible") << true;     // control by ruling (documented limitation)
        QTest::newRow("no-eligible") << false; // §1.17 (i): abort
    }
    void OC34_accepted_bytes_at_cutoff() {
        QFETCH(bool, eligible);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(eligible ? std::optional(c4401) : std::nullopt, 1000, std::nullopt),
                    "D = t+1000");
            r.elapsed->now = D - 1;
            require(gate(r, p).action == Action::write, "Accepted at D-1: no recall");
            r.elapsed->now = D;
            const auto first = gate(r, p);
            if (eligible)
                require(first.action == Action::close_only && same(first.close, c4401),
                        "Eligible Close: hand the Close; earlier bytes may drain");
            else
                require(first.action == Action::abort, "No eligible Close: abort");
            r.stop();
        });
    }
    // OC39's kernel half (1020.15; host half is PR2a OC37:at_D).
    void OC39_only_the_close_at_cutoff() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4409, 1000, bytes("E")), "requested 4409, E held");
            r.elapsed->now = D;
            const auto first = gate(r, p);
            require(first.action == Action::close_only && same(first.close, c4409),
                    "At D: the 4409 Close is the only frame");
            // E's discard at D is PR2a's OC37:at_D (OC39's host half).
            const auto later = gate(r, p, {.close_handed_off = true});
            require(later.action != Action::close_only && later.action != Action::write,
                    "No second Close, no write");
            r.stop();
        });
    }
    void OC46c_io_without_time_force_closes() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            r.elapsed->available = false; // Qt cannot sample: requested 4401, no D
            (void)ref.fence(c4401, 1000, std::nullopt);
            const auto io =
                r.transport->on_io([&] { return r.transport->ingress->ordered_step(p, r.native); });
            r.elapsed->available = true;
            failure(io, host::Failure::elapsed_unavailable, "IO cannot sample: force-close");
            const auto s = r.step(p);
            require((s.kind == Kind::close || s.kind == Kind::closed) &&
                        s.cause == host::LatchCause::requested,
                    "The latch stays requested");
            r.stop();
        });
    }
    // Host side only (1020.11); the loopback row is #1023's. C040C-4: nothing asserted
    // between forceClose and removal.
    void OC53_partial_frame_beats_eligible_close() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4401, 1000, std::nullopt), "requested 4401, D");
            r.elapsed->now = D;
            require(gate(r, p, {.frame_partial = true}).action == Action::abort,
                    "Partial frame at D: one abort, not the Close");
            require_one_notice_after_removal(r, p);
            r.stop();
        });
    }
    void OC55_peer_close_latches_transport() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M1")), "M1 queued");
            r.script->on['1'] = [&r, &p](host::CommandHandle &h) { // entry: gated at stop
                r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
                success(h.finish(), "C1 ends");
            };
            r.submit_all(p, {"1"});
            r.resolved(2);
            const auto s = r.step(p);
            require(s.kind == Kind::close && s.cause == host::LatchCause::transport && !s.close,
                    "transport at receipt; no Close of ours");
            require(r.native.attempts.empty(), "M1 discarded silently, never tried");
            require_one_notice_after_removal(r, p); // removed hook: disconnected adds nothing
            r.stop();
        });
    }
    void OC59_cutoff_reaches_draining_peer() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M1")), "M1");
            (void)r.step(p); // M1 admitted; its write stalls
            success(ref.push(reply("M2")), "M2");
            r.native.refuse_next = 1;
            (void)r.turn(p); // missed latched
            const bool notice = QTest::qWaitFor([&] { return r.script->closed == 1; }, wait_ms);
            const unsigned woken = r.wakes;
            success(ref.fence(std::nullopt, 1000, std::nullopt), "fence after the notice");
            require(r.wakes > woken, "The cutoff wakes IO (§1.16)");
            r.elapsed->now = D;
            require(gate(r, p).action != Action::write, "M1 not written at D");
            require(notice, "Close notice ran before the fence");
            r.disconnect(p);
            require(QTest::qWaitFor([&] { return r.instance->inspect().diagnostic_reserves == 0; },
                                    wait_ms),
                    "Owner cleanup");
            failure(ref.fence(std::nullopt, 1000, std::nullopt), host::Failure::disconnected,
                    "After owner cleanup");
            r.stop();
        });
    }
    void OC60_peer_close_with_queued_command() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            r.script->on['1'] = [&r, &p](host::CommandHandle &h) { // entry: gated at stop
                r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
                success(h.finish(reply("1")), "C1 replies");
            };
            r.submit_all(p, {"1", "2"});
            r.resolved(2); // R and C1
            const auto s = r.step(p);
            require(s.kind == Kind::close && s.cause == host::LatchCause::transport,
                    "transport latched at receipt");
            require(
                QTest::qWaitFor([&] { return r.instance->inspect().associations == 0; }, wait_ms),
                "C2 and C1's reply released");
            require(r.script->entered.back() == "1" && r.native.attempts.empty(),
                    "C2 cancelled; C1's reply discarded");
            require(gate(r, p, {.close_requested = true}).action == Action::write,
                    "No D: the echo is written");
            require_one_notice_after_removal(r, p);
            r.stop();
        });
    }
    // P-OC61-section (1020.24): admission and write sections exclude each other.
    void OC61_admission_then_write_check() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            success(ref.push(reply("M1")), "M1");
            require(r.step(p).kind == Kind::admitted &&
                        r.native.items == std::vector<Item>{push_item("M1")},
                    "Admission-only step copies M1");
            require(gate(r, p).action == Action::write, "Write after release, before D");
            r.elapsed->now = D;
            require(gate(r, p).action != Action::write, "The write's own section reads D");
            r.stop();
        });
    }
    // OC65 (one complete write, V040C-17), OC66 (zero bytes), OC67 (partial after the
    // cutoff point).
    void OC65_67_close_write_at_cutoff_data() {
        QTest::addColumn<int>("write");
        QTest::newRow("OC65_complete") << 0;
        QTest::newRow("OC66_zero") << 1;
        QTest::newRow("OC67_partial") << 2;
    }
    void OC65_67_close_write_at_cutoff() {
        QFETCH(int, write);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Unsent application output, latch open");
            success(ref.fence(c4401, 1000, std::nullopt), "requested 4401 before D");
            r.elapsed->now = D;
            (void)r.step(p); // IO's first turn after the latch, at D: the Close starts
            require(gate(r, p, {.close_requested = true}).action == Action::close_only,
                    "At D: the 4401 Close only");
            if (write == 1)
                require(gate(r, p, {.close_requested = true}).action == Action::close_only,
                        "Zero bytes: the same Close, no other frame");
            if (write == 2)
                require(gate(r, p, {.frame_partial = true}).action == Action::close_only,
                        "2 bytes after the cutoff point: continue, not abort");
            const auto later = gate(r, p, {.close_handed_off = true});
            require(later.action != Action::close_only && later.action != Action::write &&
                        r.native.attempts.empty(),
                    "No second Close; no application byte");
            r.stop();
        });
    }
    void OC73_partial_close_at_cutoff_aborts() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4401, 1000, std::nullopt), "requested 4401, D");
            (void)r.step(p); // the Close starts before D and is partly handed off
            r.elapsed->now = D;
            require(gate(r, p, {.frame_partial = true}).action == Action::abort,
                    "Partial Close at the cutoff point: abort, not continued");
            r.stop();
        });
    }
    // §1.17 (i) "no eligible Close": D alone (OC74), a requested Close the native Close
    // state forbids, and a transport failure with no echo requested (T040P3-3).
    void OC74_no_eligible_close_aborts_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("d_alone") << 0;
        QTest::newRow("not_permitted") << 1;
        QTest::newRow("transport") << 2;
    }
    void OC74_no_eligible_close_aborts() {
        QFETCH(int, variant);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(
                ref.fence(variant == 1 ? std::optional(c4401) : std::nullopt, 1000, std::nullopt),
                "D set");
            if (variant == 2) // transport carries no Close
                r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            r.elapsed->now = D;
            require(gate(r, p, {.close_permitted = variant != 1}).action == Action::abort,
                    "Nothing eligible at D: abort");
            require_one_notice_after_removal(r, p); // C040C-3: wire outcome only
            r.stop();
        });
    }
    void OC75_close_handed_off_before_cutoff_data() {
        QTest::addColumn<bool>("permitted"); // not permitted: (ii) is checked before eligibility
        QTest::newRow("permitted") << true;
        QTest::newRow("not_permitted") << false;
    }
    void OC75_close_handed_off_before_cutoff() {
        QFETCH(bool, permitted);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4401, 1000, std::nullopt), "requested 4401, D");
            (void)r.step(p); // the Close is fully handed off before D
            r.elapsed->now = D;
            require(gate(r, p, {.close_handed_off = true, .close_permitted = permitted}).action ==
                        Action::teardown,
                    "(ii) over (i): native teardown, no abort");
            r.elapsed->now = D + 100 * ms; // the peer's Close arrives
            r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            const auto later = gate(r, p, {.close_handed_off = true});
            require(later.action != Action::close_only && later.action != Action::write,
                    "No second Close, no application byte");
            r.stop();
        });
    }
    void OC76_partial_echo_at_cutoff_aborts() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            r.elapsed->now = D;
            require(gate(r, p, {.frame_partial = true}).action == Action::abort,
                    "Partial echo at D: abort");
            r.stop();
        });
    }
    // V040P3-1: §1.17 "Eligible Close" for each latched cause and the peer's echo, at D.
    // missed and stop carry their Close (IO's first turn is the check: body supplied);
    // the native echo is a requested Close not yet handed off.
    void ELIG_close_at_cutoff_by_cause_data() {
        QTest::addColumn<int>("cause");
        QTest::newRow("missed") << 0;
        QTest::newRow("stop") << 1;
        QTest::newRow("echo") << 2;
    }
    void ELIG_close_at_cutoff_by_cause() {
        QFETCH(int, cause);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            if (cause == 0) { // Qt latches missed (OC46b): D survives, IO has not stepped
                r.elapsed->available = false;
                (void)ref.fence(std::nullopt, 500, std::nullopt);
                r.elapsed->available = true;
            } else if (cause == 1) { // the stop fence latches stop
                r.transport->hold_network = true;
                r.instance->request_stop();
                require(
                    QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
                    "Stop fence");
            } else // a valid peer Close: transport, native echo pending
                r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            r.elapsed->now = D;
            const auto first = gate(r, p, {.close_requested = cause == 2});
            require(first.action == Action::close_only &&
                        (cause == 2 ||
                         (cause == 0 ? same(first.close, miss_close) : first.close.has_value())),
                    "At D the eligible Close is handed: missed 4500 / stop's / the echo");
            if (cause != 1)
                r.stop();
        });
    }
    // I1020-WAKE-4 (1020.23): a stamped wake has its own queue deadline.
    void WAKE4_wake_queue_deadline() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.arm_wake(1000), "W at t+1000");
            struct Gate { // owned: one accepted unit keeps C1 active until opened
                bool open = false;
                std::function<void()> next;
            };
            const auto g = std::make_shared<Gate>();
            g->next = [w = std::weak_ptr<Gate>(g), ws = std::weak_ptr<Script>(r.script)] {
                const auto s = ws.lock();
                if (!s)
                    return;
                admitted(s->active->forward([](auto c) { return read_installation(c); },
                                            [w, s](auto) {
                                                s->failures.call([&] {
                                                    const auto held = w.lock();
                                                    if (held && !held->open)
                                                        return held->next();
                                                    success(s->active->finish(), "C1 ends");
                                                });
                                            }));
            };
            r.script->on['1'] = [g, e = r.elapsed](host::CommandHandle &) {
                e->now = t + 1000 * ms; // the §1.20 tick stamps W behind C1
                g->next();
            };
            r.submit_all(p, {"1"});
            const bool stamped =
                QTest::qWaitFor([&] { return r.instance->inspect().associations >= 2; }, wait_ms);
            if (!stamped)
                g->open = true; // release the held unit before failing
            require(stamped, "W stamped behind active C1");
            const unsigned woken = r.wakes;
            const bool pending = owner_sampled(r, t + 5999 * ms) && r.wakes == woken &&
                                 r.script->woke == 0 && r.instance->inspect().associations >= 2;
            r.elapsed->now = t + 6000 * ms; // W's own queue deadline (stamp + 5000)
            g->open = true;
            require(pending, "Sampled at t+5999: W still pending behind C1");
            require(QTest::qWaitFor([&] { return r.wakes > woken; }, wait_ms),
                    "W cancelled before entry: the missed latch wakes IO");
            require_missed({r.step(p)}, "First turn: missed");
            require(r.script->woke == 0, "W never entered");
            r.stop();
        });
    }
    // I1020-WAKE-4 (1020.23): a wake command may forward units.
    void WAKE4_wake_forwards_unit() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const auto done = std::make_shared<std::atomic<bool>>(false); // owned
            r.script->on_wake = [done](host::CommandHandle &h, host::ConnectionRef &) {
                admitted(h.forward([](auto c) { return read_installation(c); },
                                   [done](auto result) {
                                       *done = result.transaction == TransactionOutcome::committed;
                                   }));
            };
            success(ref.arm_wake(1), "Wake at t+1");
            r.elapsed->now = t + 1 * ms;
            require(QTest::qWaitFor([&] { return r.script->woke == 1; }, wait_ms),
                    "Wake command runs");
            require(QTest::qWaitFor([&] { return done->load(); }, wait_ms),
                    "Its forwarded unit commits and completes");
            r.stop();
        });
    }
    // Implementation test-only commit (advisor 1020.25): rows for inherited items.
    // C040P3-1 (1023.2): at or after D, close_requested without close_permitted is abort
    // and no Close is handed (native-websocket-boundary-v1-corrections.md:227-230).
    // R1020T-1: cause (the latch carries 4401) and echo (latch open; the requested Close
    // is the native echo, corrections-2.md:110-112), so a gate checking close_permitted
    // only for cause-carried Closes fails the echo row.
    void C040P3_1_requested_not_permitted_aborts_data() {
        QTest::addColumn<bool>("echo");
        QTest::newRow("cause") << false;
        QTest::newRow("echo") << true;
    }
    void C040P3_1_requested_not_permitted_aborts() {
        QFETCH(bool, echo);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(echo ? std::nullopt : std::optional(c4401), 1000, std::nullopt),
                    echo ? "D, latch open" : "requested 4401, D");
            if (!echo)
                (void)r.step(p); // the Close is latched; none of it is handed off
            r.elapsed->now = D;
            const auto g = gate(r, p, {.close_requested = true, .close_permitted = false});
            require(g.action == Action::abort && !g.close,
                    "Requested, not permitted, at D: abort, no Close");
            r.stop();
        });
    }
    // C040P3-2 (1023.2): after close_only, a fully handed-off Close gives teardown
    // (native-websocket-boundary-v1-corrections.md:123-126, :231-234; corrections-2.md:124-125).
    void C040P3_2_close_after_close_only_tears_down() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Unsent application output, latch open");
            success(ref.fence(c4401, 1000, std::nullopt), "requested 4401 before D");
            r.elapsed->now = D;
            (void)r.step(p); // IO's first turn after the latch, at D: the Close starts
            require(gate(r, p, {.close_requested = true}).action == Action::close_only,
                    "At D: the 4401 Close only");
            require(gate(r, p, {.close_handed_off = true}).action == Action::teardown,
                    "Close fully handed off after close_only: teardown");
            r.stop();
        });
    }
    // I1020-GATE-STICKY (1023.2): after abort every later gate call returns abort, after
    // teardown teardown (native-websocket-boundary-v1-corrections.md:240-243, E9 l.286).
    // First decisions: D alone is abort (corrections-2.md:114-116); a Close handed off
    // before D is teardown (corrections-2.md:117-121, boundary corrections l.231-234).
    void GATE_STICKY_data() {
        QTest::addColumn<bool>("teardown");
        QTest::newRow("abort") << false;
        QTest::newRow("teardown") << true;
    }
    void GATE_STICKY() {
        QFETCH(bool, teardown);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(teardown ? std::optional(c4401) : std::nullopt, 1000, std::nullopt),
                    "D set");
            if (teardown)
                (void)r.step(p); // the Close is fully handed off before D
            r.elapsed->now = D;
            const auto first = teardown ? Action::teardown : Action::abort;
            require(gate(r, p, {.close_handed_off = teardown}).action == first,
                    "First decision at D");
            for (const host::NativeWriteState s :
                 {host::NativeWriteState{}, host::NativeWriteState{.close_requested = true},
                  host::NativeWriteState{.close_handed_off = true},
                  host::NativeWriteState{.frame_partial = true}})
                require(gate(r, p, s).action == first, "Sticky: every later call, same decision");
            r.stop();
        });
    }
    // Q5 (1020.25): after owner cleanup the gate returns neither write nor close_only
    // (native-websocket-boundary-v1-corrections.md:240-243); the exact value is a
    // limitation (1020.24 item 4). Cleanup as OC58/OC69: reserve back (corrections-2.md:87-90),
    // fence refuses disconnected (corrections-2.md:97-98). Preconditions are checked after
    // the gate so the row's own assertion is the first one reached.
    void GATE_AFTER_CLEANUP() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4401, 1000, std::nullopt), "requested 4401, D");
            r.disconnect(p);
            const bool cleaned = QTest::qWaitFor(
                [&] {
                    return r.script->closed == 1 && r.instance->inspect().diagnostic_reserves == 0;
                },
                wait_ms);
            const auto refused = ref.fence(c4401, 1, std::nullopt);
            r.elapsed->now = D;
            const auto g =
                r.transport->on_io([&] { return r.transport->ingress->write_gate(p, {}); });
            require(std::holds_alternative<host::Failure>(g) ||
                        (std::holds_alternative<host::WriteGate>(g) &&
                         std::get<host::WriteGate>(g).action != Action::write &&
                         std::get<host::WriteGate>(g).action != Action::close_only),
                    "After owner cleanup: neither write nor close_only");
            require(cleaned, "Close notice and owner cleanup");
            failure(refused, host::Failure::disconnected, "fence after owner cleanup");
            require(r.script->closed == 1, "Close notice once");
            r.stop();
        });
    }
    // Fix round 2, V1020I-2 (Codex verification of 6ec32a0b): once the gate returned abort
    // or teardown, a later check whose elapsed sample is unavailable or regresses still
    // returns that decision (native-websocket-boundary-v1-corrections.md:240-243, E9 l.286).
    void GATE_STICKY_ELAPSED_data() {
        QTest::addColumn<bool>("teardown");
        QTest::newRow("abort") << false;
        QTest::newRow("teardown") << true;
    }
    void GATE_STICKY_ELAPSED() {
        QFETCH(bool, teardown);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(teardown ? std::optional(c4401) : std::nullopt, 1000, std::nullopt),
                    "D set");
            if (teardown)
                (void)r.step(p); // the Close is fully handed off before D
            r.elapsed->now = D;
            const auto first = teardown ? Action::teardown : Action::abort;
            require(gate(r, p, {.close_handed_off = teardown}).action == first,
                    "First decision at D");
            const auto check = [&] {
                return r.transport->on_io([&] { return r.transport->ingress->write_gate(p, {}); });
            };
            r.elapsed->available = false; // IO's sample fails
            const auto unavailable = check();
            r.elapsed->available = true;
            r.elapsed->now = D - 1; // IO's sample regresses below its last one (D)
            const auto regressed = check();
            r.elapsed->now = D;
            const auto same = [&](const host::Result<host::WriteGate> &g) {
                return std::holds_alternative<host::WriteGate>(g) &&
                       std::get<host::WriteGate>(g).action == first;
            };
            require(same(unavailable) && same(regressed),
                    "Sticky despite an unavailable or regressing elapsed sample");
            r.stop();
        });
    }
};
QTEST_GUILESS_MAIN(Api040CutoffTests)
#include "cutoff_tests.moc"
