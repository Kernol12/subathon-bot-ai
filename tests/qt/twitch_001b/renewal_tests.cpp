// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001b (#965) T2: renewal outcomes, the stale-reload waiter, restarts and an ignored
// report (App §§2-3 at b3312e9f with erratum 965.15/965.17; A10 parts, A11-A14, A15's restart,
// A31, A33; T965Q1-3). Intentional red against stub.cpp until the implementation. Case table,
// limits L1-L7 and the sweep: the T2 README.
#include "app_fixture.hpp"

using namespace twitch_test;

namespace {
constexpr std::uint64_t margin_utc = t0 + 200000; // after healthy_g1(h, "400") and margin_due
constexpr std::uint64_t far = 5011271000;         // the lifetime of a renewal_ok token
// An acquisition queued at the first client-credentials request (state §2 Waiting, slice-1
// EX21): it is answered after the running maintain() call, from the state that call left.
struct Waiter {
    QObject ctx;
    bool posted = false;
    std::optional<Outcome<AppTokenLease>> answer;
    void arm(AppHarness &h) {
        h.http.on_exchange = [this, &h](const HttpRequest &r) {
            if (endpoint_of(r.url) == Endpoint::token && !std::exchange(posted, true))
                QMetaObject::invokeMethod(
                    &ctx, [this, &h] { answer = h.auth->acquire_app_token(); },
                    Qt::QueuedConnection);
        };
    }
    bool got(std::uint64_t g, std::string_view token) const {
        const auto *lease = answer ? std::get_if<AppTokenLease>(&*answer) : nullptr;
        return lease && lease->generation == g && text_of(lease->access_token.bytes()) == token;
    }
    bool refused() const { return answer && refused_with(*answer, Refusal::grant_unavailable); }
};
// The first unit entered finds the app-token slot holding `bytes`, or missing (a `stale` unit).
void replace_on_entry(AppHarness &h, bool &done, std::optional<Bytes> bytes) {
    h.store.on_unit_entry = [&h, &done, bytes] {
        if (std::exchange(done, true))
            return;
        if (bytes)
            h.store.values[Slot::app_token] = *bytes;
        else
            h.store.values.erase(Slot::app_token);
    };
}
// The first unit entered sets UTC to `utc`.
void utc_on_entry(AppHarness &h, bool &done, std::uint64_t utc) {
    h.store.on_unit_entry = [&h, &done, utc] {
        if (!std::exchange(done, true))
            h.clock.utc = utc;
    };
}
int tokens_since(const Harness &h, std::size_t from) {
    int n = 0;
    for (auto i = from; i < h.http.seen.size(); ++i)
        n += h.http.seen[i].endpoint == Endpoint::token;
    return n;
}
// A stored `02`@g with token `app-<g>`, validated on the first turn (expiry t0 + 400 s), then
// the margin is due (as healthy_g1 and margin_due for g 1).
void healthy_at(AppHarness &h, int g) {
    h.stored_application();
    h.stored_app(std::uint64_t(g), "app-" + std::to_string(g), "400");
    h.auth->start();
    h.auth->maintain();
    margin_due(h);
}
// A restart: the #965 constructor over the same fakes, with the consumer, then start().
void restart(AppHarness &h) {
    h.auth.reset();
    h.auth = std::make_unique<Authorization>(h.http, h.clock, h.states, h.store, h.authority,
                                             h.observer, h.audit, h.app,
                                             SignInAvailability::unavailable_until_live_check);
    h.auth->register_app_token_consumer("c-app");
    h.auth->start();
}
bool submit_admitted(AppHarness &h, std::string_view secret) {
    h.http.reply(Endpoint::token, 200, json({{"access_token", "\"probe-1\""}}));
    h.http.validate_by_token["probe-1"] = HttpResponse{200, {}, app_body()};
    return std::holds_alternative<ApplicationGuidance>(
        h.auth->submit_application(binding(), "cid-A", bytes_of(secret), context()));
}
} // namespace

class TwitchAppRenewal : public QObject {
    Q_OBJECT
  private slots:
    // A11 (965.3 N2; C965-1; L5): every renewal unit is `rolled_back` (or `not_started`): the
    // candidate is erased (each turn writes a new one at 2, never re-staged), nothing is held (a
    // same-pair submission in the first turn is admitted), g 1 stays leased, zero revokes; with
    // the margin still due and each attempt failing recoverably, every turn sends exactly one
    // renewal client-credentials request (the probe is outside the turns). Once g 1's expiry
    // passes, app_token_current(1) is false.
    void A11_recoverable_unit_data() {
        QTest::addColumn<int>("result");
        QTest::newRow("rolled_back") << int(StageResult::rolled_back);
        QTest::newRow("not_started") << int(StageResult::not_started);
    }
    void A11_recoverable_unit() {
        QFETCH(int, result);
        AppHarness h;
        healthy_g1(h, "400");
        margin_due(h);
        for (const std::string token : {"app-2", "app-3", "app-4"}) {
            h.renewal_ok(token);
            h.store.stage_script.push_back({StageResult(result)});
            const auto from = h.http.seen.size();
            h.auth->maintain();
            QCOMPARE(tokens_since(h, from), 1);
            QCOMPARE(h.app_units().back()->writes[0].second,
                     app_bytes(2, d1_hex, token, margin_utc + far));
            QVERIFY(h.leases(1, "app-1") && h.auth->app_token_current(1));
            if (token == "app-2")
                QVERIFY(submit_admitted(h, "sec-1"));
        }
        QCOMPARE(h.app_units().size(), 3u);
        QVERIFY(h.app.ended_calls.empty());
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        h.clock.utc = t0 + 400000; // g 1's confirmed expiry
        QVERIFY(!h.auth->app_token_current(1));
    }
    // A14 (App §3 steps 1-2, l.131-132, l.147-148): a failed renewal stages nothing; one
    // client-credentials request, plus a validate only when step 1 admitted a token; g 1 stays
    // leased with no ended; the next turn retries. Step 1 fails by a 401, by either
    // TransportFailure value ("anything else fails the renewal") or by a 4097-byte token.
    void A14_failed_renewal_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("client_credentials_401") << 0;
        QTest::newRow("not_sent") << 1;
        QTest::newRow("token_4097_bytes") << 2;
        QTest::newRow("validate_cid_B") << 3;
        QTest::newRow("outcome_unknown") << 4;
    }
    void A14_failed_renewal() {
        QFETCH(int, variant);
        AppHarness h;
        healthy_g1(h, "400");
        margin_due(h);
        if (variant == 0)
            h.http.reply(Endpoint::token, 401, "{}");
        else if (variant == 1)
            h.http.fail(Endpoint::token, TransportFailure::not_sent);
        else if (variant == 4)
            h.http.fail(Endpoint::token, TransportFailure::outcome_unknown);
        else
            h.renewal_ok(variant == 2 ? std::string(4097, 'a') : "app-2");
        if (variant == 3)
            h.http.validate_by_token["app-2"].body = body_with("client_id", "\"cid-B\"");
        const auto from = h.http.seen.size();
        h.auth->maintain();
        QCOMPARE(tokens_since(h, from), 1);
        QCOMPARE(h.http.seen.size() - from, variant == 3 ? 2u : 1u);
        QVERIFY(h.store.staged.empty());
        QVERIFY(h.leases(1, "app-1") && h.auth->app_token_current(1));
        QVERIFY(h.app.ended_calls.empty());
        h.renewal_ok("app-3");
        h.auth->maintain();
        QCOMPARE(tokens_since(h, from), 2);
    }
    // A12, A31 and the pin 3 waiter row (App l.84-89 as erratum 965.15, l.144; State l.60-61):
    // g's margin renewal is `stale`, and an acquisition queued during it is answered after that
    // maintain() call. Postimage `02`@2 at or below watermark 3 (uncertain), `02`@2 with a
    // mismatched digest or missing (absent): ended(g), zero validates of the postimage, the waiter
    // and a later call get grant_unavailable, one client-credentials request that turn; the next
    // turn's renewal, guarded at that postimage, writes max(stored, watermark) + 1 (T965Q1-3: 4,
    // not stored + 1 = 3) and is leased. A usable `02`@5 above watermark 1 is validated in that
    // turn and the waiter gets 5, as L P2's fresh acquisition.
    void STALE_postimage_data() {
        QTest::addColumn<int>("g");         // the leased generation, token `app-<g>`
        QTest::addColumn<int>("post");      // the postimage's generation; 0 = missing
        QTest::addColumn<bool>("matching"); // the postimage carries the current digest D1
        QTest::addColumn<int>("state");     // AppTokenState after the turn
        QTest::addColumn<int>("next");      // the next renewal's generation; 0 = none
        const auto row = [](const char *name, int g, int post, bool matching, AppTokenState s,
                            int next) {
            QTest::newRow(name) << g << post << matching << int(s) << next;
        };
        row("A12_at_or_below_watermark", 3, 2, true, AppTokenState::uncertain, 4);
        row("A12_mismatched_digest", 3, 2, false, AppTokenState::absent, 4);
        row("A31_missing", 1, 0, true, AppTokenState::absent, 2);
        row("P3_usable_above_watermark", 1, 5, true, AppTokenState::healthy, 0);
    }
    void STALE_postimage() {
        QFETCH(int, g);
        QFETCH(int, post);
        QFETCH(bool, matching);
        QFETCH(int, state);
        QFETCH(int, next);
        bool replaced = false;
        Waiter waiter;
        AppHarness h;
        healthy_at(h, g);
        std::optional<Bytes> image;
        if (post)
            image = app_bytes(std::uint64_t(post), matching ? d1_hex : d1p_hex, "app-x");
        h.http.validate_by_token["app-x"] = HttpResponse{200, {}, app_body()};
        h.renewal_ok("app-c"); // the candidate, erased on `stale`
        replace_on_entry(h, replaced, image);
        waiter.arm(h);
        const auto from = h.http.seen.size();
        h.auth->maintain();
        QCoreApplication::processEvents();
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.store.staged[0].outcome.result, StageResult::stale);
        QCOMPARE(h.app.ended_calls, Gens{std::uint64_t(g)});
        QCOMPARE(tokens_since(h, from), 1);
        QCOMPARE(validations(h, "app-x"), next ? 0 : 1);
        QCOMPARE(int(h.auth->app_token_state()), state);
        if (!next) {
            QVERIFY(waiter.got(5, "app-x") && h.leases(5, "app-x"));
            QVERIFY(h.auth->app_token_current(5));
            return;
        }
        QVERIFY(waiter.refused());
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        h.renewal_ok("app-n");
        h.auth->maintain();
        QCOMPARE(tokens_since(h, from), 2);
        const auto units = h.app_units();
        QCOMPARE(units.size(), 2u);
        QCOMPARE(units[1]->outcome.result, StageResult::committed);
        QVERIFY(guards_of(*units[1]) ==
                (Guards{{Slot::application, v1}, {Slot::app_token, image}}));
        QCOMPARE(units[1]->writes[0].second,
                 app_bytes(std::uint64_t(next), d1_hex, "app-n", margin_utc + far));
        QCOMPARE(h.auth->app_token_state(), AppTokenState::healthy);
        QVERIFY(h.leases(std::uint64_t(next), "app-n"));
        QVERIFY(h.auth->app_token_current(std::uint64_t(next)));
        QCOMPARE(h.app.ended_calls, Gens{std::uint64_t(g)});
    }
    // A12's reload cells, one per LoadFailure value: the reload after `stale` fails: ended(3),
    // uncertain, the waiter and a later call get grant_unavailable.
    // - load_failed (App l.144): slice-1 admission is unaffected (begin_authorization returns a
    //   URL); the next turn retries exactly one reload, of the application and app-token slots
    //   only (not slice-1's start load).
    // - writer_unavailable, writer_terminal (State l.79, l.132-134; App l.145): store-unavailable,
    //   so later turns add zero loads, stages and provider requests, and leases still refuse.
    //   Slice-1 callbacks and management calls refuse `store_failed` (State l.133, l.250 step 3)
    //   and guidance reports the store unavailable (C333-UNLOADED (1)); disconnect refuses too,
    //   with no audit fact and zero loads, stages or requests (State l.133-134, l.143-144, l.151,
    //   l.250-251).
    void A12_reload_load_failed_data() {
        QTest::addColumn<int>("failure");
        QTest::newRow("load_failed") << int(LoadFailure::load_failed);
        QTest::newRow("writer_unavailable") << int(LoadFailure::writer_unavailable);
        QTest::newRow("writer_terminal") << int(LoadFailure::writer_terminal);
    }
    void A12_reload_load_failed() {
        QFETCH(int, failure);
        const auto reload = LoadFailure(failure);
        bool replaced = false, failed = false;
        Waiter waiter;
        AppHarness h;
        healthy_at(h, 3);
        h.renewal_ok("app-c");
        replace_on_entry(h, replaced, app_bytes(2, d1_hex, "app-x"));
        h.store.load_hook = [&replaced, &failed, reload]() -> std::optional<LoadFailure> {
            if (replaced && !std::exchange(failed, true))
                return reload;
            return std::nullopt;
        };
        waiter.arm(h);
        h.auth->maintain();
        QCoreApplication::processEvents();
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.store.staged[0].outcome.result, StageResult::stale);
        QVERIFY(failed);
        QCOMPARE(h.app.ended_calls, Gens{3});
        QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
        QVERIFY(waiter.refused());
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        if (reload != LoadFailure::load_failed) { // store-unavailable: no reload, retry or request
            const auto loads = h.store.loads;
            const auto stages = h.store.staged.size(), requests = h.http.seen.size();
            settle(h);
            QCOMPARE(h.store.loads, loads);
            QCOMPARE(h.store.staged.size(), stages);
            QCOMPARE(h.http.seen.size(), requests);
            QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                             AuthorizationIntent::link, context()),
                                 Refusal::store_failed));
            QVERIFY(refused_with(cb(h, "s-none"), Refusal::store_failed));
            QVERIFY(refused_with(
                h.auth->submit_application(binding(), "cid-A", bytes_of("sec-9"), context()),
                Refusal::store_failed));
            QVERIFY(!h.auth->guidance(context()).store_available);
            QVERIFY(refused_with(h.auth->disconnect(binding(), GrantRole::broadcaster),
                                 Refusal::store_failed));
            QVERIFY(h.audit.facts.empty());
            QCOMPARE(h.store.loads, loads);
            QCOMPARE(h.store.staged.size(), stages);
            QCOMPARE(h.http.seen.size(), requests);
            QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
            return;
        }
        QVERIFY(!begin(h, GrantRole::broadcaster).empty());
        const auto loads = h.store.loads;
        h.auth->maintain();
        QCOMPARE(h.store.loads, loads + 1);
        QVERIFY(load_set(h, std::size_t(loads)) ==
                (std::vector<Slot>{Slot::application, Slot::app_token}));
    }
    // A13 (V333-16; App l.145; V965C2-2, V965C5-3): the renewal unit after `from` ends
    // writer_terminal (its write landed or not) or writer_unavailable: store-unavailable, ended
    // only for a leasable g, zero further loads, stages or requests. A restart (no watermark)
    // classifies the slot as loaded: a matching `02`, also `02`@2 behind the lost watermark 3, is
    // validated before any lease with zero client-credentials requests; a mismatched `02`@2 or a
    // missing slot is renewed with zero validates of it, writing stored + 1 (3, or 1).
    // Before the restart, slice-1 callbacks and management calls refuse `store_failed` (State
    // l.133, l.250 step 3) and guidance reports the store unavailable (C333-UNLOADED (1));
    // disconnect refuses too, a g 1 leasable at the failure leaves the app token uncertain, and
    // there is no audit fact and zero loads, stages or requests (State l.133-134, l.143-144, l.151,
    // l.250-251).
    void A13_terminal_then_restart_data() {
        QTest::addColumn<int>(
            "from"); // 0: g 1; 1: after A12; 2: after A12 mismatched; 3: after A31
        QTest::addColumn<int>("result");
        QTest::addColumn<bool>("lands");
        const char *names[] = {"leased_g1", "after_A12", "after_A12_mismatched", "after_A31"};
        for (int from = 0; from < 4; ++from) {
            const auto terminal = int(StageResult::writer_terminal);
            QTest::addRow("%s_terminal", names[from]) << from << terminal << false;
            QTest::addRow("%s_terminal_landed", names[from]) << from << terminal << true;
            QTest::addRow("%s_unavailable", names[from])
                << from << int(StageResult::writer_unavailable) << false;
        }
    }
    void A13_terminal_then_restart() {
        QFETCH(int, from);
        QFETCH(int, result);
        QFETCH(bool, lands);
        bool replaced = false;
        AppHarness h;
        const int g = from == 1 || from == 2 ? 3 : 1;
        healthy_at(h, g);
        h.http.validate_by_token["app-x"] = HttpResponse{200, {}, app_body()};
        if (from) { // the `stale` renewal of A12 or A31 first; the unit under test is next turn's
            std::optional<Bytes> image;
            if (from < 3)
                image = app_bytes(2, from == 1 ? d1_hex : d1p_hex, "app-x");
            h.renewal_ok("app-c");
            replace_on_entry(h, replaced, image);
            h.auth->maintain();
        }
        const std::string token = g == 1 ? "app-2" : "app-4";
        h.renewal_ok(token);
        h.store.stage_script.push_back({StageResult(result), lands});
        h.auth->maintain();
        QCOMPARE(h.app_units().size(), from ? 2u : 1u);
        QCOMPARE(h.app_units().back()->outcome.result, StageResult(result));
        QCOMPARE(h.app.ended_calls, Gens{std::uint64_t(g)});
        const auto loads = h.store.loads;
        const auto stages = h.store.staged.size(), requests = h.http.seen.size();
        settle(h);
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.store.staged.size(), stages);
        QCOMPARE(h.http.seen.size(), requests);
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context()),
                             Refusal::store_failed));
        QVERIFY(refused_with(cb(h, "s-none"), Refusal::store_failed));
        QVERIFY(refused_with(
            h.auth->submit_application(binding(), "cid-A", bytes_of("sec-9"), context()),
            Refusal::store_failed));
        QVERIFY(!h.auth->guidance(context()).store_available);
        QVERIFY(refused_with(h.auth->disconnect(binding(), GrantRole::broadcaster),
                             Refusal::store_failed));
        if (from == 0) // g 1 was leasable at the failure (State l.133)
            QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
        QVERIFY(h.audit.facts.empty());
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.store.staged.size(), stages);
        QCOMPARE(h.http.seen.size(), requests);
        std::optional<Bytes> disk;
        if (h.store.values.contains(Slot::app_token))
            disk = h.store.values.at(Slot::app_token);
        restart(h);
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        h.renewal_ok("app-r");
        const auto at = h.http.seen.size();
        h.auth->maintain();
        if (!lands && from >= 2) {
            const std::uint64_t written = from == 2 ? 3 : 1;
            QCOMPARE(validations_of(h, at, "app-x"), 0);
            QCOMPARE(h.app_units().size(), 3u);
            QVERIFY(guards_of(*h.app_units()[2]) ==
                    (Guards{{Slot::application, v1}, {Slot::app_token, disk}}));
            QCOMPARE(h.app_units()[2]->writes[0].second,
                     app_bytes(written, d1_hex, "app-r", margin_utc + far));
            QVERIFY(h.leases(written, "app-r"));
            return;
        }
        const std::uint64_t k = lands ? (g == 1 ? 2 : 4) : (from == 0 ? 1 : 2);
        const std::string held = lands ? token : from == 0 ? "app-1" : "app-x";
        QCOMPARE(validations_of(h, at, held), 1);
        QCOMPARE(tokens_since(h, at), 0);
        QCOMPARE(h.auth->app_token_state(), AppTokenState::healthy);
        QVERIFY(h.leases(k, held));
    }
    // A12/A13 with leasable slice-1 grants (State l.133; App l.145 'every leasable owner'): an
    // app-token writer failure, at the renewal unit or at its `stale` reload, ends broadcaster g 1
    // and bot g 1, which become `uncertain` and are no longer current.
    void A12_A13_slice1_grant_ended_data() {
        QTest::addColumn<bool>("reload");
        QTest::addColumn<int>("result");
        QTest::newRow("stage_terminal") << false << int(StageResult::writer_terminal);
        QTest::newRow("stage_unavailable") << false << int(StageResult::writer_unavailable);
        QTest::newRow("reload_terminal") << true << int(LoadFailure::writer_terminal);
        QTest::newRow("reload_unavailable") << true << int(LoadFailure::writer_unavailable);
    }
    void A12_A13_slice1_grant_ended() {
        QFETCH(bool, reload);
        QFETCH(int, result);
        bool replaced = false, failed = false;
        AppHarness h;
        h.stored_application();
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        h.start_healthy(Slot::bot, bot_u200);
        h.stored_app(reload ? 3 : 1, reload ? "app-3" : "app-1", "400");
        h.auth->start();
        h.auth->maintain();
        margin_due(h);
        QVERIFY(h.auth->lease_current(GrantRole::broadcaster, 1));
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        QVERIFY(h.observer.ended_calls.empty());
        h.renewal_ok("app-c");
        if (reload) {
            replace_on_entry(h, replaced, app_bytes(2, d1_hex, "app-x"));
            const auto failure = LoadFailure(result);
            h.store.load_hook = [&replaced, &failed, failure]() -> std::optional<LoadFailure> {
                if (replaced && !std::exchange(failed, true))
                    return failure;
                return std::nullopt;
            };
        } else {
            h.store.stage_script.push_back({StageResult(result), false});
        }
        h.auth->maintain();
        QVERIFY(!reload || failed);
        QCOMPARE(h.app.ended_calls, Gens{reload ? 3u : 1u});
        QVERIFY(ended(h, 1, GrantRole::broadcaster));
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::uncertain);
        QVERIFY(!h.auth->lease_current(GrantRole::broadcaster, 1));
        QVERIFY(ended(h, 1, GrantRole::bot));
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        h.authority.sessions["S1"].active = false; // the pre-check first (State l.152, l.285)
        QVERIFY(
            refused_with(h.auth->disconnect(binding(), GrantRole::broadcaster), Refusal::denied));
    }
    // A10 timing cell (L3): g 1's confirmed expiry passes 1000 ms after its margin renewal starts
    // and g 2 commits 2000 ms after: app_token_current(1) is false afterwards, exactly one
    // ended(1) by the time g 2 is installed (its order against the writer is L3, not asserted),
    // healthy g 2, and the queued acquisition gets 2.
    void A10_expiry_during_renewal() {
        bool entered = false;
        Waiter waiter;
        AppHarness h;
        healthy_g1(h, "400");
        h.clock.utc = t0 + 399000;
        h.renewal_ok("app-2");
        waiter.arm(h);
        const auto queue = h.http.on_exchange;
        h.http.on_exchange = [&h, queue](const HttpRequest &r) {
            if (endpoint_of(r.url) == Endpoint::token)
                h.clock.utc = t0 + 400000;
            queue(r);
        };
        utc_on_entry(h, entered, t0 + 401000);
        h.auth->maintain();
        QCoreApplication::processEvents();
        QCOMPARE(h.app_units().size(), 1u);
        QCOMPARE(h.app_units()[0]->writes[0].second,
                 app_bytes(2, d1_hex, "app-2", t0 + 400000 + far));
        QCOMPARE(h.app.ended_calls, Gens{1});
        QVERIFY(!h.auth->app_token_current(1));
        QCOMPARE(h.auth->app_token_state(), AppTokenState::healthy);
        QVERIFY(waiter.got(2, "app-2") && h.auth->app_token_current(2));
    }
    // A10, g + 1's expiry passes before `committed` (L2 fixes only these): g 2 commits with UTC at
    // its confirmed expiry; ended(1) exactly once; the queued acquisition and a later one get
    // grant_unavailable; the next renewal writes 3. ended(2) and the watermark are not asserted.
    void A10_successor_expired_at_commit() {
        bool entered = false;
        Waiter waiter;
        AppHarness h;
        healthy_g1(h, "400");
        margin_due(h);
        h.renewal_ok("app-2", "1"); // g 2's confirmed expiry: receipt + 1000 ms
        waiter.arm(h);
        utc_on_entry(h, entered, margin_utc + 1000);
        h.auth->maintain();
        QCoreApplication::processEvents();
        QCOMPARE(h.app_units().size(), 1u);
        QCOMPARE(h.app_units()[0]->outcome.result, StageResult::committed);
        QCOMPARE(int(std::ranges::count(h.app.ended_calls, std::uint64_t{1})), 1);
        QVERIFY(waiter.refused());
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        QVERIFY(!h.auth->app_token_current(2));
        h.renewal_ok("app-3");
        turns_until(h, [&h] { return h.app_units().size() >= 2; });
        QCOMPARE(h.app_units().size(), 2u);
        QCOMPARE(h.app_units()[1]->writes[0].second,
                 app_bytes(3, d1_hex, "app-3", margin_utc + 1000 + far));
    }
    // A15's restart cell (965.2 C2; App l.154-156): after the committed change to sec-2 and before
    // any renewal, a restart loads V1′ beside V2: app-1 is never validated or leased; that first
    // turn's renewal (with sec-2) fails here, so no usable token exists.
    void A15_restart_before_renewal() {
        AppHarness h;
        healthy_g1(h);
        QVERIFY(submit_admitted(h, "sec-2"));
        QCOMPARE(h.store.values.at(Slot::app_token), from_hex(v2_hex));
        restart(h);
        const auto at = h.http.seen.size();
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        h.auth->maintain();
        QCOMPARE(client_credentials(h, "cid-A", "sec-2"), 2); // the probe, then the renewal
        QCOMPARE(validations_of(h, at, "app-1"), 0);
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        QVERIFY(!h.auth->app_token_current(1));
    }
    // A33 (App l.74-75; L4 fixes only the request counts): the report of g 1 comes after its
    // expiry passed, or with UTC lost, before any cutoff check: the next turn sends exactly the
    // requests of the same run without the report (no validate, no renewal from it); that
    // turn's cutoff ends 1 once and leaves uncertain (the expiry renewal fails: not_sent).
    void A33_report_after_cutoff_data() {
        QTest::addColumn<bool>("utc_lost");
        QTest::newRow("expiry_passed") << false;
        QTest::newRow("utc_lost") << true;
    }
    void A33_report_after_cutoff() {
        QFETCH(bool, utc_lost);
        std::vector<HttpRequest> runs[2];
        for (int report = 0; report < 2; ++report) {
            AppHarness h;
            healthy_g1(h, "400");
            if (utc_lost)
                h.clock.utc.reset();
            else
                h.clock.utc = t0 + 400000;
            const auto at = h.http.seen.size();
            if (report)
                h.auth->report_app_token_rejected(1);
            h.auth->maintain();
            QCOMPARE(h.app.ended_calls, Gens{1});
            QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
            for (auto i = at; i < h.http.seen.size(); ++i)
                runs[report].push_back(h.http.seen[i].request);
        }
        QCOMPARE(runs[1].size(), runs[0].size());
        for (std::size_t i = 0; i < runs[0].size(); ++i) {
            QCOMPARE(runs[1][i].method, runs[0][i].method);
            QCOMPARE(runs[1][i].url, runs[0][i].url);
            QVERIFY(runs[1][i].headers == runs[0][i].headers);
            QCOMPARE(runs[1][i].form_body, runs[0][i].form_body);
        }
    }
};

QTEST_GUILESS_MAIN(TwitchAppRenewal)
#include "renewal_tests.moc"
