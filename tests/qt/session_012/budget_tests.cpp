// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) tests stage T1: the bundled-edge AUTH-route transport budget, host and
// unit rows of build/evidence case-table-v3 over auth-route-transport-budget-v1.md (TB) §8 and
// advisor rulings 606.1/606.2. Defaults (TB l.243-253): A 1000 by a positive read, admission
// at 1500, E 15000, no R or H before D; so D = T = 16000, lease 13500, pipeline 11500. Every
// first-read observation, consumer and password is simulated and synthetic. Each refusal row's
// admitting control is its own case (`control`), so the row's own assertion comes first (606.6).
#include "budget_fixture.hpp"
using namespace s012;
namespace {
constexpr std::uint64_t u64_max = std::numeric_limits<std::uint64_t>::max();

// Unit rows: a pin built directly, so TB09's simulated producer inputs need no policy.
si::Handoff pinned(sp::Facts f) {
    return handoff_for(std::make_shared<const sp::Snapshot>(sp::Snapshot{1, 1, "g1", std::move(f)}),
                       7);
}
struct Unit {
    const char *name;
    void (*mutate)(sp::Facts &); // the one invalid producer input; null for the positive row
    auth::EdgeIdentity registered = pair;
};
const Unit units[] = {
    {"I01_registered_pair", nullptr},
    {"I02_base_template", [](sp::Facts &f) { f.edge_config = base_template; }},
    {"I03_foreign_artifact", [](sp::Facts &f) { f.edge_artifact = 99; }},
    {"I04_direct_tls", [](sp::Facts &f) { f.mode = sp::Facts::Mode::direct_tls; }},
    {"I05_direct_plain", [](sp::Facts &f) { f.mode = sp::Facts::Mode::direct_plain; }},
    {"I06_unspecified", [](sp::Facts &f) { f.mode = sp::Facts::Mode::unspecified; }},
    {"I07_foreign_grammar", [](sp::Facts &f) { f.forwarding_grammar = 2; }},
    // auth_budget.hpp: every id nonzero. The registered and the pinned id are both zero.
    {"I13a_zero_artifact", [](sp::Facts &f) { f.edge_artifact = 0; }, {0, 12, 1}},
    {"I13b_zero_config", [](sp::Facts &f) { f.edge_config = 0; }, {11, 0, 1}},
    {"I13c_zero_grammar", [](sp::Facts &f) { f.forwarding_grammar = 0; }, {11, 12, 0}},
};

// Admitted rows: the deadline the row's oracle fixes, from both sides. `lease`: a drained Q
// (C:92-94) finishes at t; otherwise a live Q posts a stage at t (pipeline). Equality expires.
struct Deadline {
    const char *name;
    std::uint64_t admit;
    Inputs in;
    bool lease;
    std::uint64_t t;
    bool inside;
    bool after = false; // L01: past the lease and D, still one handoff and Q finished
};
const Inputs r9000{.request_ms = 8000}, r6000{.request_ms = 5000};
const Inputs h9000{.request_ms = 10000, .exposed = 9000 * ms};
const Inputs r9000h12000{.request_ms = 8000, .exposed = 12000 * ms}; // R < H < D
const Deadline deadlines[] = {
    {"TB01_lease_13499", 1500, {}, true, 13499, true},
    {"TB01_lease_13500", 1500, {}, true, 13500, false},
    {"TB01_pipeline_11499", 1500, {}, false, 11499, true},
    {"TB01_pipeline_11500", 1500, {}, false, 11500, false},
    {"TB03_handoff_12500", 1500, {}, true, 12500, true, true},
    {"TB06_lease_12998", 999, {}, true, 12998, true},
    {"TB06_lease_12999", 999, {}, true, 12999, false},
    {"TB06_pipeline_10998", 999, {}, false, 10998, true},
    {"TB06_pipeline_10999", 999, {}, false, 10999, false},
    {"TB12_lease_13999", 13999, {}, true, 13999, true},
    {"TB12_lease_14000", 13999, {}, true, 14000, false},
    {"TB14_lease_6999", 1500, r9000, true, 6999, true},
    {"TB14_lease_7000", 1500, r9000, true, 7000, false},
    {"TB22_lease_3999", 1500, r6000, true, 3999, true},
    {"TB22_lease_4000", 1500, r6000, true, 4000, false},
    {"TB23_lease_6999", 1500, h9000, true, 6999, true},
    {"TB23_lease_7000", 1500, h9000, true, 7000, false},
    {"TB23b_lease_6999", 1500, r9000h12000, true, 6999, true},
    {"TB23b_lease_7000", 1500, r9000h12000, true, 7000, false},
};

// Refusal rows: ONE call with the row's faults refuses with the whole token and reserves
// nothing. Rows without an X name carry exactly one invalid input. `controls`: earlier
// admissions at 1500 that the row's pair needs; the row does not assert them, its control does.
struct Fault {
    const char *name;
    Inputs in{};
    std::uint64_t at = 1500;
    AuthFailure expect = AuthFailure::unavailable;
    int controls = 0;
    bool live = false; // controls keep their password work, so the permit stays held
    bool ordered = false, closed = false, stale = false, oversized = false;
    bool registered = true; // false: no budget registered (G4)
    std::uint64_t requests = 32;
};
const Inputs buffered{.buffered = true}, short_r{.request_ms = 2500};
constexpr auto expired = AuthFailure::expired, resource_limit = AuthFailure::resource_limit;
const Fault faults[] = {
    {.name = "TB02_buffered_successor", .in = buffered},
    {.name = "TB24_no_observation", .in = {.attach = Attach::none}},
    {.name = "AT1_second_attach", .in = {.attach = Attach::twice}},
    {.name = "AT2_attach_on_qt", .in = {.attach = Attach::on_qt}},
    {.name = "TB08_foreign_listener", .in = {.foreign = 1}},
    {.name = "TB08_foreign_connection", .in = {.foreign = 2}},
    {.name = "TB08_foreign_sequence", .in = {.foreign = 3}},
    {.name = "TB05_overflow", .in = {.anchor = u64_max - 10000 * ms, .request_ms = 5000}},
    {.name = "TB09v_not_current", .stale = true},
    {.name = "TB13a_equality", .at = 14000, .expect = expired},
    {.name = "TB14b_short_request", .in = short_r, .expect = expired},
    {.name = "TB22b_shipped_4000", .in = r6000, .at = 4000, .expect = expired},
    {.name = "TB21_closed_before", .expect = AuthFailure::disconnected, .closed = true},
    {.name = "X01_unknown_then_sample", .in = {.buffered = true, .no_sample = true}},
    {.name = "X02_sample_then_margin", // an earlier admission leaves a good Qt sample (1500)
     .in = {.request_ms = 2500, .no_sample = true},
     .expect = AuthFailure::elapsed_unavailable,
     .controls = 1},
    {.name = "X03_ordered_then_unknown",
     .in = buffered,
     .expect = AuthFailure::ordered_peer,
     .ordered = true},
    {.name = "X05_unknown_then_busy", .in = buffered, .controls = 1, .live = true},
    {.name = "X06_margin_then_busy", .in = short_r, .expect = expired, .controls = 1, .live = true},
    {.name = "X07_unknown_then_limit", .in = buffered, .controls = 1, .requests = 1},
    {.name = "X08_password_then_unknown",
     .in = buffered,
     .expect = resource_limit,
     .oversized = true},
    {.name = "X08_password_then_sample",
     .in = {.no_sample = true},
     .expect = resource_limit,
     .oversized = true},
    {.name = "X08_password_then_margin",
     .in = short_r,
     .expect = resource_limit,
     .oversized = true},
    {.name = "X09_g4_then_password", .oversized = true, .registered = false},
};
std::function<void(host::Options &)> options(const Fault &f) {
    return [&f](host::Options &o) {
        o.auth.requests = f.requests;
        if (f.ordered)
            o.ordered_close = host::CloseFrame{4500, "miss"};
    };
}
// The row's earlier admissions; `check` (its control case only) asserts each one.
std::vector<auth::AuthRequestHandle> hold(BudgetRig &r, const Fault &f, bool check) {
    std::vector<auth::AuthRequestHandle> held;
    for (int i = 0; i < f.controls; ++i) {
        auto c = r.begin(r.peer(), 1500);
        if (check)
            held.push_back(ok(std::move(c), "Control admitted"));
        else if (auto *q = std::get_if<auth::AuthRequestHandle>(&c))
            held.push_back(std::move(*q));
        else
            continue;
        if (!f.live)
            held.back().end_password_work();
    }
    return held;
}
// A drained Q (C:92-94) whose one stage completes at t: inside the lease it finishes and hands
// off once; at the lease (equality expires) it ends expired with no complete, finish or handoff.
void lease_at(BudgetRig &r, auth::AuthRequestHandle &q, std::uint64_t t, bool inside) {
    q.end_password_work();
    auto end = std::make_shared<std::optional<auth::AuthResult<host::Admitted>>>();
    r.consumer->during = [&r, t] { r.at(t); };
    r.consumer->done = [end](auth::AuthCompletion &c) {
        *end = c.finish_auth(auth::ReplyKind::refusal, reply("no"));
    };
    (void)ok(q.try_stage(StageKind::initial_read, bytes("a")), "Stage at admission");
    if (inside) {
        r.wait([&] { return end->has_value(); }, "Completion reached finish_auth");
        (void)ok(std::move(**end), "Finish inside the lease");
        return r.wait([&] { return r.transport->takes == 1; }, "One handoff");
    }
    r.wait([&] { return r.consumer->settled == 1; }, "Stage settles");
    require(r.consumer->completions == 0 && !*end && r.transport->handoffs == 0,
            "No complete, finish or handoff at the lease");
    require(q.status().state == auth::RequestState::ended &&
                q.status().cause == AuthFailure::expired,
            "Q ends expired at the lease");
}
template <class Rows> void rows(const Rows &table) {
    QTest::addColumn<int>("row");
    for (int i = 0; i < int(std::size(table)); ++i)
        QTest::newRow(table[i].name) << i;
}
} // namespace

class Session012Tests final : public QObject {
    Q_OBJECT
  private slots:
    void init() { qt_test_support::fail_on_sql_warnings(); }
    // TB §2-§3, TB09 (i)-(iv) (606.1 Q4): the registered pair gives D = A + E (I01, the
    // control of every other row); each foreign identity or mode, or a zero id, gives unknown.
    void identity_data() { rows(units); }
    void identity() {
        QFETCH(int, row);
        scenario([row] {
            const auth::FirstRead read{1, 1, 7, 1000 * ms, 16000 * ms, std::nullopt};
            if (!units[row].mutate) // the control of every other row (606.6)
                return require(auth::edge_deadline(pair, pinned(facts()), read) == 16000 * ms,
                               "Registered pair: D = A + 15000");
            auto f = facts();
            units[row].mutate(f);
            require(!auth::edge_deadline(units[row].registered, pinned(f), read), units[row].name);
        });
    }
    // TB01, TB03, TB06 (a), TB12, TB13 (b), TB14 (a), TB20, TB22 (a), TB23 (a) and R < H < D.
    void deadline_data() { rows(deadlines); }
    void deadline() {
        QFETCH(int, row);
        scenario([row] {
            const auto &d = deadlines[row];
            BudgetRig r;
            r.start_budget();
            auto q = r.admit(d.admit, d.in);
            if (!d.lease) {
                r.at(d.t);
                const auto s = q.try_stage(StageKind::initial_read, bytes("a"));
                if (d.inside)
                    return (void)ok(s, "Stage inside the pipeline");
                return refused(s, AuthFailure::expired, "Pipeline equality expires");
            }
            lease_at(r, q, d.t, d.inside);
            if (!d.after)
                return;
            r.at(20000);
            QTest::qWait(200);
            require(r.transport->takes == 1 && r.transport->handoffs == 1,
                    "No retry past the lease and D");
            require(q.status().state == auth::RequestState::finished, "Q stays finished");
        });
    }
    // TB02, TB05, TB08, TB09 (v), TB13 (a), TB14 (b), TB21, TB22 (b), TB24; 606.1 Q8 and
    // 606.2 precedence pairs X01-X08; X09 (G4 before the password size, T606T1-4); AT1 and
    // AT2, the fail-closed attach (606.4 item 1).
    void refusal_data() { rows(faults); }
    void refusal() {
        QFETCH(int, row);
        scenario([row] {
            const auto &f = faults[row];
            BudgetRig r(options(f));
            r.start_budget(f.registered);
            const auto held = hold(r, f, false);
            const auto g1 = r.policy->acquire();
            if (f.stale)
                r.publish_g2();
            if (f.oversized)
                r.password.assign(1025, 'p');
            auto p = r.peer();
            if (f.ordered)
                success(r.transport->on_io([&] {
                    return r.transport->ingress->mark_ordered(p, {nullptr, [](void *) noexcept {}});
                }),
                        "Peer ordered before admission");
            const auto before = r.instance->inspect();
            refused(r.begin(p, f.at, f.in, f.stale ? g1 : nullptr, f.closed), f.expect, f.name);
            const auto after = r.instance->inspect();
            require(after.associations == before.associations &&
                        after.response.capacity == before.response.capacity,
                    "The refusal reserves nothing");
        });
    }
    // 606.6 condition 2: each refusal row's admitting control. The row's rig and earlier
    // admissions, then its call without faults: admitted, or the later gate of the row's pair.
    void control_data() { rows(faults); }
    void control() {
        QFETCH(int, row);
        scenario([row] {
            const auto &f = faults[row];
            BudgetRig r(options(f));
            r.start_budget();
            const auto held = hold(r, f, true);
            if (f.stale)
                r.publish_g2(); // the twin uses the current pin
            auto twin = r.begin(r.peer(), 1500);
            if (f.live)
                return refused(twin, AuthFailure::busy, "Twin meets the held permit");
            if (f.requests == 1)
                return refused(twin, resource_limit, "Twin meets the request limit");
            (void)ok(std::move(twin), "Twin admitted");
        });
    }
    // TB07 (G4): no registration on a simulated composition that compiles an AUTH route.
    void TB07_missing_producer() {
        scenario([] {
            BudgetRig r;
            r.start_budget(false);
            const auto before = r.instance->inspect();
            refused(r.begin(r.peer(), 1500), AuthFailure::unavailable, "No producer: unavailable");
            require(r.instance->inspect().associations == before.associations,
                    "Nothing reserved without a producer");
        });
    }
    // 606.1 Q5 and the register_budget header: misuse refuses and changes nothing.
    void registration_data() {
        QTest::addColumn<int>("row");
        QTest::newRow("I11a_second") << 0;
        QTest::newRow("I11b_after_start") << 1;
        QTest::newRow("I11e_zero_artifact") << 2;
        QTest::newRow("I11f_off_owner") << 3;
        QTest::newRow("I11e_zero_config") << 4;
        QTest::newRow("I11e_zero_grammar") << 5;
    }
    void registration() {
        QFETCH(int, row);
        scenario([row] {
            BudgetRig r;
            r.at(500);
            if (row == 1) {
                r.start();
                refused(r.auth_host->register_budget(pair), AuthFailure::unavailable,
                        "Registration after start refuses");
                return refused(r.begin(r.peer(), 1500), AuthFailure::unavailable,
                               "Auth stays unavailable");
            }
            if (row == 3)
                refused(r.transport->on_io([&] { return r.auth_host->register_budget(pair); }),
                        AuthFailure::wrong_thread, "Registration off the Qt owner refuses");
            const auth::EdgeIdentity zero[] = {{0, 12, 1}, {11, 0, 1}, {11, 12, 0}};
            if (row == 2 || row > 3)
                refused(r.auth_host->register_budget(zero[row == 2 ? 0 : row - 3]),
                        AuthFailure::unavailable, "A zero id refuses");
            (void)ok(r.auth_host->register_budget(pair), "Valid cold registration");
            if (row == 0)
                refused(r.auth_host->register_budget({21, 22, pair.grammar}),
                        AuthFailure::unavailable, "A second registration refuses");
            r.start();
            (void)r.admit(1500); // the first valid registration stays in force
        });
    }
    // TB06 (b), C:438-440: the Qt owner reads 1500 then 1499: no next stage.
    void TB06b_qt_regression() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            auto q = r.admit(1500);
            q.end_password_work();
            r.at(1499);
            refused(q.try_stage(StageKind::initial_read, bytes("a")),
                    AuthFailure::elapsed_unavailable, "Regressed Qt sample: no next stage");
        });
    }
    // TB16: g2 published at 5000 ends g1's Q unavailable at its 7000 check; a fresh request
    // under g2 with its own simulated anchor (6800) is admitted from the same pair.
    void TB16_reload_data() {
        QTest::addColumn<bool>("fresh");
        QTest::newRow("old_request") << false;
        QTest::newRow("fresh_request") << true;
    }
    void TB16_reload() {
        QFETCH(bool, fresh);
        scenario([fresh] {
            BudgetRig r;
            r.start_budget();
            auto q = r.admit(1500);
            q.end_password_work();
            r.at(5000);
            r.publish_g2();
            if (fresh) { // D 21800: lease min(7000 + 12000, 21800 - 2000) = 19000
                auto fq = r.admit(7000, {.anchor = 6800 * ms});
                return lease_at(r, fq, 18999, true);
            }
            r.at(7000);
            refused(q.try_stage(StageKind::initial_read, bytes("a")), AuthFailure::unavailable,
                    "g1's Q ends unavailable, not disconnected");
        });
    }
    // TB15: the IO owner observes the simulated edge close at 7000 while a job borrow taken at
    // 6200 runs: Q is cancelled with no retry, and the permit stays held until the call
    // returns at 9000.
    void TB15_early_close() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            auto p = r.peer();
            auto q = ok(r.begin(p, 1500), "Q admitted");
            r.at(6200);
            std::optional<auth::AuthJob> job = ok(q.job(), "Job borrow at 6200");
            r.at(7000);
            r.disconnect(p);
            r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            require(q.status().cause == AuthFailure::disconnected, "Q cancelled as disconnected");
            refused(q.try_stage(StageKind::initial_read, bytes("a")), AuthFailure::disconnected,
                    "No later stage");
            require(r.transport->handoffs == 0, "No reply and no retry");
            refused(r.begin(r.peer(), 8000), AuthFailure::busy, "Permit held while the call runs");
            r.at(9000);
            job.reset();
            QTest::qWait(200); // the host's sweep releases the permit (C:329-332)
            (void)ok(r.begin(r.peer(), 9000), "Admitted after the call returned");
        });
    }
    // TB17: stop consumed at 6000 cancels Q; a token issued before it is not admitted (T02).
    void TB17_stop() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            auto q = r.admit(1500);
            auto [token, h] = r.issue(r.peer());
            r.at(6000);
            r.instance->request_stop();
            r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            require(q.status().cause == AuthFailure::stopping, "Q cancelled by the stop");
            refused(r.auth_host->try_begin_auth(std::move(token), h, auth::AuthPurpose::sign_in),
                    AuthFailure::stopping, "No admission after the stop");
        });
    }
    // TB18: a job borrow from 11000 to 60000 outlives pipeline, lease and D: no next stage,
    // and the permit stays held, so another request at 60000 is busy.
    void TB18_native_outlives() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            auto q = r.admit(1500);
            r.at(11000);
            auto job = ok(q.job(), "Job borrow at 11000");
            r.at(60000);
            refused(q.try_stage(StageKind::initial_read, bytes("a")), AuthFailure::expired,
                    "No stage after the deadlines");
            refused(r.begin(r.peer(), 60000, {.anchor = 59000 * ms}), AuthFailure::busy,
                    "Permit held while the borrow lives");
        });
    }
};
QTEST_GUILESS_MAIN(Session012Tests)
#include "budget_tests.moc"
