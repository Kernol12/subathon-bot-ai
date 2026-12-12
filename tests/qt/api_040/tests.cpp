// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 tests stage PR1 (#1020): ordering, push leases and budgets, rows OC01-OC15,
// OC54 and OC72 of PR #1037; OC64 moved to PR2 (advisor 1020.12). "P" is an
// ordered peer, "U" an unordered one.
#include "fixture.hpp"

using namespace api040;
// Test-only allocation observer (V040P1-7, advisor 1020.12), in this binary only.
// Thread-local; armed only around one refused push. Counts allocations of at least
// `threshold` bytes made on the armed thread.
namespace alloc_probe {
thread_local bool armed = false;
thread_local std::size_t threshold = 0, hits = 0;
} // namespace alloc_probe
void *operator new(std::size_t n) {
    if (alloc_probe::armed && n >= alloc_probe::threshold)
        ++alloc_probe::hits;
    if (void *p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
namespace {
// Allocations of at least n bytes on this thread while f runs. A deliberate n-byte
// allocation in the same window is the positive control and must be counted.
template <class F> std::size_t large_allocations(std::size_t n, F f) {
    alloc_probe::threshold = n;
    alloc_probe::hits = 0;
    alloc_probe::armed = true;
    ::operator delete(::operator new(n));
    const auto control = alloc_probe::hits;
    f();
    const auto hits = alloc_probe::hits - control;
    alloc_probe::armed = false;
    require(control == 1, "Allocation observer counts the positive control");
    return hits;
}
void require_items(const ORig &r, std::vector<Item> expected, const char *where) {
    require(r.native.items == expected, where);
}
// 600.8/600.9 (advisor 1020.25 Q1): one auth admission through the testing seam, Qt owner.
hooks::AuthLatch auth(ORig &r, const host::PeerLease &p) {
    return hooks::HostAccess::admit_auth_submission(*r.instance, p);
}
// Charges a refused auth latch must leave unchanged ("nothing reserved", RC15).
auto charges(ORig &r) {
    const auto s = r.instance->inspect();
    return std::tuple{s.associations,    s.association_charge, s.input.capacity,
                      s.input.copies,    s.input.metadata,     s.response.capacity,
                      s.response.copies, s.response.metadata};
}
} // namespace
class Api040Tests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // Baseline-passing control: v1 delivery on an unordered peer is unchanged.
    void OC01_unordered_unchanged() {
        scenario([] {
            ORig r;
            r.start();
            auto u = r.peer();
            r.transport->retain_replies = true;
            r.submit_all(u, {"1", "2"});
            r.resolved(2);
            require(QTest::qWaitFor([&] { return r.transport->handoffs == 2; }, wait_ms),
                    "Both correlated replies by v1 handoff");
            auto seen = r.transport->on_io([&] { // the second lease is taken first
                std::vector<std::string> out;
                for (int i : {1, 0}) {
                    out.push_back(
                        text(success(r.transport->replies[i]->take(), "Take").correlation));
                    r.transport->replies[i].reset();
                }
                return out;
            });
            std::sort(seen.begin(), seen.end());
            require(seen == std::vector<std::string>{"1", "2"}, "Each correlation once");
            r.disconnect(u);
            r.stop();
            require(r.script->closed == 0 && r.native.items.empty() && r.wakes == 0 &&
                        r.log->refusal_count() == 0,
                    "No close notice, FIFO, wake or new refusal");
        });
    }
    void OC02_repeat_mark_keeps_order() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "First mark");
            failure(r.mark(p), host::Failure::invalid_completion, "Repeat mark refused");
            r.submit_all(p, {"1"});
            r.resolved(1);
            const auto steps = r.turn(p);
            require_items(r, {reply_item("1")}, "P stays ordered and served");
            require(steps.back().kind == Kind::idle, "P not closed");
            r.stop();
        });
    }
    void OC03_mark_after_submission() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            r.submit_all(p, {"1"});
            failure(r.mark(p), host::Failure::invalid_completion, "Mark after submission");
            r.resolved(1);
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms) &&
                        r.native.items.empty(),
                    "Peer stays unordered: v1 handoff");
            r.stop();
        });
    }
    void OC04_mark_refusals_data() {
        QTest::addColumn<bool>("configured");
        QTest::newRow("thread_closed_stop") << true;
        QTest::newRow("no_ordered_close") << false;
    }
    void OC04_mark_refusals() {
        QFETCH(bool, configured);
        scenario([&] {
            ORig r({}, configured);
            r.start();
            auto p = r.peer();
            if (!configured) {
                failure(r.mark(p), host::Failure::unavailable, "No ordered Close: unavailable");
                return r.stop();
            }
            auto s = r.peer();
            auto m = r.peer();
            failure(r.transport->ingress->mark_ordered(p, r.wake_binding()),
                    host::Failure::wrong_thread, "Off owner: wrong_thread");
            auto c = r.peer();
            r.disconnect(c);
            failure(r.transport->ingress->mark_ordered(c, r.wake_binding()),
                    host::Failure::wrong_thread, "wrong_thread precedes disconnected");
            failure(r.mark(c), host::Failure::disconnected, "Closed peer: disconnected");
            success(r.mark(m), "Mark M before stop");
            r.submit_all(p, {"1"});
            r.resolved(1);
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms) &&
                        r.native.items.empty(),
                    "A refused mark leaves P unordered");
            r.transport->hold_network = true;
            r.instance->request_stop();
            require(QTest::qWaitFor([&] { return r.log->count(K::stop_consumed) == 1; }, wait_ms),
                    "Stop fence");
            failure(r.mark(s), host::Failure::stopping, "After the stop fence: stopping");
            failure(r.mark(c), host::Failure::disconnected, "disconnected precedes stopping");
            failure(r.mark(m), host::Failure::stopping, "stopping precedes invalid_completion");
        });
    }
    void OC05_hello_reply_precedes_subscribe() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            // Native admission by one IO turn at S's entry (owned: I1020-LIFE-15).
            const auto at_s = std::make_shared<std::vector<Item>>();
            r.script->on['S'] = [&r, &p, at_s](host::CommandHandle &h) {
                r.turn(p);
                *at_s = r.native.items;
                admitted(h.forward([](auto c) { return read_installation(c); },
                                   [ws = std::weak_ptr<Script>(r.script)](auto) {
                                       if (const auto s = ws.lock())
                                           success(s->active->finish(reply("S")), "S");
                                   }));
            };
            r.submit_all(p, {"H", "S"});
            r.resolved(2);
            require(*at_s == std::vector<Item>{reply_item("H")},
                    "H's reply in the FIFO at S's entry");
            r.turn(p);
            require_items(r, {reply_item("H"), reply_item("S")}, "H's reply on the wire first");
            const auto entered = r.log->matching(K::command_entered);
            require(r.script->entered == std::vector<std::string>{"H", "S"} &&
                        entered[1].ordinal > r.log->matching(K::writer_completed)[0].ordinal,
                    "S enters after H's unit drained");
            require(r.transport->handoffs == 0, "Ordered replies never use v1 handoff");
            r.stop();
        });
    }
    void OC06_no_cross_peer_order() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            auto u = r.peer();
            success(r.mark(p), "Mark P");
            for (auto &result : r.try_each({{&p, "1"}, {&u, "D"}, {&p, "2"}}))
                success(std::move(result), "Admit");
            r.resolved(3);
            r.turn(p);
            require_items(r, {reply_item("1"), reply_item("2")}, "P's replies in FIFO order");
            const auto &e = r.script->entered;
            const auto at = [&](std::string_view id) { return std::find(e.begin(), e.end(), id); };
            require(at("1") < at("2"), "C1 enters before C2");
            const auto in = r.log->matching(K::command_entered);
            const auto out = r.log->matching(K::command_ended);
            for (std::size_t i = 0; i + 1 < in.size(); ++i)
                require(out[i].ordinal < in[i + 1].ordinal, "One command active at a time");
            require(!r.script->has_ref[at("D") - e.begin()], "U's command yields no ConnectionRef");
            r.stop();
        });
    }
    void OC07_queue_deadline_latches_missed() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            r.script->on['1'] = [e = r.elapsed](host::CommandHandle &h) {
                e->now = 5000000000; // C2 admitted at 0 reaches its deadline
                success(h.finish(reply("1")), "C1 replies");
            };
            r.submit_all(p, {"1", "2"});
            r.resolved(2);
            require(r.script->entered == std::vector<std::string>{"1"}, "C2 cancelled, no entry");
            const auto steps = r.turn(p);
            require_missed(steps, "missed latches: ordered Close starts");
            require(r.native.items.empty(), "Nothing admitted after the latch");
            failure(r.submit(p, "3"), host::Failure::disconnected, "Later submission refused");
            r.stop();
        });
    }
    void OC08_per_peer_refusal_latches_missed() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            auto q = r.peer();
            success(r.mark(p), "Mark P");
            std::vector<ORig::Sub> subs;
            for (auto id : {"1", "2", "3", "4", "5", "6", "7", "8", "9", "A"})
                subs.emplace_back(&p, id);
            const auto results = r.try_each(std::move(subs));
            for (int i = 0; i < 8; ++i)
                success(results[i], "P holds 8");
            failure(results[8], host::Failure::resource_limit, "9th: per_peer");
            failure(results[9], host::Failure::disconnected, "10th after the latch: disconnected");
            success(r.submit(q, "Q"), "Other peer keeps global capacity");
            r.resolved(9);
            require(r.script->entered == std::vector<std::string>{"Q"}, "No command of P enters");
            require_missed(r.turn(p), "missed: ordered Close starts");
            r.stop();
        });
    }
    void OC09_fifo_order_of_push_and_reply() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            success(ref.push(reply("M1")), "Push M1");
            r.submit_all(p, {"3"});
            r.resolved(2);
            success(ref.push(reply("M2")), "Push M2");
            r.turn(p);
            require_items(r, {push_item("M1"), reply_item("3"), push_item("M2")},
                          "Native admission in FIFO order M1, C3 reply, M2");
            r.stop();
        });
    }
    void OC10_push_from_writer_body() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            // Owned: the body and completion may run in a teardown drain (I1020-LIFE-15).
            const auto inside = std::make_shared<std::optional<host::Result<host::Admitted>>>();
            r.script->on['1'] = [inside,
                                 ws = std::weak_ptr<Script>(r.script)](host::CommandHandle &h) {
                auto ref = h.connection();
                require(ref.has_value(), "Ordered command yields its ConnectionRef");
                admitted(h.forward(
                    [inside, ref](auto c) mutable -> QVariant {
                        *inside = ref->push(reply("X"));
                        return read_installation(c);
                    },
                    [ws](auto) {
                        if (const auto s = ws.lock())
                            success(s->active->finish(), "C1 ends");
                    }));
            };
            r.submit_all(p, {"1"});
            r.resolved(1);
            require(inside->has_value(), "Body ran");
            failure(**inside, host::Failure::invalid_completion, "Push from writer body");
            const auto steps = r.turn(p);
            require_missed(steps, "missed latches");
            require(r.native.items.empty(), "Nothing queued");
            r.stop();
        });
    }
    void OC11_push_off_owner() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            failure(r.transport->on_io([&] { return ref.push(reply("X")); }),
                    host::Failure::wrong_thread, "Push off owner");
            success(ref.push(reply("M")), "Owner push");
            const auto steps = r.turn(p);
            require_items(r, {push_item("M")}, "No latch from the foreign call");
            require(steps.back().kind == Kind::idle, "P open");
            success(ref.push(reply("N")), "Push N");
            r.native.refuse_next = 1;
            require_missed(r.turn(p), "Refused head latches P");
            failure(r.transport->on_io([&] { return ref.push(reply("X")); }),
                    host::Failure::wrong_thread, "wrong_thread precedes disconnected");
            failure(ref.push(reply("Y")), host::Failure::disconnected, "Latched: disconnected");
            r.stop();
        });
    }
    void OC12_push_shares_per_peer() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            r.submit_all(p, {"1", "2", "3", "4", "5", "6", "7"});
            success(ref.push(reply("X1")), "X1 takes P's 8th association");
            failure(ref.push(reply("X2")), host::Failure::resource_limit, "X2 over per_peer");
            require(r.instance->inspect().associations == 8, "X1 keeps its charge");
            r.resolved(8);
            require_missed(r.turn(p), "missed latches");
            require(r.native.items.empty(), "Nothing admitted after the latch");
            r.stop();
        });
    }
    // Reduced literal limits (base §4). Declared charge (boundary l.200-201, advisor
    // 1020.12): payload capacity C (exact(): C == size) against response_capacity, plus
    // one 128-byte metadata slot not charged to response_capacity. bytes:
    // response_bytes 4096, a 4097-byte push. capacity: response_capacity 8192, two
    // 4096-byte pushes fit, a third does not. slots: response_slots 2, a third lease.
    // Assumption: a conforming host makes no unrelated allocation of at least the
    // payload size on the refusing thread inside push.
    void OC13_push_budget_refusals_data() {
        QTest::addColumn<int>("budget");
        QTest::newRow("bytes") << 0;
        QTest::newRow("capacity") << 1;
        QTest::newRow("slots") << 2;
    }
    void OC13_push_budget_refusals() {
        QFETCH(int, budget);
        scenario([&] {
            ORig r([&](host::Options &o) {
                if (budget < 2)
                    o.limits.response_bytes = 4096;
                if (budget == 1)
                    o.limits.response_capacity = 8192;
                if (budget == 2)
                    o.limits.response_slots = 2;
            });
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            for (int i = 0; budget && i < 2; ++i) {
                const auto before = r.instance->inspect().response;
                success(ref.push(exact(std::string(4096, 'c'))), "Earlier push fits");
                const auto after = r.instance->inspect().response;
                require(after.capacity == before.capacity + 4096 &&
                            after.copies == before.copies + 1 &&
                            after.metadata == before.metadata + 128,
                        "Declared charge: C 4096, one slot, metadata 128");
            }
            auto payload = exact(std::string(budget == 0 ? 4097 : 4096, 'r'));
            const auto size = payload.bytes.size();
            const auto before = r.instance->inspect().response;
            std::optional<host::Result<host::Admitted>> refused;
            const auto copies =
                large_allocations(size, [&] { refused = ref.push(std::move(payload)); });
            failure(*refused, host::Failure::resource_limit, "Over budget: resource_limit");
            require(copies == 0, "No payload materialized before the refusal");
            const auto after = r.instance->inspect().response;
            require(after.capacity == before.capacity && after.copies == before.copies &&
                        after.metadata == before.metadata,
                    "Refused before any copy: response pool unchanged");
            require_missed(r.turn(p), "Budget refusal latches missed");
            require(r.native.items.empty(), "Nothing admitted after the latch");
            r.stop();
        });
    }
    void OC14_push_handoff_deadline_data() {
        QTest::addColumn<qulonglong>("at");
        QTest::addColumn<bool>("admitted");
        QTest::newRow("4999") << qulonglong(4999) << true;
        QTest::newRow("5000") << qulonglong(5000) << false;
    }
    void OC14_push_handoff_deadline() {
        QFETCH(qulonglong, at);
        QFETCH(bool, admitted);
        scenario([&] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            r.elapsed->now = 1000000000; // t = 1000 ms
            success(ref.push(reply("M")), "Push M at t");
            r.elapsed->now = 2000000000; // M2 at t+1000 ms stays eligible past M's deadline
            success(ref.push(reply("M2")), "Push M2 at t+1000 ms");
            r.elapsed->now = 1000000000 + at * 1000000;
            const auto steps = r.turn(p);
            if (admitted) {
                require_items(r, {push_item("M"), push_item("M2")}, "Admitted at t+4999 ms");
                require(steps.back().kind == Kind::idle, "P open");
            } else {
                require_missed(steps, "Equality expires: missed");
                require(r.native.items.empty(), "Eligible M2 discarded: nothing later admitted");
                require(r.step(p).kind == Kind::closed && r.native.items.empty(),
                        "A later step admits nothing");
                require_released(r, "Both charges released");
            }
            r.stop();
        });
    }
    void OC15_native_refusal_latches_missed() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            for (auto m : {"M1", "M2", "M3"})
                success(ref.push(reply(m)), "Push");
            r.native.refuse_next = 1;
            require_missed(r.turn(p), "Refused head: missed and the ordered Close");
            require(r.native.attempts == std::vector<std::string>{"M1"} && r.native.items.empty(),
                    "Only M1 attempted; M2 and M3 discarded");
            require(r.step(p).kind == Kind::closed && r.native.attempts.size() == 1,
                    "A later step attempts nothing");
            require_released(r, "Each charge released once");
            r.stop();
        });
    }
    void OC54_reserve_fault_refuses_mark() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(hooks::HostAccess::refuse_next_diagnostic_reserve(*r.instance), "Fault");
            failure(r.mark(p), host::Failure::resource_limit, "Reserve fault: mark refused");
            require(r.instance->inspect().diagnostic_reserves == 0, "Nothing reserved");
            r.submit_all(p, {"1"});
            r.resolved(1);
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms) &&
                        r.native.items.empty(),
                    "P stays unordered");
            r.stop();
        });
    }
    void OC72_pushes_occupy_shared_pool_data() {
        QTest::addColumn<bool>("ordered");
        QTest::addColumn<int>("pool"); // 0 associations, 1 response slots, 2 response capacity
        QTest::newRow("ordered") << true << 0;
        QTest::newRow("unordered_control") << false << 0; // baseline-passing HL01 control
        QTest::newRow("response") << true << 1;           // response_slots 2, other headroom
        QTest::newRow("capacity") << true << 2;           // response_capacity 4, other headroom
    }
    void OC72_pushes_occupy_shared_pool() {
        QFETCH(bool, ordered);
        QFETCH(int, pool);
        scenario([&] {
            ORig r([&](host::Options &o) {
                if (pool == 1)
                    o.limits.response_slots = 2;
                else if (pool == 2)
                    o.limits.response_bytes = o.limits.response_capacity = 4;
                else
                    o.limits.associations = o.limits.per_peer = 2;
                o.auth.requests = std::min(o.auth.requests, o.limits.associations); // R6, 600.18
            });
            r.start();
            auto u = r.peer();
            auto p = r.peer();
            if (!ordered) {
                auto v = r.peer();
                const auto out = r.try_each({{&u, "1"}, {&p, "2"}, {&v, "3"}});
                success(out[0], "U admitted");
                success(out[1], "Second admitted");
                failure(out[2], host::Failure::resource_limit, "Third refused (HL01)");
                r.resolved(2);
                r.stop();
                return;
            }
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            success(ref.push(exact("M1")), "M1");
            success(ref.push(exact("M2")), "M2");
            if (pool) {              // M1 and M2 (2 bytes each) fill the slots or the capacity
                const auto u_reply = // owned (I1020-LIFE-15)
                    std::make_shared<std::optional<host::Result<host::Admitted>>>();
                r.script->on['U'] = [u_reply](auto &h) { *u_reply = h.finish(reply("U")); };
                success(r.submit(u, "U"), "U admitted: association headroom");
                r.resolved(2);
                failure(**u_reply, host::Failure::resource_limit,
                        pool == 1 ? "Pushes occupy the shared response slots"
                                  : "Pushes occupy the shared response capacity");
                require(r.step(p).kind == Kind::admitted, "IO admits M1 only");
                require(QTest::qWaitFor(
                            [&] {
                                const auto s = r.instance->inspect();
                                return s.associations == 1 && s.response.copies == 1 &&
                                       s.response.capacity == 2 && s.response.metadata == 128;
                            },
                            wait_ms),
                        "M1's charge clears; pending M2 stays charged");
                require(r.step(p).kind == Kind::admitted, "IO admits M2");
                require_released(r, "Admission releases M2's charges");
                success(r.submit(u, "V"), "U's next request");
                r.resolved(3);
                require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms),
                        "U's reply fits after release");
                return r.stop();
            }
            failure(r.submit(u, "1"), host::Failure::resource_limit,
                    "Pushes occupy the shared pool");
            r.turn(p);
            require_items(r, {push_item("M1"), push_item("M2")}, "IO admits P's pushes");
            require_released(r, "Admission releases associations and the response pool");
            success(r.submit(u, "2"), "U admitted after release");
            r.resolved(2);
            r.stop();
        });
    }
    // Implementation test-only commit (advisor 1020.25 Q1), through the auth seam.
    // 600.8: an auth admission counts as a submission; mark then refuses
    // invalid_completion permanently and the peer stays unordered
    // (host-auth-continuations-v1-rebase-corrections.md:204-209; corrections-2.md:24, :29-30).
    void R600_8_auth_admission_then_mark() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            require(auth(r, p) == hooks::AuthLatch::admitted, "Auth admission on a live peer");
            failure(r.mark(p), host::Failure::invalid_completion, "Mark after auth admission");
            failure(r.mark(p), host::Failure::invalid_completion, "Mark refused permanently");
            r.submit_all(p, {"1"});
            r.resolved(1);
            require(QTest::qWaitFor([&] { return r.transport->takes == 1; }, wait_ms) &&
                        r.native.items.empty() && r.instance->inspect().diagnostic_reserves == 0,
                    "Peer stays unordered: v1 handoff, no reserve");
            r.stop();
        });
    }
    // 600.9: mark first; the auth latch refuses ordered_peer with nothing reserved and P
    // stays ordered (host-auth-continuations-v1-rebase-corrections.md:218-219, :282-284).
    void R600_9_mark_then_auth() {
        scenario([] {
            ORig r;
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            const auto before = charges(r);
            require(auth(r, p) == hooks::AuthLatch::ordered_peer,
                    "Auth on an ordered peer: ordered_peer");
            require(charges(r) == before, "Nothing reserved by the refused auth");
            (void)r.ref_of(p); // P stays ordered: its command yields a ConnectionRef
            r.stop();
        });
    }
    // 600.9 (1020.25 Q3): mark on IO and the auth latch on Qt race; exactly one order
    // holds (host-auth-continuations-v1-rebase-corrections.md:279-289). Mark lost:
    // invalid_completion and P unordered. Seam lost: ordered_peer and nothing reserved
    // (the mark's own diagnostic reserve is expected). Which order occurs is unasserted.
    void R600_9_concurrent() {
        scenario([] {
            using clock = std::chrono::steady_clock;
            ORig r;
            r.start();
            const auto row_bound = clock::now() + std::chrono::seconds(120);
            for (int i = 0; i < 200; ++i) {
                require(clock::now() < row_bound, "Row within 120 s");
                auto p = r.peer();
                const auto before = charges(r);
                std::atomic<bool> ready{false}, go{false};
                std::optional<host::Result<host::Admitted>> marked;
                std::thread helper([&] { // blocks in on_io; the IO task spins until go
                    marked = r.transport->on_io([&] {
                        ready = true;
                        const auto until = clock::now() + std::chrono::seconds(2);
                        while (!go.load() && clock::now() < until) {
                        }
                        return r.transport->ingress->mark_ordered(p, r.wake_binding());
                    });
                });
                const auto until = clock::now() + std::chrono::seconds(2);
                while (!ready.load() && clock::now() < until) {
                }
                go = true;
                const auto latched = auth(r, p);
                helper.join();
                const bool mark_won = std::holds_alternative<host::Admitted>(*marked);
                const bool auth_won = latched == hooks::AuthLatch::admitted;
                require(mark_won != auth_won, "Exactly one side wins");
                if (auth_won) {
                    failure(*marked, host::Failure::invalid_completion,
                            "Mark lost: invalid_completion");
                    require(auth(r, p) == hooks::AuthLatch::admitted,
                            "Mark lost: P unordered, a second auth latch admits");
                } else {
                    require(latched == hooks::AuthLatch::ordered_peer, "Seam lost: ordered_peer");
                    require(charges(r) == before, "Seam lost: nothing reserved");
                }
                r.disconnect(p);
                require(
                    QTest::qWaitFor([&] { return r.instance->inspect().diagnostic_reserves == 0; },
                                    wait_ms),
                    "Iteration cleanup returns the reserve");
            }
            r.stop();
        });
    }
};
QTEST_GUILESS_MAIN(Api040Tests)
#include "tests.moc"
