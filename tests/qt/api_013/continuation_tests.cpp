// SPDX-License-Identifier: GPL-3.0-or-later
// API-013 (#600) tests stage T1a. Rows derive from the closing contract review's §5 list over
// host-auth-continuations-v1.md (C:), its rebase (R:) and corrections RC1-RC19. Finish rule:
// RC4 and RC7 (not R:42 or R:90-91, C600C-1). Simulated timing per C:582-585: Q admitted at 1000
// ms, edge deadline 16000 ms, pipeline deadline 11000 ms, lease 13000 ms, a stage admitted at 1000
// ms enters by 6000 ms. Admitted-path rows use the test-only simulated producer (R4, R600C-3).
#include "fixture.hpp"

#include <thread>

using namespace api013;
namespace {
// Q's job stays held, so the password pipeline (deadline 11000 ms) is live.
auth::AuthRequestHandle admit_live(AuthRig &r, const host::PeerLease &p) {
    return r.admit(p, false);
}
// A consumer body that makes the bound read and returns a normal envelope.
void read_body(AuthRig &r) {
    r.consumer->body = [](auth::AuthExecution &e, auth::StageView) {
        (void)ok(bound_read(e), "Bound read");
        return std::optional{reply("env")};
    };
}
QString hex_sql(const char *sql) { return QString::fromLatin1(sql); }
const host::OrderedWake no_wake{nullptr, [](void *) noexcept {}};
// mark_ordered refused with the whole invalid_completion token (§1.2, RC10).
void mark_refused(const host::Result<host::Admitted> &m, const char *where) {
    require(std::holds_alternative<host::Failure>(m) &&
                std::get<host::Failure>(m) == host::Failure::invalid_completion,
            where);
}
// Every auth inspection field equal (A18 per-iteration delta, T600I-1).
bool same_auth(const auth::testing::AuthInspection &a, const auth::testing::AuthInspection &b) {
    return a.requests == b.requests && a.stage_records == b.stage_records && a.jobs == b.jobs &&
           a.permit_acquisitions == b.permit_acquisitions &&
           a.permit_releases == b.permit_releases && a.stage_copy_bytes == b.stage_copy_bytes &&
           a.permit_held == b.permit_held;
}
} // namespace

class Api013Tests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // R:205-209 (600.2 interim): no producer -> unavailable, nothing reserved.
    void A01_no_producer() {
        scenario([] {
            AuthRig r;
            r.producer = false;
            r.start_auth();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            refused(r.begin(p), AuthFailure::unavailable, "No producer refuses unavailable");
            r.nothing_reserved(before, "No permit, job, request or lease without a producer");
        });
    }
    // G4 (R:286-288) and C:121 "auth remains unavailable": no registered budget refuses
    // admission; a registered budget that answers unknown refuses too (C:81).
    void A02_no_budget_data() {
        QTest::addColumn<bool>("registered");
        QTest::newRow("unregistered") << false;
        QTest::newRow("unknown") << true;
    }
    void A02_no_budget() {
        QFETCH(bool, registered);
        scenario([registered] {
            AuthRig r;
            r.budget = registered;
            r.edge = std::nullopt;
            r.start_auth();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            refused(r.begin(p), AuthFailure::unavailable,
                    "Missing or unknown budget refuses unavailable");
            r.nothing_reserved(before, "No reservation without a trustworthy budget");
        });
    }
    // R:257-259 (R600C-4, kept by RC10): an already ordered peer refuses ordered_peer.
    void A03_ordered_peer() {
        scenario([] {
            AuthRig r([](host::Options &o) { o.ordered_close = host::CloseFrame{4500, "miss"}; });
            r.start_auth();
            auto p = r.peer();
            success(r.transport->on_io([&] {
                return r.transport->ingress->mark_ordered(p, {nullptr, [](void *) noexcept {}});
            }),
                    "Peer marked ordered before admission");
            const auto before = r.instance->inspect();
            refused(r.begin(p), AuthFailure::ordered_peer, "Ordered peer refuses ordered_peer");
            r.nothing_reserved(before, "Ordered-peer refusal reserves nothing");
        });
    }
    // RC15 (corrections l.278-289; advisor 1020.25 Q1): the real try_begin_auth on Qt races
    // mark_ordered on IO for one peer and exactly one succeeds. Admission first: Q holds its
    // request and the mark refuses invalid_completion, permanently (RC10). Mark first:
    // ordered_peer with nothing reserved (R:257-259). Which order occurs is unasserted.
    void A18_ordered_race() {
        scenario([] {
            using clock = std::chrono::steady_clock;
            AuthRig r([](host::Options &o) { o.ordered_close = host::CloseFrame{4500, "miss"}; });
            r.start_auth();
            const auto row_bound = clock::now() + std::chrono::seconds(120);
            int admission_first = 0, mark_first = 0; // T600I-3: logged, never asserted
            const auto base = r.instance->inspect(); // no auth request exists yet
            for (int i = 0; i < 200; ++i) {
                require(clock::now() < row_bound, "Row within 120 s");
                auto p = r.peer();
                auto token = r.transport->on_io(
                    [&] { return success(r.transport->ingress->auth_peer(p), "IO auth token"); });
                const auto h = r.handoff();
                const auto before = r.instance->inspect();
                const auto before_auth = r.inspect_auth();
                std::atomic<bool> ready{false}, go{false};
                std::optional<host::Result<host::Admitted>> marked;
                std::thread helper([&] { // blocks in on_io; the IO task spins until go
                    marked = r.transport->on_io([&] {
                        ready = true;
                        const auto until = clock::now() + std::chrono::seconds(2);
                        while (!go.load() && clock::now() < until) {
                        }
                        return r.transport->ingress->mark_ordered(p, no_wake);
                    });
                });
                const auto until = clock::now() + std::chrono::seconds(2);
                while (!ready.load() && clock::now() < until) {
                }
                go = true;
                auto begun =
                    r.auth_host->try_begin_auth(std::move(token), h, auth::AuthPurpose::sign_in);
                helper.join();
                const bool mark_won = std::holds_alternative<host::Admitted>(*marked);
                const bool auth_won = std::holds_alternative<auth::AuthRequestHandle>(begun);
                require(mark_won != auth_won, "Exactly one side wins");
                if (auth_won) {
                    mark_refused(*marked, "Mark lost: invalid_completion");
                    mark_refused(r.transport->on_io([&] {
                        return r.transport->ingress->mark_ordered(p, no_wake);
                    }),
                                 "Mark lost: refused again, permanently (RC10)");
                    // T600I-2: an ordered peer owns a diagnostic reserve (api-host-lifecycle-v1-
                    // corrections.md §1.2 l.55-57).
                    require(r.instance->inspect().diagnostic_reserves ==
                                before.diagnostic_reserves,
                            "Mark lost: P stays unordered, no diagnostic reserve");
                    require(r.inspect_auth().requests == 1, "Admission won: Q holds its request");
                    std::get<auth::AuthRequestHandle>(begun).cancel();
                    ++admission_first;
                } else {
                    refused(begun, AuthFailure::ordered_peer, "Mark won: ordered_peer");
                    // T600I-1: deltas against this iteration's snapshot; the permit counters
                    // are lifetime counters that earlier admitted iterations advanced.
                    const auto a = r.inspect_auth();
                    const auto hh = r.instance->inspect();
                    require(same_auth(a, before_auth) && a.requests == 0 && !a.permit_held &&
                                hh.associations == before.associations &&
                                hh.response.capacity == before.response.capacity,
                            "Mark won: no auth reservation in this iteration");
                    ++mark_first;
                }
                r.disconnect(p);
                // Quiescent before the next iteration's snapshots (600.17 non-flakiness): a
                // release the host completes in a later turn lands here, never after them.
                r.wait(
                    [&] {
                        const auto a = r.inspect_auth();
                        const auto hh = r.instance->inspect();
                        return a.requests == 0 && !a.permit_held && a.stage_records == 0 &&
                               a.jobs == 0 && a.stage_copy_bytes == 0 &&
                               a.permit_acquisitions == a.permit_releases &&
                               hh.diagnostic_reserves == 0 &&
                               hh.associations == base.associations &&
                               hh.response.capacity == base.response.capacity;
                    },
                    "Iteration cleanup ends Q and returns the reserve");
            }
            qInfo("A18 outcomes: admission_first=%d mark_first=%d", admission_first, mark_first);
        });
    }
    // R600C-29 (RC10 l.204-205 "a successful try_begin_auth"; R:243 "Any refusal reserves
    // nothing"): a refusal that comes after the ordered check of the one step (R:237-243: no
    // producer, busy) sets no submitted latch, so the peer can still be marked ordered.
    void A19_refusal_leaves_peer_markable_data() {
        QTest::addColumn<bool>("busy");
        QTest::newRow("no_producer") << false;
        QTest::newRow("busy") << true;
    }
    void A19_refusal_leaves_peer_markable() {
        QFETCH(bool, busy);
        scenario([busy] {
            AuthRig r([](host::Options &o) { o.ordered_close = host::CloseFrame{4500, "miss"}; });
            r.producer = busy; // no_producer: never registered (A01)
            r.start_auth();
            auto p1 = r.peer();
            auto p2 = r.peer();
            std::optional<auth::AuthRequestHandle> q1;
            if (busy)
                q1 = admit_live(r, p1); // holds the permit (A13)
            refused(r.begin(p2), busy ? AuthFailure::busy : AuthFailure::unavailable,
                    "Refused after the ordered check");
            success(r.transport->on_io(
                        [&] { return r.transport->ingress->mark_ordered(p2, no_wake); }),
                    "The refused peer can still be marked ordered");
        });
    }
    // R600I-1 (C:211 "reserve ... whole command and possible reply capacity ... BEFORE
    // posting/copying"; R:242-243 "initial payload/response/control reserves"; C:105-106): the
    // finishing stage's reply draws on the reply capacity its stage already reserved. A04's
    // two-stage success path finishes with one response slot (slots) or a response pool of
    // exactly the 8-byte reservation (capacity). A 9-byte reply exceeds its reservation and the
    // pool has no free room for the excess: still refused (excess, C:106 "Refuse exhaustion").
    // The excess reply is 8 bytes long with an actual capacity of 9 (C:99-100, T600I-13).
    void A20_reply_reservation_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("slots") << 0;
        QTest::newRow("capacity") << 1;
        QTest::newRow("excess") << 2;
    }
    void A20_reply_reservation() {
        QFETCH(int, variant);
        scenario([variant] {
            AuthRig r([variant](host::Options &o) {
                if (variant == 0)
                    o.limits.response_slots = 1;
                else {
                    o.auth.stage_bytes = 8; // the reply reservation of each stage (C:211)
                    o.limits.response_bytes = o.limits.response_capacity = variant == 1 ? 8 : 16;
                }
            });
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            read_body(r);
            if (variant == 2) {
                auto q2 = r.admit(p);
                std::optional<auth::AuthResult<std::uint64_t>> other;
                std::optional<auth::AuthResult<host::Admitted>> end;
                r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                    if (end)
                        return;
                    other = q2.try_stage(StageKind::initial_read, payload("x")); // pool now full
                    // T600I-13 (C:99-100): length 8 fits the stage reply limit; its actual
                    // capacity 9 exceeds the 8-byte reservation. Pool room is the only gap.
                    auto big = reply("12345678");
                    big.bytes.reserve(9);
                    require(big.bytes.size() == 8 && big.bytes.capacity() == 9,
                            "Reply of length 8 and capacity 9");
                    end = c.finish_auth(ReplyKind::success, std::move(big));
                };
                (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Storing read");
                r.wait([&] { return end.has_value(); }, "Completion reached finish_auth");
                (void)ok(std::move(*other), "q2 reserves the pool's other 8 bytes");
                refused(*end, AuthFailure::resource_limit, "Reply beyond its reservation refuses");
                return require(r.transport->handoffs == 0, "No handoff for the refused reply");
            }
            std::optional<auth::AuthResult<host::Admitted>> end;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &v) {
                if (v.kind == StageKind::accept_verified)
                    end = c.finish_auth(ReplyKind::success, reply("ok"));
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage 1");
            r.wait([&] { return r.consumer->completions == 1; }, "Stage 1 completes");
            (void)ok(q.try_stage(StageKind::accept_verified, payload("b")), "Stage 2");
            r.wait([&] { return end.has_value(); }, "Stage 2 reached finish_auth");
            (void)ok(std::move(*end), "The reply fits its own reservation");
            r.wait([&] { return r.transport->takes == 1; }, "One reply handed off and taken");
        });
    }
    // R600I-2 (C:78 "32 request records and 32 stage records, each charged 256 bytes in addition
    // to inherited host overhead"; R:242-243 admission's "request + first-stage records ...
    // control reserves", 600.12; C:66-67 terminal records stay charged until drained): with
    // the default 256 bytes per record, Inspection::control_charge holds one charge per live
    // request record and per stage record (admission's reserved first-stage record included),
    // and each charge leaves with its slot.
    void A21_control_charge() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            const std::uint64_t base = r.instance->inspect().control_charge, cb = 256;
            const auto charge = [&] { return r.instance->inspect().control_charge; };
            auto q = r.admit(p);
            require(charge() == base + 2 * cb, "Admission charges its request and first record");
            read_body(r);
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage 1");
            require(charge() == base + 2 * cb, "Stage 1 uses the reserved first record");
            // T600I-12 (c), R:243 "Any refusal reserves nothing": a second stage while one is
            // open refuses and charges nothing.
            refused(q.try_stage(StageKind::accept_verified, payload("x")),
                    AuthFailure::resource_limit, "A second open stage refuses");
            require(charge() == base + 2 * cb, "The refused stage charges nothing");
            r.wait([&] { return r.inspect_auth().stage_records == 0; },
                   "Stage 1's record released");
            require(charge() == base + cb, "The first record's charge leaves with its slot");
            (void)ok(q.try_stage(StageKind::accept_verified, payload("b")), "Stage 2");
            require(charge() == base + 2 * cb, "A new stage record holds its charge");
            r.wait([&] { return r.inspect_auth().stage_records == 0; },
                   "Stage 2's record released");
            require(charge() == base + cb, "Only the request's charge remains");
            q.cancel();
            r.wait([&] { return r.inspect_auth().requests == 0; }, "Q drains and releases");
            require(charge() == base, "The request's charge leaves with its slot");
            // T600I-12 (b), R:243: a refused admission (permit busy) charges nothing.
            auto q3 = r.admit(p, false); // holds the permit (A13)
            require(charge() == base + 2 * cb, "q3 holds its request and first record");
            refused(r.begin(p), AuthFailure::busy, "Admission while the permit is busy refuses");
            require(charge() == base + 2 * cb, "The refused admission charges nothing");
            // T600I-12 (a), C:66-67: a request drained before it uses its first-stage record
            // releases both charges.
            q3.cancel();
            r.wait([&] { return r.inspect_auth().requests == 0; }, "q3 drains unstaged");
            require(charge() == base, "Request and unused first record both released");
        });
    }
    // HC01 (C:58-60, C:591; R:55-62): one original association across distinct stages.
    void A04_original_survives_stages() {
        scenario([] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            require(r.instance->inspect().associations == 1, "Q holds one association");
            read_body(r);
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &v) {
                require(r.instance->inspect().associations == 1, "Same original association");
                if (v.kind == StageKind::accept_verified) // RC1 item 2: matching later read
                    (void)ok(c.finish_auth(ReplyKind::success, reply("ok")), "Finish from item 2");
            };
            const auto s1 = ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage 1");
            r.wait([&] { return r.consumer->completions == 1; }, "Stage 1 completes");
            const auto s2 = ok(q.try_stage(StageKind::accept_verified, payload("b")), "Stage 2");
            r.wait([&] { return r.transport->takes == 1; }, "One reply handed off and taken");
            require(s1 != 0 && s2 != 0 && s1 != s2 &&
                        r.consumer->stages == std::vector<std::uint64_t>{s1, s2},
                    "Distinct stage identities, each executed once");
            require(q.status().state == auth::RequestState::finished, "Q finished once");
        });
    }
    // HC02 (C:82, C:226, C:592; R:61-69 entry, B:95): entry 5999 eligible; 6000/6001 not.
    void A05_queue_entry_deadline_data() {
        QTest::addColumn<int>("t");
        QTest::newRow("5999") << 5999;
        QTest::newRow("6000") << 6000;
        QTest::newRow("6001") << 6001;
    }
    void A05_queue_entry_deadline() {
        QFETCH(int, t);
        scenario([t] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = admit_live(r, p);
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage admitted at 1000");
            require(r.inspect_auth().stage_records == 1, "Stage record reserved before posting");
            r.at(t); // the stage enters on the next owner turn
            r.wait([&] { return r.inspect_auth().stage_records == 0; }, "Stage resolved");
            if (t == 5999)
                require(r.consumer->bodies == 1 && r.consumer->settled.size() == 1,
                        "Entry at 5999 runs the body once and settles");
            else
                require(r.consumer->bodies == 0 && r.consumer->settled.empty(),
                        "Entry at or after 6000: no body, no unit, no writer result");
        });
    }
    // HC03 (C:80, C:437, C:593): the pipeline deadline 11000 is an equality expiry.
    void A06_pipeline_deadline_data() {
        QTest::addColumn<int>("t");
        QTest::newRow("10999") << 10999;
        QTest::newRow("11000") << 11000;
        QTest::newRow("11001") << 11001;
    }
    void A06_pipeline_deadline() {
        QFETCH(int, t);
        scenario([t] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = admit_live(r, p);
            r.at(t);
            auto s = q.try_stage(StageKind::accept_verified, payload("a"));
            if (t == 10999) {
                (void)ok(std::move(s), "10999 may schedule the next stage");
                require(r.inspect_auth().stage_records == 1, "Its stage record is reserved");
            } else
                refused(s, AuthFailure::expired, "Pipeline equality or later expires");
        });
    }
    // HC04 (C:81, C:594) with the RC4/RC7 finish rule: lease 13000 is an equality expiry.
    // At 13000 the completion's fresh lease check fails (C:226-229, R:79-80): complete
    // and finish_auth never run, and no stage admits at the lease (folded from A08).
    void A07_lease_deadline_data() {
        QTest::addColumn<int>("t");
        QTest::newRow("12999") << 12999;
        QTest::newRow("13000") << 13000;
    }
    void A07_lease_deadline() {
        QFETCH(int, t);
        scenario([t] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p); // plaintext drained: the pipeline no longer clips
            r.consumer->body = [&r, t](auth::AuthExecution &e, auth::StageView) {
                (void)ok(bound_read(e), "Storing read");
                r.at(t); // completion and finish happen at t
                return std::optional{reply("env")};
            };
            std::optional<auth::AuthResult<host::Admitted>> end;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                end = c.finish_auth(ReplyKind::success, reply("ok"));
            };
            r.at(9000);
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage at 9000");
            if (t == 12999) {
                r.wait([&] { return end.has_value(); }, "Completion reached finish_auth");
                (void)ok(std::move(*end), "12999 inside the lease");
                return r.wait([&] { return r.transport->takes == 1; }, "One handoff");
            }
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Accepted stage settles");
            require(r.consumer->completions == 0 && !end && r.transport->handoffs == 0,
                    "No complete, finish or handoff at the lease");
            require(q.status().state == auth::RequestState::ended &&
                        q.status().cause == AuthFailure::expired,
                    "Q ends expired at 13000");
            refused(q.try_stage(StageKind::initial_read, payload("b")), AuthFailure::expired,
                    "No stage admits at lease 13000");
        });
    }
    // C:81, C:126-129: remaining budget <=2000 refuses; shorter budgets clip lease and
    // pipeline. The 15000 lease (13000) is covered by A07.
    void A08_budget_clip_data() {
        QTest::addColumn<int>("remaining");
        QTest::newRow("2000") << 2000;
        QTest::newRow("2001") << 2001;
    }
    void A08_budget_clip() {
        QFETCH(int, remaining);
        scenario([remaining] {
            AuthRig r;
            r.edge = (1000 + std::uint64_t(remaining)) * ms;
            r.start_auth();
            auto p = r.peer();
            const auto before = r.instance->inspect();
            if (remaining == 2000) {
                auto b = r.begin(p);
                require(!std::holds_alternative<host::NotImplemented>(b),
                        "UNIMPLEMENTED API-013 auth host: budget 2000");
                require(std::holds_alternative<AuthFailure>(b), "Budget 2000 refuses admission");
                return r.nothing_reserved(before, "Refused budget reserves nothing");
            }
            auto q = r.admit(p);
            r.at(1001); // lease = min(13000, 3001 - 2000) = 1001
            refused(q.try_stage(StageKind::initial_read, payload("a")), AuthFailure::expired,
                    "Clipped lease 1001 is an equality expiry");
        });
    }
    // HC06 (C:433-440, C:596): unavailable or regressing elapsed refuses.
    void A09_elapsed_failure_data() {
        QTest::addColumn<bool>("regress");
        QTest::newRow("unavailable") << false;
        QTest::newRow("regression") << true;
    }
    void A09_elapsed_failure() {
        QFETCH(bool, regress);
        scenario([regress] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            if (!regress) {
                r.elapsed->available = false;
                return refused(r.begin(p), AuthFailure::elapsed_unavailable,
                               "Unavailable elapsed refuses admission");
            }
            r.elapsed->now = 1000 * ms + 100;
            auto q = r.admit(p);
            r.elapsed->now = 1000 * ms + 99; // same reader, 100 -> 99 ns
            refused(q.try_stage(StageKind::initial_read, payload("a")),
                    AuthFailure::elapsed_unavailable, "Same-owner regression refuses");
        });
    }
    // HC07 (R:242, C:74, C:76, C:78, C:597): cap 2 counts admission's first-stage record;
    // 65537 refuses.
    void A10_stage_cap_data() {
        QTest::addColumn<bool>("bytes");
        QTest::newRow("records") << false;
        QTest::newRow("payload") << true;
    }
    void A10_stage_cap() {
        QFETCH(bool, bytes);
        scenario([bytes] {
            AuthRig r([](host::Options &o) { o.auth.stage_records = 2; });
            r.start_auth();
            auto p = r.peer();
            auto q1 = r.admit(p);
            if (bytes) {
                const std::string fits(65536, 'p'), over(65537, 'p');
                refused(q1.try_stage(StageKind::initial_read, payload(over)),
                        AuthFailure::resource_limit, "65537 refuses before copy");
                return (void)ok(q1.try_stage(StageKind::initial_read, payload(fits)), "65536 fits");
            }
            require(r.inspect_auth().stage_records == 1, "Admission reserves q1's first record");
            (void)ok(q1.try_stage(StageKind::initial_read, payload("a")), "Stage record 1");
            auto q2 = r.admit(p);
            (void)ok(q2.try_stage(StageKind::initial_read, payload("b")), "Stage record 2");
            refused(r.begin(p), AuthFailure::resource_limit, "Third admission refuses");
            require(r.inspect_auth().requests == 2 && r.inspect_auth().stage_records == 2,
                    "Refused admission reserves no request or stage record");
            r.wait([&] { return r.consumer->completions == 2; }, "Both stages complete");
            require(r.consumer->bodies == 2, "Only the two posted stages run; no retry on release");
        });
    }
    // HC10 (C:75, C:600): reduced attempt credit 3 counts a refused attempt; no reuse.
    void A11_stage_attempts() {
        scenario([] {
            AuthRig r([](host::Options &o) { o.auth.stage_attempts = 3; });
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            refused(q.try_stage(StageKind::initial_read, payload(std::string(65537, 'p'))),
                    AuthFailure::resource_limit, "Attempt 1 refused, still counted (C:75)");
            const auto s2 = ok(q.try_stage(StageKind::initial_read, payload("a")), "Attempt 2");
            r.wait([&] { return r.consumer->completions == 1; }, "Attempt 2 completes");
            const auto s3 = ok(q.try_stage(StageKind::upgrade_read, payload("c")), "Attempt 3");
            r.wait([&] { return r.consumer->completions == 2; }, "Attempt 3 completes");
            refused(q.try_stage(StageKind::upgrade_read, payload("d")), AuthFailure::resource_limit,
                    "Attempt 4 exceeds the credit");
            require(s3 > s2, "Stage ordinals never wrap or reuse");
        });
    }
    // HC42 (C:73, C:632): reduced auth cap 2; the third refuses, ordinary work still admits.
    void A12_request_cap() {
        scenario([] {
            AuthRig r([](host::Options &o) { o.auth.requests = 2; });
            r.start_auth();
            auto p = r.peer();
            auto q1 = r.admit(p);
            auto q2 = r.admit(p);
            refused(r.begin(p), AuthFailure::resource_limit, "Third auth request refuses");
            require(r.inspect_auth().requests == 2, "Two auth originals remain");
            success(r.submit(p, "O"), "Ordinary command keeps its own association");
        });
    }
    // HC27/HC28/HC20 (C:79, C:316-338, C:617-618): one permit, zero waiting jobs; a
    // cancelled Q keeps it until its last job borrow returns; release exactly once.
    void A13_permit_exclusion_data() {
        QTest::addColumn<bool>("cancel");
        QTest::newRow("live") << false;
        QTest::newRow("cancelled") << true;
    }
    void A13_permit_exclusion() {
        QFETCH(bool, cancel);
        scenario([cancel] {
            AuthRig r;
            r.start_auth();
            auto p1 = r.peer();
            auto p2 = r.peer();
            auto q1 = admit_live(r, p1);
            std::optional<auth::AuthJob> helper = ok(q1.job(), "Helper borrows the job");
            if (cancel)
                r.disconnect(p1);
            refused(r.begin(p2), AuthFailure::busy, "Second password work refuses busy");
            require(r.inspect_auth().permit_held && r.inspect_auth().requests == 1,
                    "No waiting job; the permit stays held");
            if (!cancel)
                q1.end_password_work();
            helper.reset(); // the native call returns; the borrow drains
            r.wait([&] { return !r.inspect_auth().permit_held; }, "Permit freed after drain");
            require(r.inspect_auth().permit_releases == 1, "Released exactly once");
            (void)r.admit(p2);
        });
    }
    // HC38 (C:226-229, C:628): entry cutoff applies at entry only; the pipeline
    // deadline refuses further facade calls.
    void A14_entry_versus_running_data() {
        QTest::addColumn<int>("t");
        QTest::newRow("6001") << 6001;
        QTest::newRow("11000") << 11000;
    }
    void A14_entry_versus_running() {
        QFETCH(int, t);
        scenario([t] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = admit_live(r, p);
            std::optional<auth::AuthResult<auth::BoundRead>> read;
            r.consumer->body = [&](auth::AuthExecution &e, auth::StageView) {
                r.at(t);
                read = bound_read(e);
                return std::optional{reply("env")};
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Stage at 1000");
            r.at(5999);
            r.wait([&] { return r.consumer->settled.size() == 1; }, "Stage settles");
            require(read.has_value(), "The entered body called the facade");
            if (t == 6001)
                (void)ok(std::move(*read), "Passed entry cutoff alone does not expire");
            else
                refused(*read, AuthFailure::expired, "Pipeline equality refuses the facade");
        });
    }
    // RC17 with its example row: missing stores E; after E->F the next value read fails.
    void A15_missing_then_change() {
        scenario([] {
            AuthRig r;
            r.selection = "nobody"; // account Z is absent
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            std::vector<auth::AuthResult<auth::BoundRead>> reads;
            r.consumer->body = [&](auth::AuthExecution &e, auth::StageView) {
                reads.push_back(bound_read(e));
                return std::optional{reply("env")};
            };
            std::optional<auth::AuthResult<host::Admitted>> late;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                if (r.consumer->completions > 1)
                    late = c.finish_auth(ReplyKind::refusal, reply("no"));
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Missing stage");
            r.wait([&] { return r.consumer->completions == 1; }, "Missing stage completes");
            const auto *first = reads.empty() ? nullptr : std::get_if<auth::BoundRead>(&reads[0]);
            const auto *miss = first ? std::get_if<AccountSessionReadFailure>(first) : nullptr;
            require(reads.size() == 1 && miss && *miss == AccountSessionReadFailure::missing,
                    "First read answers missing");
            r.change(p, {hex_sql("INSERT INTO subathon_accounts SELECT installation_ref,X'5a',"
                                 "application_access_enabled,session_epoch_ref,revision_ref "
                                 "FROM subathon_accounts WHERE account_ref=X'41'"),
                         hex_sql("INSERT INTO subathon_local_credentials SELECT "
                                 "installation_ref,X'5a',revision_ref,verifier_format,"
                                 "encoded_verifier FROM subathon_local_credentials WHERE "
                                 "account_ref=X'41'"),
                         hex_sql("UPDATE subathon_account_installation SET "
                                 "session_epoch_ref=X'46'")});
            (void)ok(q.try_stage(StageKind::accept_verified, payload("b")), "Value read stage");
            r.wait([&] { return reads.size() == 2 && r.consumer->settled.size() == 2; },
                   "Value read stage settles");
            refused(reads[1], AuthFailure::unavailable, "F differs from stored E");
            const auto facts = AuthAccess::original_facts(q);
            require(facts && facts->current.installation_ref == "I" &&
                        facts->current.session_epoch_ref == "E" && facts->revision_ref == "J",
                    "Stored facts stay E");
            require(q.status().state == auth::RequestState::ended &&
                        q.status().cause == AuthFailure::unavailable && !late &&
                        r.transport->handoffs == 0,
                    "Q ends unavailable; no finish of either kind");
        });
    }
    // RC7 items 4 and the gate: on a missing stage a refusal finishes, a success does not.
    void A16_missing_stage_gate_data() {
        QTest::addColumn<bool>("success");
        QTest::newRow("refusal") << false;
        QTest::newRow("success") << true;
    }
    void A16_missing_stage_gate() {
        QFETCH(bool, success);
        scenario([success] {
            AuthRig r;
            r.selection = "nobody";
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            read_body(r);
            std::optional<auth::AuthResult<host::Admitted>> end;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &) {
                end = c.finish_auth(success ? ReplyKind::success : ReplyKind::refusal, reply("no"));
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Missing stage");
            r.wait([&] { return end.has_value(); }, "Completion reached finish_auth");
            if (!success) {
                (void)ok(std::move(*end), "Refusal from an installation-comparing stage");
                return r.wait([&] { return r.transport->takes == 1; }, "One refusal handoff");
            }
            refused(*end, AuthFailure::invalid_completion, "Success needs RC1 items 1-3");
            require(r.transport->handoffs == 0, "No handoff for the refused success");
        });
    }
    // RC8 required row, RC11, RC12: stale with unchanged installation facts reaches
    // complete with the success bar; success refuses, a refusal finishes. Two requests.
    void A17_stale_unchanged_data() {
        QTest::addColumn<bool>("success");
        QTest::newRow("refusal") << false;
        QTest::newRow("success") << true;
    }
    void A17_stale_unchanged() {
        QFETCH(bool, success);
        scenario([success] {
            AuthRig r;
            r.start_auth();
            auto p = r.peer();
            auto q = r.admit(p);
            std::optional<CompleteLocalCredentialFacts> facts;
            std::optional<auth::AuthResult<LifecycleWriteResult>> save;
            r.consumer->body = [&](auth::AuthExecution &e, auth::StageView v) {
                if (v.kind == StageKind::initial_read) {
                    auto read = ok(bound_read(e), "Read A");
                    const auto *f = std::get_if<CompleteLocalCredentialFacts>(&read);
                    require(f != nullptr, "Read A returns A's complete facts");
                    facts = *f;
                    return std::optional{reply("env")};
                }
                require(facts.has_value(), "Storing read ran before the save stage");
                const auto &c = facts->local.credential;
                save = e.credentials().replace_bound_password_upgrade(
                    {"A", "q", c.revision_ref, c.encoded_verifier, c.encoded_verifier}, "N",
                    *facts);
                return std::optional{reply("env")};
            };
            std::optional<auth::AuthResult<host::Admitted>> end;
            std::optional<auth::StageResultView> seen;
            r.consumer->done = [&](auth::AuthCompletion &c, const auth::StageResultView &v) {
                if (v.kind != StageKind::save_upgrade)
                    return;
                seen = v;
                end = c.finish_auth(success ? ReplyKind::success : ReplyKind::refusal, reply("no"));
            };
            (void)ok(q.try_stage(StageKind::initial_read, payload("a")), "Storing read");
            r.wait([&] { return r.consumer->completions == 1; }, "Storing read completes");
            require(facts.has_value(), "Storing read returned A's facts");
            r.change(p, {hex_sql("UPDATE subathon_local_credentials SET revision_ref=X'4d' "
                                 "WHERE account_ref=X'41'")});
            (void)ok(q.try_stage(StageKind::save_upgrade, payload("b")), "Save stage");
            r.wait([&] { return end.has_value(); }, "Stale-unchanged stage reaches complete");
            require(save && std::holds_alternative<LifecycleWriteResult>(*save) &&
                        std::get<LifecycleWriteResult>(*save) == LifecycleWriteResult::stale,
                    "Storage answers stale");
            require(seen.has_value(), "Save stage reached complete");
            require(seen->stale && seen->success_barred, "Stage result carries stale and bar");
            if (!success) {
                (void)ok(std::move(*end), "Refusal from a stale-unchanged stage");
                return r.wait([&] { return r.transport->takes == 1; }, "One refusal handoff");
            }
            refused(*end, AuthFailure::invalid_completion, "Success barred after stale");
            require(r.transport->handoffs == 0, "No lease for the barred success");
        });
    }
    // I1 (T2b; #1129 twin, H3 real-admission mode): A05_queue_entry_deadline's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA05QueueEntryDeadline_data() { A05_queue_entry_deadline_data(); }
    void RealA05QueueEntryDeadline() {
        RealMode real;
        A05_queue_entry_deadline();
    }
    // I28 (T2c; #1129 twin, H3 real-admission mode): A20_reply_reservation's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA20ReplyReservation_data() { A20_reply_reservation_data(); }
    void RealA20ReplyReservation() {
        RealMode real;
        A20_reply_reservation();
    }
    // I29 (T2c; #1129 twin, H3 real-admission mode): A04_original_survives_stages's scenario and
    // every assertion, unchanged, with Q admitted on the real path.
    void RealA04OriginalSurvivesStages() {
        RealMode real;
        A04_original_survives_stages();
    }
    // I30 (T2c; #1129 twin, H3 real-admission mode): A06_pipeline_deadline's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA06PipelineDeadline_data() { A06_pipeline_deadline_data(); }
    void RealA06PipelineDeadline() {
        RealMode real;
        A06_pipeline_deadline();
    }
    // I31 (T2c; #1129 twin, H3 real-admission mode): A07_lease_deadline's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA07LeaseDeadline_data() { A07_lease_deadline_data(); }
    void RealA07LeaseDeadline() {
        RealMode real;
        A07_lease_deadline();
    }
    // I32 (T2c; #1129 twin, H3 real-admission mode): A08_budget_clip's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA08BudgetClip_data() { A08_budget_clip_data(); }
    void RealA08BudgetClip() {
        RealMode real;
        A08_budget_clip();
    }
    // I33 (T2c; #1129 twin, H3 real-admission mode): A11_stage_attempts's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA11StageAttempts() {
        RealMode real;
        A11_stage_attempts();
    }
    // I34 (T2c; #1129 twin, H3 real-admission mode): A14_entry_versus_running's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA14EntryVersusRunning_data() { A14_entry_versus_running_data(); }
    void RealA14EntryVersusRunning() {
        RealMode real;
        A14_entry_versus_running();
    }
    // I35 (T2c; #1129 twin, H3 real-admission mode): A15_missing_then_change's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA15MissingThenChange() {
        RealMode real;
        A15_missing_then_change();
    }
    // I36 (T2c; #1129 twin, H3 real-admission mode): A16_missing_stage_gate's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    // Tests-stage obligation C1129R5-3 (1129.15): A16 asserts `failed` but not
    // `success_barred`. The contract gives no distinct outcome there: after a missing stage
    // `success` refuses by the comparing-stage rule (rebase items 1-3, Final response),
    // whatever the success bar, so the case table needs no further row.
    void RealA16MissingStageGate_data() { A16_missing_stage_gate_data(); }
    void RealA16MissingStageGate() {
        RealMode real;
        A16_missing_stage_gate();
    }
    // I37 (T2c; #1129 twin, H3 real-admission mode): A17_stale_unchanged's scenario and every
    // assertion, unchanged, with Q admitted on the real path.
    void RealA17StaleUnchanged_data() { A17_stale_unchanged_data(); }
    void RealA17StaleUnchanged() {
        RealMode real;
        A17_stale_unchanged();
    }
};
QTEST_GUILESS_MAIN(Api013Tests)
#include "continuation_tests.moc"
