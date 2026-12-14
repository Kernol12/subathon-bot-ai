// SPDX-License-Identifier: GPL-3.0-or-later
// #1129 (API-013-PWD) route 1-A, Qt lane (Q), stage T2a: the Q rows A4, A5, B3, B4, C1-C3,
// C6, C7, D1-D5, E1-E19 (E1b, E4b, E7b, E8b), E21-E23, F1-F10 and G1-G3 of the #1129 case
// table. Q is admitted on the real path: the AUTH hook, the host's reservation port and the
// test grammar TG on the peer's IO owner (fixture io_step), then try_begin_auth on Qt
// (rebase part 2 §R4, part 3 §R5). Expected values come from the contract and the case
// table, never from the host. R2, clean and port-refused are the case table's legend.
#include "fixture.hpp"

#include <thread>

using namespace api013;
namespace {
using clock_type = std::chrono::steady_clock;
const host::OrderedWake no_wake{nullptr, [](void *) noexcept {}};
void read_body(AuthRig &r) {
    r.consumer->body = [](auth::AuthExecution &e, auth::StageView) {
        (void)ok(bound_read(e), "Bound read");
        return std::optional{reply("env")};
    };
}
bool q_live(const auth::AuthRequestHandle &q) {
    return q.status().state == auth::RequestState::live && !q.status().cause;
}
std::string bytes_of(std::span<const std::byte> s) {
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
// A rig on the real path with the job-release observer attached.
void real_start(AuthRig &r) {
    r.real = true;
    r.start_auth();
    r.watch_releases();
}
// The job's password bytes through one borrow, which is returned at once.
std::string job_bytes(auth::AuthRequestHandle &q) {
    auto j = ok(q.job(), "Borrow the job");
    return bytes_of(j.password());
}
host::Result<host::Admitted> mark(AuthRig &r, const host::PeerLease &p) {
    return r.transport->on_io([&] { return r.transport->ingress->mark_ordered(p, no_wake); });
}
// Publishes differing facts while every pin stays held until the retained-snapshot budget no
// longer fits, which latches the policy (session_policy.cpp fits_new_snapshot,
// latch_failure). Returns the last published pin, the binding's current pin: a latch does
// not change what the binding published.
sp::Pin latch(AuthRig &r, std::vector<sp::Pin> &held) {
    held.push_back(r.policy->acquire());
    for (std::uint64_t k = 2; k < 32; ++k) {
        sp::Facts f = session_policy_candidate::Facts{};
        f.limits.result_bytes = k;
        const auto attempt = r.policy->suspend();
        require(attempt.has_value(), "Suspend for a publish");
        const auto candidate = r.policy->validate(*attempt, f);
        require(candidate.has_value(), "Validate differing facts");
        auto pin = r.policy->publish(
            *attempt, {*candidate, 22 + k, f.profile, f.listener, f.configuration, f.address});
        if (!pin)
            return held.back();
        held.push_back(std::move(pin));
    }
    throw AssertionFailure("The retained budget never latched");
}

// E3, F3 (P3): no live peer for the lease. The engine's other P3 input, a lease of another
// engine, cannot be built here: the native profile installs once per process, so a second
// host cannot start. The peer disconnects and its IO-side handling completes before the Qt
// step, so the lease names no live peer.
void gone(AuthRig &r, const host::PeerLease &p) {
    r.disconnect(p);
    r.transport->on_io([] {});
}
// The event a row puts between the IO step and the Qt step (or before the IO step).
enum class Event {
    empty_token,
    peer_gone,
    ordered,
    closed,
    stop,
    superseded,
    foreign_pin,
    no_dispatcher,
    no_budget,
    edge_unknown,
    elapsed_off,
    expired,
    overflow,
    association_full
};
// A disconnect returns the peer's own control charge (A21's `base`, the inherited host
// overhead), which no auth step holds: after peer_gone or closed (and G2 `cancelled`, advisor
// 1129.20), `b`'s control charge is the host's charge measured before the peer existed. Every
// other leaf keeps its value in `b`.
void peer_left(AuthRig::Before &b, std::uint64_t without_peer) {
    b.h.control_charge = without_peer;
}
void peer_left(Event v, AuthRig::Before &b, std::uint64_t without_peer) {
    if (v == Event::peer_gone || v == Event::closed)
        peer_left(b, without_peer);
}
// E2-E14 (P2-P17 after a successful IO reservation): one shipped refusal, then R2.
void qt_step_refusal(Event v, AuthFailure expected) {
    scenario([v, expected] {
        AuthRig r([v](host::Options &o) {
            o.ordered_close = host::CloseFrame{4500, "miss"};
            if (v == Event::association_full)
                o.limits.per_peer = 1;
        });
        if (v == Event::no_dispatcher)
            r.registered.clear();
        if (v == Event::no_budget)
            r.budget = false;
        if (v == Event::edge_unknown)
            r.edge = std::nullopt;
        if (v == Event::expired)
            r.edge = 3000 * ms; // as A08 2000: the edge minus the admission equals the margin
        if (v == Event::overflow)
            r.edge = std::numeric_limits<std::uint64_t>::max(); // as C04 overflow
        real_start(r);
        if (v == Event::overflow)
            r.elapsed->now = std::numeric_limits<std::uint64_t>::max() - 5000 * ms;
        const auto without_peer = r.instance->inspect().control_charge;
        auto p = r.peer();
        std::optional<auth::AuthRequestHandle> first;
        if (v == Event::association_full)
            first.emplace(r.admit(p)); // the peer's one association; the permit is free
        std::unique_ptr<AuthRig> other;
        if (v == Event::foreign_pin)
            other = std::make_unique<AuthRig>(); // a separate policy owner, never started (B04)
        auto b = r.before();
        const auto pin = v == Event::foreign_pin ? other->policy->acquire() : r.policy->acquire();
        auto io = r.io_step(p, tg::tg_body("alice", "synthetic-pw"), pin, pin);
        require(io_reserved.back(), "The IO reservation succeeded first");
        if (v == Event::empty_token) {
            auto moved = std::move(io.token); // the handoff keeps an empty token
            (void)moved;
        }
        if (v == Event::peer_gone)
            gone(r, p);
        if (v == Event::ordered)
            success(mark(r, p), "Peer marked ordered");
        if (v == Event::closed)
            r.disconnect(p);
        if (v == Event::stop)
            r.instance->request_stop();
        if (v == Event::superseded)
            r.publish_g2();
        if (v == Event::elapsed_off)
            r.elapsed->available = false;
        peer_left(v, b, without_peer);
        refused(r.qt_step(io), expected, "The shipped refusal at its place");
        r.reservation_released(b, 12, "R2 after the Qt-step refusal");
    });
}
// E1, E1b (P1; §R5 Reading 2 scope): off the Qt owner: wrong_thread with the reservation left
// in the handle. E1: dropping the handoff then releases it (R2). E1b: the same handoff on the
// Qt owner then admits as E15, with one acquisition in total.
void wrong_thread(bool then_qt) {
    scenario([then_qt] {
        AuthRig r;
        real_start(r);
        auto p = r.peer();
        const auto b = r.before();
        auto io = std::optional<AuthRig::Io>(r.io_step(p));
        std::optional<auth::AuthResult<auth::AuthRequestHandle>> off;
        std::thread([&] { off.emplace(r.qt_step(*io)); }).join();
        refused(*off, AuthFailure::wrong_thread, "Off the Qt owner: wrong_thread");
        off.reset();
        const auto a = r.inspect_auth();
        require(a.permit_held && a.requests == b.a.requests + 1 &&
                    a.stage_records == b.a.stage_records + 1 && a.jobs == b.a.jobs + 1 &&
                    io->handoff.job.pending() && r.released_regions().size() == b.regions,
                "The reservation stays in the handle");
        if (!then_qt) {
            io.reset(); // the handoff drops
            r.reservation_released(b, 12, "R2 once the handoff drops");
            return;
        }
        io->token = r.transport->on_io(
            [&] { return success(r.transport->ingress->auth_peer(p), "IO token again"); });
        auto q = ok(r.qt_step(*io), "Then admitted on the Qt owner");
        const auto x = r.inspect_auth();
        require(x.requests == 1 && x.stage_records == 1 && x.jobs == 1 && x.permit_held &&
                    x.permit_acquisitions == b.a.permit_acquisitions + 1 &&
                    !io->handoff.job.pending(),
                "Admitted as E15 with one acquisition in total");
        require(job_bytes(q) == "synthetic-pw", "The decoded bytes");
    });
}
// F1-F8 (advisor 1129.3): a malformed body (pass 1 refuses: no job, P9) meets an earlier
// refusal; the earlier one wins and nothing is reserved (clean).
void pair_malformed(Event v, AuthFailure expected, bool off_owner = false) {
    scenario([v, expected, off_owner] {
        AuthRig r([](host::Options &o) { o.ordered_close = host::CloseFrame{4500, "miss"}; });
        if (v == Event::no_dispatcher)
            r.registered.clear();
        real_start(r);
        const auto without_peer = r.instance->inspect().control_charge;
        auto p = r.peer();
        if (v == Event::ordered)
            success(mark(r, p), "Peer marked ordered");
        auto b = r.before(); // after the mark: its diagnostic reserve is not the pair's
        const auto pin = r.policy->acquire();
        auto io = r.io_step(p, "TG?malformed", pin, pin);
        if (v == Event::empty_token) {
            auto moved = std::move(io.token);
            (void)moved;
        }
        if (v == Event::peer_gone)
            gone(r, p);
        if (v == Event::closed)
            r.disconnect(p);
        if (v == Event::stop)
            r.instance->request_stop();
        if (v == Event::superseded)
            r.publish_g2();
        peer_left(v, b, without_peer);
        if (off_owner) {
            std::optional<auth::AuthResult<auth::AuthRequestHandle>> off;
            std::thread([&] { off.emplace(r.qt_step(io)); }).join();
            refused(*off, AuthFailure::wrong_thread, "P1 wins");
        } else {
            refused(r.qt_step(io), expected, "The earlier refusal wins");
        }
        r.clean(b, "Clean");
    });
}
// F2, F7, F8 added input (V1129C2-3, 1129.13 (c)): the simulated P9, a registered test
// producer that returns no input and counts its calls; P2, P7 or P8 wins, clean, and the
// producer is never called (mutant "P9 checked first" calls it once).
void pair_simulated_p9(Event v) {
    scenario([v] {
        AuthRig r;
        r.producer = false;
        if (v == Event::no_dispatcher)
            r.registered.clear();
        r.start_auth();
        auto calls = std::make_shared<unsigned>(0);
        AuthAccess::register_simulated_producer(*r.auth_host, [calls](const auto &) {
            ++*calls;
            return std::optional<auth::testing::SimulatedInput>{};
        });
        auto p = r.peer();
        auto h = r.handoff();
        auto token = r.transport->on_io(
            [&] { return success(r.transport->ingress->auth_peer(p), "IO auth peer token"); });
        if (v == Event::empty_token) {
            auto moved = std::move(token);
            (void)moved;
        }
        if (v == Event::superseded)
            r.publish_g2();
        const auto before = r.instance->inspect();
        refused(r.auth_host->try_begin_auth(std::move(token), h, auth::AuthPurpose::sign_in),
                AuthFailure::unavailable, "The earlier refusal wins");
        r.nothing_reserved(before, "Clean");
        require(*calls == 0, "The simulated producer is never called");
    });
}
void pair_data() {
    QTest::addColumn<bool>("simulated");
    QTest::newRow("malformed") << false;
    QTest::newRow("simulated_p9") << true;
}
// G1, G2 (Q; §R4 step 5; C:482): a reservation after which no handoff leaves: the handle
// drops on the IO owner; the job is wiped and the reservation released; R2.
enum class Drop { unclean, cancelled, stopped };
void dropped_on_io(Drop d) {
    scenario([d] {
        AuthRig r;
        real_start(r);
        const auto without_peer = r.instance->inspect().control_charge;
        auto p = r.peer();
        auto b = r.before();
        const auto pin = r.policy->acquire();
        auto h = std::make_shared<si::Handoff>(r.transport->on_io([&] {
            auto x = r.handoff_for(pin);
            x.job = si::AuthHook{r.grammar, r.port}.run(
                pin, pin, tg::raw(tg::tg_body("alice", "synthetic-pw")));
            if (d == Drop::cancelled)
                r.transport->ingress->disconnected(p);
            return x;
        }));
        require(h->job.pending(), "A job was reserved");
        if (d == Drop::stopped)
            r.instance->request_stop();
        if (d == Drop::cancelled) // the peer left on IO (advisor 1129.20 (1))
            peer_left(b, without_peer);
        r.transport->on_io([&] { h.reset(); }); // no handoff leaves: dropped on IO
        r.reservation_released(b, 12, "R2 when no handoff leaves");
    });
}
} // namespace

class Api013RealTests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }

    // A4 (Q; §R4 step order, P9): GET on the AUTH route never runs the hook, so the handoff
    // carries no job: P9 unavailable, clean.
    void GetOnAuthRouteNoJob() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            auto token = r.transport->on_io(
                [&] { return success(r.transport->ingress->auth_peer(p), "IO token"); });
            refused(r.auth_host->try_begin_auth(std::move(token),
                                                r.handoff_for(r.policy->acquire()),
                                                auth::AuthPurpose::sign_in),
                    AuthFailure::unavailable, "No job: P9 unavailable");
            r.clean(b, "Nothing reserved without a hook run");
        });
    }
    // A5 (Q; §R4 steps 1-5): the hook reserves at IO and Qt admits (G5).
    void AuthPostReservesAndAdmits() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            auto io = r.io_step(p);
            require(io.handoff.job.pending() && r.grammar->measured.load() == 1 &&
                        r.grammar->decoded.load() == 1,
                    "The hook ran once and the handoff carries the reserved job");
            auto q = ok(r.qt_step(io), "Qt admits the reserved job");
            require(q_live(q) && r.inspect_auth().requests == 1, "Q admitted");
        });
    }
    // B3 (Q; §R4 Qt paragraph): suspended at IO (the binding has no current pin): no decode,
    // no job, no permit; the Qt step refuses at P7, clean.
    void SuspendedAtIoNoJob() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            const auto pin = r.policy->acquire();
            require(r.policy->suspend().has_value(), "Policy suspended");
            const auto b = r.before();
            auto io = r.io_step(p, tg::tg_body("alice", "synthetic-pw"), pin, nullptr);
            require(!io.handoff.job.pending() && r.grammar->measured.load() == b.measured,
                    "No decode and no job");
            refused(r.qt_step(io), AuthFailure::unavailable, "P7: suspended");
            r.clean(b, "Suspended at IO reserves nothing");
        });
    }
    // B4 (Q; §R4 Qt paragraph; C:290): the policy latched, the binding's pin unchanged: the
    // decode runs and the job is reserved at IO; the Qt step refuses at P7; R2 before any
    // stage.
    void LatchedDecodesThenQtWipes() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            std::vector<sp::Pin> held;
            const auto pin = latch(r, held);
            require(r.policy->acquire() == nullptr, "The policy latched");
            const auto b = r.before();
            auto io = r.io_step(p, tg::tg_body("alice", "synthetic-pw"), pin, pin);
            require(io.handoff.job.pending() && r.grammar->decoded.load() == b.decoded + 1,
                    "Decode ran and the job is reserved at IO");
            refused(r.qt_step(io), AuthFailure::unavailable, "P7: latched");
            r.reservation_released(b, 12, "R2 after the latched refusal");
            require(r.consumer->bodies == 0, "No stage");
        });
    }
    // C1 (C:486): the empty password is admitted with a one-byte allocation and length 0.
    void EmptyPasswordOneByteJob() {
        scenario([] {
            AuthRig r;
            r.password = "";
            real_start(r);
            auto p = r.peer();
            auto q = ok(r.begin(p), "Empty password admitted");
            const auto l = AuthAccess::requests(*r.auth_host);
            require(l.size() == 1 && l[0].job_allocated && l[0].job.empty(),
                    "Job allocated with length 0");
            require(job_bytes(q).empty(), "The borrow sees zero bytes");
            q.end_password_work();
            r.wait([&] { return r.released_regions().size() == 1; }, "The job is freed");
            const auto g = r.released_regions();
            require(g[0].size == 1 && g[0].zero, "One-byte allocation, wiped");
        });
    }
    // C2 (C:486; E30): passwords of 1 and 1024 bytes are admitted with exactly their bytes.
    void PasswordWithinLimitExact_data() {
        QTest::addColumn<int>("n");
        QTest::newRow("1") << 1;
        QTest::newRow("1024") << 1024;
    }
    void PasswordWithinLimitExact() {
        QFETCH(int, n);
        scenario([n] {
            AuthRig r;
            r.password = std::string(static_cast<std::size_t>(n), 'k');
            real_start(r);
            auto p = r.peer();
            auto q = ok(r.begin(p), "Within the limit admitted");
            require(job_bytes(q) == r.password, "Exact bytes and length");
        });
    }
    // C3 (Q; §R4 step 3; C:486; HC32; E30): 1025 bytes: the port refuses before any job; Qt
    // P11; port-refused and nothing_reserved; no job allocation: no region released.
    void PasswordOverLimitNoJob() {
        scenario([] {
            AuthRig r;
            r.password = std::string(1025, 'k');
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            auto io = r.io_step(p);
            refused(r.qt_step(io), AuthFailure::resource_limit, "P11: over the limit");
            r.port_refused(b, "Port-refused over the limit");
            r.nothing_reserved(b.h, "Nothing reserved over the limit");
            require(r.released_regions().empty(), "No job allocation existed");
        });
    }
    // C6 (C:486): NUL, non-ASCII and space bytes are preserved exactly.
    void PasswordBytesPreserved() {
        scenario([] {
            AuthRig r;
            r.password = std::string("\x00 \xc3\xa9 x", 6);
            real_start(r);
            auto p = r.peer();
            auto q = ok(r.begin(p), "Admitted");
            require(job_bytes(q) == std::string("\x00 \xc3\xa9 x", 6), "Exact bytes and length");
        });
    }
    // C7 (Q; §R4 step 4; C:483): pass 2 fails after the reservation: the job is wiped and the
    // reservation released before the IO step returns; the Qt step refuses at P9; R2.
    void Pass2FailureWipesJob() {
        scenario([] {
            AuthRig r;
            real_start(r);
            r.grammar->fail_decode = true;
            auto p = r.peer();
            const auto b = r.before();
            auto io = r.io_step(p);
            require(!io.handoff.job.pending(), "No job leaves the hook");
            r.reservation_released(b, 12, "R2 before the IO step returns");
            refused(r.qt_step(io), AuthFailure::unavailable, "P9 after a pass-2 failure");
            r.reservation_released(b, 12, "R2 after the Qt step");
        });
    }
    // D1 (§R4 step 3; C:285): the permit held by another Q: the port refuses busy; Qt P18;
    // port-refused, so the other Q's request and permit stay.
    void BusyPermitAtIo() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p1 = r.peer();
            auto p2 = r.peer();
            auto q1 = r.admit(p1, false);
            const auto b = r.before();
            auto io = r.io_step(p2);
            refused(r.qt_step(io), AuthFailure::busy, "P18 busy");
            r.port_refused(b, "Port-refused busy");
            require(q_live(q1), "The other Q is unchanged");
        });
    }
    // D2 (C:73): auth requests at the reduced limit: the port refuses; Qt P17.
    void RequestLimitAtIo() {
        scenario([] {
            AuthRig r([](host::Options &o) { o.auth.requests = 1; });
            real_start(r);
            auto p1 = r.peer();
            auto p2 = r.peer();
            auto q1 = r.admit(p1);
            const auto b = r.before();
            auto io = r.io_step(p2);
            refused(r.qt_step(io), AuthFailure::resource_limit, "P17 request limit");
            r.port_refused(b, "Port-refused at the request limit");
        });
    }
    // D3 (R:242): stage records full: the port refuses; Qt P19.
    void StageRecordsFullAtIo() {
        scenario([] {
            AuthRig r([](host::Options &o) { o.auth.stage_records = 1; });
            real_start(r);
            auto p1 = r.peer();
            auto p2 = r.peer();
            auto q1 = r.admit(p1); // holds its unused first-stage record
            require(r.inspect_auth().stage_records == 1, "Records full");
            const auto b = r.before();
            auto io = r.io_step(p2);
            refused(r.qt_step(io), AuthFailure::resource_limit, "P19 records full");
            r.port_refused(b, "Port-refused with records full");
        });
    }
    // D4 (§R4 step 3): a stop requested before the port: the port refuses stopping; Qt P6.
    // The token is taken first: auth_peer refuses once the stop is pending.
    void StoppingAtIo() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            auto token = r.transport->on_io(
                [&] { return success(r.transport->ingress->auth_peer(p), "IO token"); });
            const auto pin = r.policy->acquire();
            r.instance->request_stop();
            const auto b = r.before();
            auto h = r.transport->on_io([&] {
                auto x = r.handoff_for(pin);
                x.job = si::AuthHook{r.grammar, r.port}.run(
                    pin, pin, tg::raw(tg::tg_body("alice", "synthetic-pw")));
                return x;
            });
            refused(r.auth_host->try_begin_auth(std::move(token), h, auth::AuthPurpose::sign_in),
                    AuthFailure::stopping, "P6 stopping");
            r.port_refused(b, "Port-refused while stopping");
        });
    }
    // D5 (P16): storage inactive is no port check: the reservation is made, Qt P16, R2.
    void StorageInactiveWipes() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p0 = r.peer();
            auto q0 = r.admit(p0);
            read_body(r);
            using subathon::server::testing::WorkControlFault;
            success(hooks::HostAccess::inject_next_control_ack_loss(
                        *r.instance, WorkControlFault::lose_next_commit_ack),
                    "Arm one lost commit acknowledgement");
            (void)ok(q0.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return !r.instance->inspect().storage_active; }, "Storage inactive");
            r.wait([&] { return r.inspect_auth().stage_records == 0; }, "Stage record released");
            auto p = r.peer();
            const auto b = r.before();
            auto io = r.io_step(p);
            require(io_reserved.back(), "The reservation is made at IO");
            refused(r.qt_step(io), AuthFailure::unavailable, "P16 storage inactive");
            r.reservation_released(b, 12, "R2 with storage inactive");
        });
    }
    void QtStepWrongThread() { wrong_thread(false); }           // E1
    void QtStepAfterWrongThreadAdmits() { wrong_thread(true); } // E1b
    void QtStepHostGone() { qt_step_refusal(Event::empty_token, AuthFailure::unavailable); }
    void QtStepUnknownPeer() { qt_step_refusal(Event::peer_gone, AuthFailure::disconnected); }
    void QtStepOrderedPeer() { qt_step_refusal(Event::ordered, AuthFailure::ordered_peer); }
    void QtStepClosedPeer() { qt_step_refusal(Event::closed, AuthFailure::disconnected); }
    void QtStepStopping() { qt_step_refusal(Event::stop, AuthFailure::stopping); }
    void QtStepSuperseded() { qt_step_refusal(Event::superseded, AuthFailure::unavailable); }
    void QtStepForeignOwnerPin() { qt_step_refusal(Event::foreign_pin, AuthFailure::unavailable); }
    void QtStepNoDispatcher() { qt_step_refusal(Event::no_dispatcher, AuthFailure::unavailable); }
    void QtStepNoBudget() { qt_step_refusal(Event::no_budget, AuthFailure::unavailable); }
    void QtStepEdgeUnknown() { qt_step_refusal(Event::edge_unknown, AuthFailure::unavailable); }
    void QtStepElapsedUnavailable() {
        qt_step_refusal(Event::elapsed_off, AuthFailure::elapsed_unavailable);
    }
    void QtStepExpired() { qt_step_refusal(Event::expired, AuthFailure::expired); }
    void QtStepDeadlineOverflow() {
        qt_step_refusal(Event::overflow, AuthFailure::elapsed_unavailable);
    }
    void QtStepAssociationFull() {
        qt_step_refusal(Event::association_full, AuthFailure::resource_limit);
    }
    // E4b (RC10; RC15; part 3 §R5 Shared state; 1129.5 (a)): a real IO reservation per
    // iteration, then try_begin_auth on Qt racing mark_ordered on IO; as A18, at most 200
    // iterations within 120 s, outcome counts logged, never asserted.
    void RealOrderedRace() {
        scenario([] {
            AuthRig r([](host::Options &o) { o.ordered_close = host::CloseFrame{4500, "miss"}; });
            real_start(r);
            const auto row_bound = clock_type::now() + std::chrono::seconds(120);
            int admission_first = 0, mark_first = 0;
            const auto base = r.instance->inspect();
            for (int i = 0; i < 200; ++i) {
                require(clock_type::now() < row_bound, "Row within 120 s");
                auto p = r.peer();
                const auto b = r.before();
                auto io = r.io_step(p);
                require(io_reserved.back(), "This iteration's IO reservation");
                std::atomic<bool> ready{false}, go{false};
                std::optional<host::Result<host::Admitted>> marked;
                std::thread helper([&] {
                    marked = r.transport->on_io([&] {
                        ready = true;
                        const auto until = clock_type::now() + std::chrono::seconds(2);
                        while (!go.load() && clock_type::now() < until) {
                        }
                        return r.transport->ingress->mark_ordered(p, no_wake);
                    });
                });
                const auto until = clock_type::now() + std::chrono::seconds(2);
                while (!ready.load() && clock_type::now() < until) {
                }
                go = true;
                auto begun = r.qt_step(io);
                helper.join();
                const bool mark_won = std::holds_alternative<host::Admitted>(*marked);
                const bool auth_won = std::holds_alternative<auth::AuthRequestHandle>(begun);
                require(mark_won != auth_won, "Exactly one side wins");
                const auto refused_mark = [](const host::Result<host::Admitted> &m) {
                    return std::holds_alternative<host::Failure>(m) &&
                           std::get<host::Failure>(m) == host::Failure::invalid_completion;
                };
                if (auth_won) {
                    require(refused_mark(*marked), "Mark lost: invalid_completion");
                    require(refused_mark(mark(r, p)), "Mark lost: refused again (RC10)");
                    require(r.instance->inspect().diagnostic_reserves == b.h.diagnostic_reserves,
                            "Mark lost: P stays unordered");
                    require(r.inspect_auth().requests == 1, "Admission won: requests 1");
                    std::get<auth::AuthRequestHandle>(begun).cancel();
                    ++admission_first;
                } else {
                    refused(begun, AuthFailure::ordered_peer, "Mark won: ordered_peer");
                    r.reservation_released(b, 12, "Mark won: R2 against this iteration");
                    ++mark_first;
                }
                r.disconnect(p);
                r.wait(
                    [&] {
                        const auto a = r.inspect_auth();
                        const auto hh = r.instance->inspect();
                        return a.requests == 0 && a.stage_records == 0 && a.jobs == 0 &&
                               a.stage_copy_bytes == 0 && !a.permit_held &&
                               a.permit_acquisitions == a.permit_releases &&
                               hh.diagnostic_reserves == 0 &&
                               hh.associations == base.associations &&
                               hh.response.capacity == base.response.capacity;
                    },
                    "Iteration cleanup");
            }
            qInfo("E4b outcomes: admission_first=%d mark_first=%d", admission_first, mark_first);
        });
    }
    // E8b (P8; C:183-191; HC44; V1129C-9): as shipped B14, a stage whose settle throws revokes
    // the registration, Q's password work drained; a new real request of a fresh peer under
    // the current pin, whose IO reservation succeeds, then refuses at P8; R2 against its own
    // IO step and its own release observation.
    void QtStepRevokedRegistration() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            auto q = r.admit(p); // ends the password work, no borrows: the permit is free
            read_body(r);
            r.consumer->throw_settle = true;
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage");
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Settle called once");
            r.wait([&] { return r.inspect_auth().stage_records == 0; }, "Record released");
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Q's password work drained");
            auto p2 = r.peer();
            const auto b = r.before();
            auto io = r.io_step(p2);
            require(io_reserved.back(), "The new request's IO reservation succeeded");
            refused(r.qt_step(io), AuthFailure::unavailable, "P8: revoked registration");
            r.reservation_released(b, 12, "R2 against its own IO step");
        });
    }
    // E15 (§R4; §R5): all checks pass: the job is adopted with the decoded bytes and the handle
    // is spent; one acquisition; the control charge is the IO step's 2 x cb.
    void QtStepAdopts() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            const std::uint64_t cb = 256;
            auto io = r.io_step(p);
            auto q = ok(r.qt_step(io), "Admitted");
            const auto a = r.inspect_auth();
            const auto h = r.instance->inspect();
            require(a.requests == 1 && a.stage_records == 1 && a.jobs == 1 && a.permit_held &&
                        h.associations == b.h.associations + 1,
                    "Requests, records, job, permit, one association");
            require(a.permit_acquisitions == b.a.permit_acquisitions + 1 &&
                        h.control_charge == b.h.control_charge + 2 * cb,
                    "One acquisition; control charge 2 x cb");
            require(!io.handoff.job.pending(), "The handle is spent");
            require(job_bytes(q) == "synthetic-pw", "The decoded bytes are Q's job");
        });
    }
    // E16 (§R4 step 5): a second try_begin_auth with a copy of the same handoff: P9; the
    // first Q is unchanged (no double adoption).
    void HandleSpentOnce() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            auto io = r.io_step(p);
            const auto copy = io.handoff;
            auto q = ok(r.qt_step(io), "Admitted");
            const auto spent = r.before();
            auto token = r.transport->on_io(
                [&] { return success(r.transport->ingress->auth_peer(p), "IO token"); });
            refused(r.auth_host->try_begin_auth(std::move(token), copy, auth::AuthPurpose::sign_in),
                    AuthFailure::unavailable, "P9 for a spent handle");
            require(r.same_leaves(spent) && q_live(q) && job_bytes(q) == "synthetic-pw",
                    "The first Q is unchanged");
        });
    }
    // E17 (§R5 Reading 2 counters; §R4 step 3): counted at each step.
    void AdmittedPathAcquiresOnce() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            const std::uint64_t cb = 256;
            auto io = r.io_step(p);
            const auto mid = r.inspect_auth();
            const auto mid_charge = r.instance->inspect().control_charge;
            require(mid.permit_acquisitions == b.a.permit_acquisitions + 1 && mid.permit_held &&
                        mid_charge == b.h.control_charge + 2 * cb,
                    "Acquired and charged at the IO step");
            auto q = ok(r.qt_step(io), "Admitted");
            require(r.inspect_auth().permit_acquisitions == b.a.permit_acquisitions + 1 &&
                        r.instance->inspect().control_charge == mid_charge,
                    "No second acquisition; adoption charges nothing");
        });
    }
    // E18 (C:78; real-path A21): the control charge through a request's life, charged at IO.
    void RealControlChargeAtIo() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            const std::uint64_t base = r.instance->inspect().control_charge, cb = 256;
            const auto charge = [&] { return r.instance->inspect().control_charge; };
            auto io = r.io_step(p);
            auto q = ok(r.qt_step(io), "Admitted");
            require(charge() == base + 2 * cb, "Admission (charged on the IO step)");
            q.end_password_work();
            read_body(r);
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage 1");
            require(charge() == base + 2 * cb, "Stage 1 uses the reserved first record");
            refused(q.try_stage(StageKind::accept_verified, payload("x")),
                    AuthFailure::resource_limit, "A second open stage refuses");
            require(charge() == base + 2 * cb, "+0");
            r.wait([&] { return r.inspect_auth().stage_records == 0; }, "Stage 1 released");
            require(charge() == base + cb, "Stage 1's record released");
            (void)ok(q.try_stage(StageKind::accept_verified, payload("b")), "Stage 2");
            require(charge() == base + 2 * cb, "Stage 2");
            r.wait([&] { return r.inspect_auth().stage_records == 0; }, "Stage 2 released");
            require(charge() == base + cb, "Its record released");
            q.cancel();
            r.wait([&] { return r.inspect_auth().requests == 0; }, "Q drains");
            require(charge() == base, "Q cancelled and drained");
            auto q2 = r.admit(p, false); // holds the permit
            require(charge() == base + 2 * cb, "A second real admission holds the permit");
            const auto b = r.before();
            auto io3 = r.io_step(p);
            refused(r.qt_step(io3), AuthFailure::busy, "A third request refused busy");
            r.port_refused(b, "At the port");
            require(charge() == base + 2 * cb, "+0");
            q2.cancel();
            r.wait([&] { return r.inspect_auth().requests == 0; }, "q2 drains unstaged");
            require(charge() == base, "The second Q cancelled and drained unstaged");
            const auto b4 = r.before();
            auto io4 = r.io_step(p);
            r.publish_g2();
            refused(r.qt_step(io4), AuthFailure::unavailable, "A Qt-step refusal after IO");
            r.reservation_released(b4, 12, "R2");
            require(charge() == base, "The refusal leaves base");
        });
    }
    // E19 (RC10; R600C-29; P9, P18; real-path A19): a refusal sets no submitted latch.
    void RealRefusalLeavesPeerMarkable_data() {
        QTest::addColumn<bool>("busy");
        QTest::newRow("busy") << true;
        QTest::newRow("malformed") << false;
    }
    void RealRefusalLeavesPeerMarkable() {
        QFETCH(bool, busy);
        scenario([busy] {
            AuthRig r([](host::Options &o) { o.ordered_close = host::CloseFrame{4500, "miss"}; });
            real_start(r);
            auto p1 = r.peer();
            auto p2 = r.peer();
            std::optional<auth::AuthRequestHandle> q1;
            if (busy)
                q1.emplace(r.admit(p1, false));
            const auto b = r.before();
            const auto pin = r.policy->acquire();
            auto io = busy ? r.io_step(p2) : r.io_step(p2, "TG?malformed", pin, pin);
            refused(r.qt_step(io), busy ? AuthFailure::busy : AuthFailure::unavailable,
                    "Real-path refusal");
            if (busy)
                r.port_refused(b, "Port-refused busy");
            else
                r.clean(b, "Malformed body: clean");
            success(mark(r, p2), "The refused peer can still be marked ordered");
        });
    }
    // E21 (C:79; HC20; §R4 step 3; P18; real-path A13): permit exclusion on the real path.
    void RealPermitTwoRequests_data() {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("live") << false;
        QTest::newRow("cancelled") << true;
    }
    void RealPermitTwoRequests() {
        QFETCH(bool, cancel);
        scenario([cancel] {
            AuthRig r;
            real_start(r);
            auto p1 = r.peer();
            auto p2 = r.peer();
            auto q1 = r.admit(p1, false);
            std::optional<auth::AuthJob> helper = ok(q1.job(), "Helper borrows the job");
            if (cancel)
                r.disconnect(p1);
            const auto b = r.before();
            auto io = r.io_step(p2);
            refused(r.qt_step(io), AuthFailure::busy, "Second request refuses busy");
            r.port_refused(b, "Port-refused against its own IO step");
            require(r.inspect_auth().permit_held && r.inspect_auth().requests == 1,
                    "No waiting job; the permit stays held");
            if (!cancel)
                q1.end_password_work();
            helper.reset();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Permit freed after drain");
            require(r.inspect_auth().permit_releases == 1, "Released exactly once");
            (void)r.admit(p2);
        });
    }
    // E22 (C:486; C:519-521; C:622-624; E30): real job bytes, then the wipe at the free.
    void E30RealJobBytesThenWipe_data() {
        QTest::addColumn<QByteArray>("password");
        QTest::newRow("nul") << QByteArray("a\0b", 3);
        QTest::newRow("empty") << QByteArray();
    }
    void E30RealJobBytesThenWipe() {
        QFETCH(QByteArray, password);
        scenario([password] {
            AuthRig r;
            r.password = password.toStdString();
            real_start(r);
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> j = ok(q.job(), "Borrow");
            require(bytes_of(j->password()) == r.password, "Exactly the decoded bytes");
            q.end_password_work();
            require(r.released_regions().empty(), "No free while the borrow lives");
            j.reset();
            r.wait([&] { return r.released_regions().size() == 1; }, "Freed after the borrow");
            const auto g = r.released_regions();
            require(g[0].size == std::max<std::size_t>(r.password.size(), 1) && g[0].zero,
                    "The whole allocation is zero");
            QTest::qWait(50);
            require(r.released_regions().size() == 1, "Freed once");
        });
    }
    // E23 (C:486; C:610-611; E28): a cancelled Q's real job: no next stage or helper call;
    // no free while the borrow lives, the permit held; after the drain freed once, all zero.
    void E28RealCancelledJob() {
        scenario([] {
            AuthRig r;
            r.password = std::string("a\0b", 3);
            real_start(r);
            auto p = r.peer();
            auto q = r.admit(p, false);
            std::optional<auth::AuthJob> j = ok(q.job(), "Borrow");
            r.disconnect(p);
            r.wait([&] { return q.status().state != auth::RequestState::live; }, "Q ends");
            require(!std::holds_alternative<std::uint64_t>(
                        q.try_stage(StageKind::initial_read, payload("a"))) &&
                        !std::holds_alternative<auth::AuthJob>(q.job()),
                    "No next stage or helper call");
            require(r.released_regions().empty() && r.inspect_auth().permit_held,
                    "No free while the borrow lives; the permit held");
            j.reset();
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Drained");
            const auto g = r.released_regions();
            require(g.size() == 1 && g[0].size == 3 && g[0].zero, "Freed once, all zero");
        });
    }
    void PairMalformedWrongThread() { // F1
        pair_malformed(Event::empty_token, AuthFailure::wrong_thread, true);
    }
    void PairMalformedEmptyToken_data() { pair_data(); } // F2
    void PairMalformedEmptyToken() {
        QFETCH(bool, simulated);
        if (simulated)
            pair_simulated_p9(Event::empty_token);
        else
            pair_malformed(Event::empty_token, AuthFailure::unavailable);
    }
    void PairMalformedUnknownPeer() { // F3
        pair_malformed(Event::peer_gone, AuthFailure::disconnected);
    }
    void PairMalformedOrdered() { pair_malformed(Event::ordered, AuthFailure::ordered_peer); }
    void PairMalformedClosed() { pair_malformed(Event::closed, AuthFailure::disconnected); }
    void PairMalformedStopping() { pair_malformed(Event::stop, AuthFailure::stopping); }
    void PairMalformedPin_data() { pair_data(); } // F7
    void PairMalformedPin() {
        QFETCH(bool, simulated);
        if (simulated)
            pair_simulated_p9(Event::superseded);
        else
            pair_malformed(Event::superseded, AuthFailure::unavailable);
    }
    void PairMalformedUnregistered_data() { pair_data(); } // F8
    void PairMalformedUnregistered() {
        QFETCH(bool, simulated);
        if (simulated)
            pair_simulated_p9(Event::no_dispatcher);
        else
            pair_malformed(Event::no_dispatcher, AuthFailure::unavailable);
    }
    // F9 (P10 before P18): the port refuses busy (another Q holds the permit) and no transport
    // budget is registered: P10; port-refused.
    void PairBusyNoBudget() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p1 = r.peer();
            auto p2 = r.peer();
            auto q1 = r.admit(p1, false);
            AuthAccess::register_simulated_budget(*r.auth_host, {}); // no budget from here on
            const auto b = r.before();
            auto io = r.io_step(p2);
            refused(r.qt_step(io), AuthFailure::unavailable, "P10 before P18");
            r.port_refused(b, "Port-refused");
            require(q_live(q1), "The other Q is unchanged");
        });
    }
    // F10 (P10 before P11): 1025 bytes and no transport budget: P10; port-refused and
    // nothing_reserved.
    void PairOversizeNoBudget() {
        scenario([] {
            AuthRig r;
            r.budget = false;
            r.password = std::string(1025, 'k');
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            auto io = r.io_step(p);
            refused(r.qt_step(io), AuthFailure::unavailable, "P10 before P11");
            r.port_refused(b, "Port-refused");
            r.nothing_reserved(b.h, "Nothing reserved (acquisitions 0)");
        });
    }
    void UncleanReleaseWipes() { dropped_on_io(Drop::unclean); } // G1
    void CancelledReleaseWipes_data() {                          // G2
        QTest::addColumn<bool>("stopped");
        QTest::newRow("cancelled") << false;
        QTest::newRow("stopped") << true;
    }
    void CancelledReleaseWipes() {
        QFETCH(bool, stopped);
        dropped_on_io(stopped ? Drop::stopped : Drop::cancelled);
    }
    // G3 (§R4 step 5; C:486): the handoff dropped on Qt without try_begin_auth; R2.
    void DroppedHandoffWipes() {
        scenario([] {
            AuthRig r;
            real_start(r);
            auto p = r.peer();
            const auto b = r.before();
            {
                auto io = r.io_step(p);
                require(io.handoff.job.pending(), "Reserved");
            }
            r.reservation_released(b, 12, "R2 at the drop");
        });
    }
};

QTEST_GUILESS_MAIN(Api013RealTests)
#include "real_tests.moc"
