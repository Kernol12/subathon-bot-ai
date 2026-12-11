// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606) tests stage T1: the bundled-edge AUTH-route transport budget, host and
// unit rows of build/evidence case-table-v3 over auth-route-transport-budget-v1.md (TB) §8 and
// advisor rulings 606.1/606.2. Defaults (TB l.243-253): A 1000 by a positive read, admission
// at 1500, E 15000, no R or H before D; so D = T = 16000, lease 13500, pipeline 11500. Every
// first-read observation, consumer and password is simulated and synthetic.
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
};
const Unit units[] = {
    {"I01_registered_pair", nullptr},
    {"I02_base_template", [](sp::Facts &f) { f.edge_config = base_template; }},
    {"I03_foreign_artifact", [](sp::Facts &f) { f.edge_artifact = 99; }},
    {"I04_direct_tls", [](sp::Facts &f) { f.mode = sp::Facts::Mode::direct_tls; }},
    {"I05_direct_plain", [](sp::Facts &f) { f.mode = sp::Facts::Mode::direct_plain; }},
    {"I06_unspecified", [](sp::Facts &f) { f.mode = sp::Facts::Mode::unspecified; }},
    {"I07_foreign_grammar", [](sp::Facts &f) { f.forwarding_grammar = 2; }},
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
};
const Inputs r9000{.request_ms = 8000}, r6000{.request_ms = 5000};
const Inputs h9000{.request_ms = 10000, .exposed = 9000 * ms};
const Deadline deadlines[] = {
    {"TB01_lease_13499", 1500, {}, true, 13499, true},
    {"TB01_lease_13500", 1500, {}, true, 13500, false},
    {"TB01_pipeline_11499", 1500, {}, false, 11499, true},
    {"TB01_pipeline_11500", 1500, {}, false, 11500, false},
    {"TB03_handoff_12500", 1500, {}, true, 12500, true},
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
};

// Refusal rows: `controls` admissions with default inputs at 1500 come first (they show the
// rig admits), then ONE call with the row's faults refuses with the whole token and reserves
// nothing. Rows without an X name carry exactly one invalid input.
struct Fault {
    const char *name;
    Inputs in{};
    std::uint64_t at = 1500;
    AuthFailure expect = AuthFailure::unavailable;
    int controls = 1;
    bool live = false; // controls keep their password work, so the permit stays held
    bool ordered = false, closed = false, stale = false, oversized = false;
    std::uint64_t requests = 32;
};
const Inputs buffered{.buffered = true}, short_r{.request_ms = 2500};
const Fault faults[] = {
    {"TB02_buffered_successor", buffered},
    {"TB24_no_observation", {.attach = false}},
    {"TB08_foreign_listener", {.foreign = 1}},
    {"TB08_foreign_connection", {.foreign = 2}},
    {"TB08_foreign_sequence", {.foreign = 3}},
    {"TB05_overflow", {.anchor = u64_max - 10000 * ms, .request_ms = 5000}},
    {"TB09v_not_current", {}, 1500, AuthFailure::unavailable, 1, false, false, false, true},
    {"TB13a_equality", {}, 14000, AuthFailure::expired},
    {"TB14b_short_request", short_r, 1500, AuthFailure::expired},
    {"TB22b_shipped_4000", r6000, 4000, AuthFailure::expired},
    {"TB21_closed_before", {}, 1500, AuthFailure::disconnected, 1, false, false, true},
    {"X01_unknown_then_sample", {.buffered = true, .no_sample = true}},
    {"X02_sample_then_margin",
     {.request_ms = 2500, .no_sample = true},
     1500,
     AuthFailure::elapsed_unavailable},
    {"X03_ordered_then_unknown", buffered, 1500, AuthFailure::ordered_peer, 1, false, true},
    {"X05_unknown_then_busy", buffered, 1500, AuthFailure::unavailable, 1, true},
    {"X06_margin_then_busy", short_r, 1500, AuthFailure::expired, 1, true},
    {"X07_unknown_then_limit", buffered, 1500, AuthFailure::unavailable, 1, false, false, false,
     false, false, 1},
    {"X08_password_then_unknown", buffered, 1500, AuthFailure::resource_limit, 1, false, false,
     false, false, true},
    {"X08_password_then_sample",
     {.no_sample = true},
     1500,
     AuthFailure::resource_limit,
     1,
     false,
     false,
     false,
     false,
     true},
    {"X08_password_then_margin", short_r, 1500, AuthFailure::resource_limit, 1, false, false, false,
     false, true},
};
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
    // TB §2-§3, TB09 (i)-(iv) (606.1 Q4): the registered pair gives D = A + E; each foreign
    // identity or mode gives unknown, after the same call with valid input gave 16000.
    void identity_data() { rows(units); }
    void identity() {
        QFETCH(int, row);
        scenario([row] {
            const auth::FirstRead read{1, 1, 7, 1000 * ms, 16000 * ms, std::nullopt};
            require(auth::edge_deadline(pair, pinned(facts()), read) == 16000 * ms,
                    "Registered pair: D = A + 15000");
            if (!units[row].mutate)
                return;
            auto f = facts();
            units[row].mutate(f);
            require(!auth::edge_deadline(pair, pinned(f), read), units[row].name);
        });
    }
    // TB01, TB03, TB06 (a), TB12, TB13 (b), TB14 (a), TB20, TB22 (a), TB23 (a).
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
            q.end_password_work();
            auto end = std::make_shared<std::optional<auth::AuthResult<host::Admitted>>>();
            r.consumer->during = [&r, t = d.t] { r.at(t); };
            r.consumer->done = [end](auth::AuthCompletion &c) {
                *end = c.finish_auth(auth::ReplyKind::refusal, reply("no"));
            };
            (void)ok(q.try_stage(StageKind::initial_read, bytes("a")), "Stage at admission");
            if (d.inside) {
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
        });
    }
    // TB02, TB05, TB08, TB09 (v), TB13 (a), TB14 (b), TB21, TB22 (b), TB24; 606.1 Q8 and
    // 606.2 precedence pairs X01-X08.
    void refusal_data() { rows(faults); }
    void refusal() {
        QFETCH(int, row);
        scenario([row] {
            const auto &f = faults[row];
            BudgetRig r([&f](host::Options &o) {
                o.auth.requests = f.requests;
                if (f.ordered)
                    o.ordered_close = host::CloseFrame{4500, "miss"};
            });
            r.start_budget();
            std::vector<auth::AuthRequestHandle> controls;
            for (int i = 0; i < f.controls; ++i) {
                controls.push_back(r.admit(1500));
                if (!f.live)
                    controls.back().end_password_work();
            }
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
        QTest::newRow("I11e_zero_id") << 2;
        QTest::newRow("I11f_off_owner") << 3;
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
            if (row == 2)
                refused(r.auth_host->register_budget({0, pair.config, pair.grammar}),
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
            if (fresh)
                return (void)r.admit(7000, {.anchor = 6800 * ms});
            r.at(7000);
            refused(q.try_stage(StageKind::initial_read, bytes("a")), AuthFailure::unavailable,
                    "g1's Q ends unavailable, not disconnected");
        });
    }
    // TB15: the IO owner observes the simulated edge close at 7000: Q is cancelled, no retry.
    void TB15_early_close() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            auto p = r.peer();
            auto q = ok(r.begin(p, 1500), "Q admitted");
            r.at(7000);
            r.disconnect(p);
            r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            require(q.status().cause == AuthFailure::disconnected, "Q cancelled as disconnected");
            refused(q.try_stage(StageKind::initial_read, bytes("a")), AuthFailure::disconnected,
                    "No later stage");
        });
    }
    // TB17: stop consumed at 6000 cancels Q.
    void TB17_stop() {
        scenario([] {
            BudgetRig r;
            r.start_budget();
            auto q = r.admit(1500);
            r.at(6000);
            r.instance->request_stop();
            r.wait([&] { return q.status().state == auth::RequestState::ended; }, "Q ends");
            require(q.status().cause == AuthFailure::stopping, "Q cancelled by the stop");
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
