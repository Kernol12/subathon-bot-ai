// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 tests stage PR1 (#1020): ordering, push leases and budgets, rows OC01-OC15,
// OC54, OC64 and OC72 of PR #1037. "P" is an ordered peer, "U" an unordered one.
#include "fixture.hpp"

using namespace api040;
namespace {
void require_items(const ORig &r, std::vector<Item> expected, const char *where) {
    require(r.native.items == expected, where);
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
            r.submit_all(u, {"1", "2"});
            r.resolved(2);
            require(QTest::qWaitFor([&] { return r.transport->takes == 2; }, wait_ms),
                    "Both correlated replies by v1 handoff");
            std::vector<std::string> seen;
            for (int i = 0; i < 2; ++i)
                seen.push_back(text(r.transport->correlations[i]));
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
            r.submit_all(p, {"H", "S"});
            r.resolved(2);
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
            r.script->on['1'] = [&](host::CommandHandle &h) {
                r.elapsed->now = 5000000000; // C2 admitted at 0 reaches its deadline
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
            std::optional<host::Result<host::Admitted>> inside;
            r.script->on['1'] = [&](host::CommandHandle &h) {
                auto ref = h.connection();
                require(ref.has_value(), "Ordered command yields its ConnectionRef");
                admitted(h.forward(
                    [&, ref](auto c) mutable -> QVariant {
                        inside = ref->push(reply("X"));
                        return read_installation(c);
                    },
                    [&](auto) { success(r.script->active->finish(), "C1 ends"); }));
            };
            r.submit_all(p, {"1"});
            r.resolved(1);
            require(inside.has_value(), "Body ran");
            failure(*inside, host::Failure::invalid_completion, "Push from writer body");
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
    // Reduced literal limits (base §4) per budget, independent of the declared
    // overhead o >= 0 that §1.5 charges with each lease's bytes. Assumption: each
    // push before the refused one fits (bytes: none; capacity: 4 + o <= 7; slots:
    // 1 + o well under 1048576). Payloads have capacity == size (exact()).
    void OC13_push_budget_refusals_data() {
        QTest::addColumn<int>("budget");
        QTest::newRow("bytes") << 0;    // response_bytes 4: 5 bytes > 4
        QTest::newRow("capacity") << 1; // response_capacity 7: 2 x 4 bytes > 7
        QTest::newRow("slots") << 2;    // response_slots 2: a 3rd lease
    }
    void OC13_push_budget_refusals() {
        QFETCH(int, budget);
        scenario([&] {
            ORig r([&](host::Options &o) {
                if (budget == 0)
                    o.limits.response_bytes = 4;
                if (budget == 1)
                    o.limits.response_bytes = o.limits.response_capacity = 7;
                if (budget == 2)
                    o.limits.response_slots = 2;
            });
            r.start();
            auto p = r.peer();
            success(r.mark(p), "Mark P");
            auto ref = r.ref_of(p);
            const char *fits[] = {"", "1234", "1"};
            const char *refused[] = {"12345", "1234", "1"};
            for (int i = 0; i < budget; ++i)
                success(ref.push(exact(fits[budget])), "Earlier push fits (assumption)");
            const auto before = r.instance->inspect().response;
            failure(ref.push(exact(refused[budget])), host::Failure::resource_limit,
                    "Over budget: resource_limit");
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
            success(ref.push(reply("M2")), "Push M2 at t");
            r.elapsed->now = 1000000000 + at * 1000000;
            const auto steps = r.turn(p);
            if (admitted) {
                require_items(r, {push_item("M"), push_item("M2")}, "Admitted at t+4999 ms");
                require(steps.back().kind == Kind::idle, "P open");
            } else {
                require_missed(steps, "Equality expires: missed");
                require(r.native.items.empty(), "M2 discarded: nothing later admitted");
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
            require(r.native.items.empty(), "M2 and M3 discarded");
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
    void OC64_retiring_reserve_still_counted() {
        scenario([] {
            ORig r([](host::Options &o) { o.limits.peers = 2; });
            r.start();
            auto a = r.peer();
            auto b = r.peer();
            success(r.mark(a), "Mark A");
            success(r.mark(b), "Mark B");
            std::optional<host::PeerLease> c;
            const auto refused = r.transport->on_io([&] { // Qt idle: A's cleanup waits
                r.transport->ingress->disconnected(a);
                c.emplace(success(r.transport->ingress->connected(), "C takes A's base slot"));
                return r.transport->ingress->mark_ordered(*c, r.wake_binding());
            });
            failure(refused, host::Failure::resource_limit, "C mark: A reserve still counted");
            require(r.instance->inspect().diagnostic_reserves == 2, "A's reserve still counted");
            require(QTest::qWaitFor([&] { return r.instance->inspect().diagnostic_reserves == 1; },
                                    wait_ms),
                    "A's owner cleanup returns its reserve");
            r.disconnect(*c);
            auto d = r.peer();
            success(r.mark(d), "A new mark succeeds");
            r.stop();
        });
    }
    void OC72_pushes_occupy_shared_pool_data() {
        QTest::addColumn<bool>("ordered");
        QTest::newRow("ordered") << true;
        QTest::newRow("unordered_control") << false; // baseline-passing HL01 control
    }
    void OC72_pushes_occupy_shared_pool() {
        QFETCH(bool, ordered);
        scenario([&] {
            ORig r([](host::Options &o) {
                o.limits.associations = 2;
                o.limits.per_peer = 2;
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
            success(ref.push(reply("M1")), "M1");
            success(ref.push(reply("M2")), "M2");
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
};
QTEST_GUILESS_MAIN(Api040Tests)
#include "tests.moc"
