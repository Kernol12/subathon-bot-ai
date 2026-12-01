// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 tests stage PR2a (#1020, advisor 1020.14): fence and latch. Rows OC16-OC20,
// OC37, OC38, OC40-OC45, OC46a/b/d, OC57, OC64, OC68 and OC69 of PR #1037.
#include "fixture.hpp"

using namespace api040;
namespace {
constexpr std::uint64_t ms = 1000000, t = 1000 * ms; // elapsed instant t = 1000 ms
const host::CloseFrame c4401{4401, "auth"}, c4409{4409, "perm"};
// Steps until IO reports the latch (close or closed), at most eight sections. Reading
// of OrderedStep: `close` is set only on the step that starts the Close.
std::vector<host::OrderedStep> until_close(ORig &r, const host::PeerLease &p) {
    std::vector<host::OrderedStep> steps;
    do
        steps.push_back(r.step(p));
    while (steps.back().kind != Kind::close && steps.back().kind != Kind::closed &&
           steps.size() < 8);
    return steps;
}
bool same(const std::optional<host::CloseFrame> &a, const host::CloseFrame &b) {
    return a && a->code == b.code && a->reason == b.reason;
}
// IO starts the Close of a requested latch with its body.
void require_requested(const host::OrderedStep &s, const host::CloseFrame &c, const char *where) {
    require(s.kind == Kind::close && s.cause == host::LatchCause::requested && same(s.close, c),
            where);
}
// A Qt latch or cutoff wakes the peer's IO owner (§1.6 Wake), checked before IO steps.
void require_woken(ORig &r, unsigned before, const char *where) {
    require(r.wakes.load() > before, where);
}
// A latch-free IO step reports D as given (none: no cutoff).
void require_open(ORig &r, const host::PeerLease &p, std::optional<std::uint64_t> d,
                  const char *where) {
    const auto s = r.step(p);
    require(s.kind == Kind::idle && s.cutoff == d, where);
}
// Latches missed through a native refusal of a pushed head (§1.4). Each caller's
// own oracle checks the latch (cause missed), so setup asserts nothing here.
void latch_missed(ORig &r, const host::PeerLease &p, host::ConnectionRef &ref) {
    (void)ref.push(reply("M"));
    r.native.refuse_next = 1;
    (void)r.turn(p);
}
host::OwnedReply bytes_of(std::size_t n) { return reply(std::string(n, 'e')); }
std::span<const std::byte> view(const host::OwnedReply &d) { return d.bytes; }
// Qt-only elapsed failure: elapsed is unavailable around the Qt call only.
template <class F> auto qt_without_time(ORig &r, F f) {
    r.elapsed->available = false;
    auto result = f();
    r.elapsed->available = true;
    return result;
}
// Marked peer P with its ConnectionRef, at elapsed t.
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
} // namespace
class Api040FenceTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    void OC16_fence_against_inflight_head_data() {
        QTest::addColumn<bool>("io_first");
        QTest::newRow("io_first") << true;
        QTest::newRow("qt_first") << false;
    }
    void OC16_fence_against_inflight_head() {
        QFETCH(bool, io_first);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M2")), "Push M2");
            if (io_first)
                require(r.step(p).kind == Kind::admitted, "IO section first admits M2");
            else
                r.native.refuse_next = 1; // a native attempt after the latch would show
            const unsigned woken = r.wakes;
            success(ref.fence(c4401, std::nullopt, std::nullopt), "fence 4401");
            require_woken(r, woken, "fence wakes IO");
            const auto first = r.step(p); // IO's first turn after the wake
            require_requested(first, c4401, "First turn: requested Close 4401, never missed");
            require(!first.cutoff, "A fence without cutoff sets no D");
            require(io_first || r.native.attempts.empty(), "Head never tried after the latch");
            require(r.native.items ==
                        (io_first ? std::vector<Item>{push_item("M2")} : std::vector<Item>{}),
                    io_first ? "M2 admitted before the Close" : "M2 discarded silently");
            r.stop();
        });
    }
    void OC17_first_cause_wins() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4401, std::nullopt, std::nullopt), "fence 4401");
            r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            const auto first = r.step(p);
            require_requested(first, c4401, "First turn: requested stays first");
            require(!first.cutoff, "A fence without cutoff sets no D");
            const auto again = r.step(p);
            require(again.kind == Kind::closed && !again.close, "No second Close");
            r.stop();
        });
    }
    void OC18_transport_outranks_missed() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Push M");
            r.transport->on_io([&] { r.transport->ingress->transport_closed(p); });
            const auto s = until_close(r, p).back();
            require(s.kind == Kind::close && s.cause == host::LatchCause::transport && !s.close,
                    "transport wins; no Close after a transport failure");
            require(r.native.items.empty() && r.native.attempts.empty(),
                    "Head discarded, never tried after the latch");
            r.stop();
        });
    }
    void OC19_cutoff_only_moves_earlier() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const unsigned woken = r.wakes;
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            require_woken(r, woken, "A cutoff-only fence wakes IO");
            success(ref.fence(std::nullopt, 1500, std::nullopt), "D' = t+1500");
            require_open(r, p, t + 1000 * ms, "D stays t+1000 and latches nothing");
            success(ref.fence(std::nullopt, 500, std::nullopt), "D'' = t+500");
            require_open(r, p, t + 500 * ms, "D moves earlier to t+500");
            success(ref.push(reply("M")), "Push before D");
            require(r.step(p).kind == Kind::admitted, "Latch open: admitted");
            r.stop();
        });
    }
    void OC20_head_at_cutoff_data() {
        QTest::addColumn<int>("variant"); // 0: D-1 ns, 1: at D, 2: cause already latched
        QTest::newRow("before") << 0;
        QTest::newRow("at") << 1;
        QTest::newRow("latched") << 2;
    }
    void OC20_head_at_cutoff() {
        QFETCH(int, variant);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.push(reply("M")), "Push M");
            success(
                ref.fence(variant == 2 ? std::optional(c4401) : std::nullopt, 1000, std::nullopt),
                "fence with D = t+1000");
            r.elapsed->now = t + 1000 * ms - (variant == 0 ? 1 : 0);
            if (variant)
                r.native.refuse_next = 1; // a native attempt at D would show
            const auto steps = until_close(r, p);
            if (variant == 0) {
                require(r.native.items == std::vector<Item>{push_item("M")}, "Admitted at D-1");
            } else {
                require(r.native.items.empty() && r.native.attempts.empty(),
                        "Head discarded at D, never tried");
                if (variant == 1)
                    require_missed(steps, "At D with the latch open: missed");
                else
                    require_requested(steps.front(), c4401,
                                      "First turn at D: latched Close 4401 starts");
            }
            r.stop();
        });
    }
    // at_D is OC39's host half (1020.15): E never attempted at D and Close 4409 starts;
    // OC39's kernel-handoff half stays in PR3.
    void OC37_diagnostic_ahead_of_close_data() {
        QTest::addColumn<bool>("at_d");
        QTest::newRow("before_D") << false;
        QTest::newRow("at_D") << true;
    }
    void OC37_diagnostic_ahead_of_close() {
        QFETCH(bool, at_d);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4409, 1000, bytes("E")), "fence 4409 with E");
            if (at_d) {
                r.elapsed->now = t + 1000 * ms;
                require_requested(r.step(p), c4409, "First turn at D: Close 4409");
                require(r.native.attempts.empty(), "E never attempted at D");
                return r.stop();
            }
            const auto diagnostic = r.step(p); // IO's first turn after the latch
            require(diagnostic.kind == Kind::admitted &&
                        r.native.items ==
                            std::vector<Item>{{host::OutputKind::diagnostic, "", "E"}},
                    "First turn: E admitted ahead of the Close");
            require_requested(r.step(p), c4409, "Then Close 4409");
            r.stop();
        });
    }
    void OC38_refused_diagnostic_dropped() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(c4409, 1000, bytes("E")), "fence 4409 with E");
            r.native.refuse_next = 1;
            const auto steps = until_close(r, p);
            require(r.native.attempts == std::vector<std::string>{"E"} && r.native.items.empty(),
                    "E tried once and dropped");
            require_requested(steps.back(), c4409, "No missed; Close 4409 still sent");
            r.stop();
        });
    }
    void OC40_fence_off_owner() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            failure(r.transport->on_io([&] { return ref.fence(c4401, 1000, std::nullopt); }),
                    host::Failure::wrong_thread, "fence off owner");
            require_open(r, p, std::nullopt, "Latch and D unchanged");
            r.stop();
        });
    }
    void OC41_fence_invalid_options() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            failure(ref.fence(host::CloseFrame{2999, "x"}, 1000, std::nullopt),
                    host::Failure::invalid_options, "Code outside the accepted set");
            failure(ref.fence(host::CloseFrame{4000, std::string(124, 'r')}, 1000, std::nullopt),
                    host::Failure::invalid_options, "124-byte reason");
            failure(ref.fence(std::nullopt, 1000, bytes("E")), host::Failure::invalid_options,
                    "Diagnostic without Close");
            failure(ref.fence(std::nullopt, std::nullopt, std::nullopt),
                    host::Failure::invalid_options, "Nothing given");
            failure(
                qt_without_time(
                    r, [&] { return ref.fence(host::CloseFrame{1010, "x"}, 1000, std::nullopt); }),
                host::Failure::invalid_options, "invalid_options precedes elapsed_unavailable");
            require_open(r, p, std::nullopt, "Latch and D unchanged");
            r.stop();
        });
    }
    void OC42_latch_and_cutoff_in_one_section() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const unsigned woken = r.wakes;
            success(ref.fence(c4401, 1000, std::nullopt), "fence 4401, cutoff 1000");
            require_woken(r, woken, "fence wakes IO");
            const auto s = r.step(p);
            require_requested(s, c4401, "First turn: requested latched");
            require(s.cutoff == t + 1000 * ms, "D seen with the latch");
            r.stop();
        });
    }
    void OC43_fence_on_missed_latch() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            latch_missed(r, p, ref);
            const unsigned woken = r.wakes;
            success(ref.fence(c4401, 1000, bytes("E")), "Admitted on a latched peer");
            require_woken(r, woken, "A cutoff on a latched peer wakes IO");
            const auto s = r.step(p);
            require(s.kind == Kind::closed && s.cause == host::LatchCause::missed &&
                        s.cutoff == t + 1000 * ms,
                    "missed stays; D = t+1000");
            require(r.native.attempts == std::vector<std::string>{"M"}, "E ignored, never tried");
            r.stop();
        });
    }
    void OC44_later_fence_keeps_earlier_cutoff() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            r.elapsed->now = t + 200 * ms;
            success(ref.fence(std::nullopt, 5000, std::nullopt), "cutoff 5000 at t+200");
            require_open(r, p, t + 1000 * ms, "D stays t+1000");
            success(ref.fence(std::nullopt, 600, std::nullopt), "cutoff 600 at t+200");
            require_open(r, p, t + 800 * ms, "D moves earlier to t+800");
            r.stop();
        });
    }
    void OC45_diagnostic_reserve_size() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            const auto big = bytes_of(2049), fits = bytes_of(2048);
            failure(ref.fence(c4409, 1000, view(big)), host::Failure::resource_limit,
                    "2049-byte diagnostic");
            failure(ref.fence(std::nullopt, 1000, view(big)), host::Failure::invalid_options,
                    "invalid_options precedes resource_limit");
            failure(qt_without_time(r, [&] { return ref.fence(c4409, 1000, view(big)); }),
                    host::Failure::resource_limit, "resource_limit precedes elapsed_unavailable");
            require_open(r, p, std::nullopt, "Nothing changed");
            success(ref.fence(c4409, 1000, view(fits)), "2048-byte diagnostic");
            const auto steps = until_close(r, p);
            require(r.native.items.size() == 1 &&
                        r.native.items[0].kind == host::OutputKind::diagnostic &&
                        r.native.items[0].bytes.size() == 2048,
                    "The diagnostic took the reserve slot");
            require_requested(steps.back(), c4409, "Close 4409");
            r.stop();
        });
    }
    void OC46a_fence_close_without_time() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 3000, std::nullopt), "Existing D = t+3000");
            const unsigned woken = r.wakes;
            failure(qt_without_time(r, [&] { return ref.fence(c4401, 1000, bytes("E")); }),
                    host::Failure::elapsed_unavailable, "Qt cannot sample");
            require_woken(r, woken, "The requested latch wakes IO");
            const auto s = r.step(p);
            require_requested(s, c4401, "First turn: requested 4401, not missed; Close starts");
            require(s.cutoff == t + 3000 * ms, "Existing D survives");
            require(r.native.attempts.empty(), "No diagnostic kept: E never attempted");
            r.stop();
        });
    }
    void OC46b_fence_cutoff_without_time() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            success(ref.fence(std::nullopt, 2000, std::nullopt), "Existing D = t+2000");
            const unsigned woken = r.wakes;
            failure(qt_without_time(r, [&] { return ref.fence(std::nullopt, 1000, std::nullopt); }),
                    host::Failure::elapsed_unavailable, "Qt cannot sample");
            require_woken(r, woken, "The missed latch wakes IO");
            const auto first = r.step(p); // IO's first turn after the wake
            require_missed({first}, "First turn: missed and the ordered Close 4500");
            require(first.cutoff == t + 2000 * ms, "Existing D survives");
            r.stop();
        });
    }
    void OC46d_fence_on_latched_without_time() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            latch_missed(r, p, ref);
            success(ref.fence(std::nullopt, 1000, std::nullopt), "D = t+1000");
            failure(qt_without_time(r, [&] { return ref.fence(c4401, 500, std::nullopt); }),
                    host::Failure::elapsed_unavailable, "Qt cannot sample");
            const auto s = r.step(p);
            require(s.kind == Kind::closed && s.cause == host::LatchCause::missed &&
                        s.cutoff == t + 1000 * ms,
                    "missed stays; D = t+1000 survives");
            r.stop();
        });
    }
    void OC57_latched_before_close_notice() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            latch_missed(r, p, ref); // Qt has not run since: the notice is pending
            require(r.script->closed == 0, "Before the close notice");
            failure(ref.push(reply("N")), host::Failure::disconnected, "push on a latched peer");
            failure(ref.arm_wake(1000), host::Failure::disconnected, "arm_wake on a latched peer");
            const unsigned woken = r.wakes;
            success(ref.fence(std::nullopt, 1000, std::nullopt), "fence still sets D");
            require_woken(r, woken, "A cutoff on a latched peer wakes IO");
            const auto s = r.step(p);
            require(s.kind == Kind::closed && s.cause == host::LatchCause::missed &&
                        s.cutoff == t + 1000 * ms,
                    "missed stays; D set");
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
    void OC68_invalid_close_values_data() {
        QTest::addColumn<bool>("latched");
        QTest::newRow("open") << false;
        QTest::newRow("latched") << true;
    }
    void OC68_invalid_close_values() {
        QFETCH(bool, latched);
        scenario([&] {
            ORig r;
            auto [p, ref] = ordered(r);
            if (latched)
                latch_missed(r, p, ref);
            const host::CloseFrame invalid[] = {{1010, "x"},
                                                {4000, "\xff"},
                                                {1005, "x"},
                                                {1004, "x"},
                                                {1006, "x"},
                                                {1015, "x"},
                                                {5000, "x"},
                                                {4000, "\xe2\x82"},
                                                {999, "x"},
                                                {0, "x"},
                                                {4000, "\xed\xa0\x80"},
                                                {4000, "\xc0\xaf"}};
            for (const auto &c : invalid)
                failure(ref.fence(c, 1000, std::nullopt), host::Failure::invalid_options,
                        "Invalid Close: 0, 999, 1004-1006, 1010, 1015, 5000 or bad UTF-8");
            const host::CloseFrame valid[] = {
                {std::nullopt, ""}, {1000, "x"}, {1003, "x"}, {1007, "x"},
                {1014, "x"},        {3000, "x"}, {4999, "x"}, {4000, std::string(123, 'r')}};
            for (const auto &c : valid) // ignored on a latched peer, still validated
                if (latched)
                    success(ref.fence(c, std::nullopt, std::nullopt), "Accepted Close");
            const auto s = r.step(p);
            require(s.kind == (latched ? Kind::closed : Kind::idle) && !s.cutoff &&
                        (!latched || s.cause == host::LatchCause::missed),
                    "Latch and D unchanged");
            if (!latched) { // 41 x U+20AC: a complete 123-byte UTF-8 reason
                std::string euro;
                for (int i = 0; i < 41; ++i)
                    euro += "\xe2\x82\xac";
                const host::CloseFrame multibyte{4000, euro};
                success(ref.fence(multibyte, std::nullopt, std::nullopt), "123-byte UTF-8 reason");
                require_requested(r.step(p), multibyte, "Exact code and multibyte reason");
            }
            r.stop();
        });
    }
    void OC69_refusal_order_after_cleanup() {
        scenario([] {
            ORig r;
            auto [p, ref] = ordered(r);
            r.disconnect(p);
            require(QTest::qWaitFor([&] { return r.instance->inspect().diagnostic_reserves == 0; },
                                    wait_ms),
                    "P's owner cleanup");
            const host::CloseFrame invalid{1010, "x"};
            failure(ref.fence(invalid, 1000, std::nullopt), host::Failure::disconnected,
                    "After cleanup: disconnected before invalid_options");
            failure(r.transport->on_io([&] { return ref.fence(invalid, 1000, std::nullopt); }),
                    host::Failure::wrong_thread, "Off owner: wrong_thread first");
            r.stop();
        });
    }
};
QTEST_GUILESS_MAIN(Api040FenceTests)
#include "fence_tests.moc"
