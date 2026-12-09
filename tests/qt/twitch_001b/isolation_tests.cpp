// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001b (#965) T1: slice-1 isolation (App §2 l.90-107, State l.139-141; examples A16, A18
// and A32; the PR #1189 T1 carry list pins 1, 4 and 6). Intentional red against stub.cpp until
// the implementation. Case table and limits: the T1 README.
#include "app_fixture.hpp"

using namespace twitch_test;

namespace {
// A slice-1 grant callback refused scope_mismatch queues its exchanged access token `app-1` for
// token cleanup (State l.139-141, §7 l.276-279); settle() runs that cleanup flow.
bool slice1_cleanup_of_app1(AppHarness &h) {
    h.auth->register_required_scopes(GrantRole::broadcaster, "c1", ScopeSet{{"chat:read"}});
    const auto state = begin(h, GrantRole::broadcaster);
    h.http.reply(Endpoint::token, 200,
                 json({{"access_token", "\"app-1\""}, {"refresh_token", "\"rt-1\""}}));
    h.http.reply(Endpoint::validate, 200,
                 json({{"client_id", "\"cid-A\""},
                       {"login", "\"caster\""},
                       {"scopes", "[\"bits:read\"]"},
                       {"user_id", "\"u-100\""},
                       {"expires_in", "5011271"}}));
    const bool refused = refused_with(cb(h, state), Refusal::scope_mismatch);
    settle(h);
    return refused;
}
} // namespace

class TwitchAppIsolation : public QObject {
    Q_OBJECT
  private slots:
    // A18 and pin 1 (965.3 obligation 1; App l.90-92) with pin 6's startup retry (l.90-91): no
    // consumer, slot missing; the start() load and its maintain retry after load_failed each read
    // exactly the application, both grant slots and the app-token slot, and no load is added
    // (1 load clean, 2 with one load_failed, over start() and 4 turns).
    void A18_start_load_gains_slot_data() {
        QTest::addColumn<bool>("first_fails");
        QTest::newRow("clean") << false;
        QTest::newRow("load_failed_then_retry") << true;
    }
    void A18_start_load_gains_slot() {
        QFETCH(bool, first_fails);
        int calls = 0;
        AppHarness h(false);
        h.stored_application();
        if (first_fails)
            h.store.load_hook = [&calls]() -> std::optional<LoadFailure> {
                if (calls++ == 0)
                    return LoadFailure::load_failed;
                return std::nullopt;
            };
        h.auth->start();
        settle(h);
        QCOMPARE(h.store.loads, first_fails ? 2 : 1);
        for (int k = 0; k < h.store.loads; ++k)
            QVERIFY(load_set(h, std::size_t(k)) == start_slots);
        QCOMPARE(h.http.seen.size(), 0u);
    }
    // A16 with a consumer (App l.64, l.102): an unreadable app-token slot is `uncertain`, never
    // leased, with zero app-token requests and zero stage calls over start() and 4 turns.
    void A16_unreadable_with_consumer() {
        AppHarness h;
        h.stored_application();
        h.store.unreadable.insert(Slot::app_token);
        h.auth->start();
        settle(h);
        QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
    }
    // Pin 4, A32 (V965C4-4; App l.68-69, l.97-102, l.151-153; State l.139): a slice-1 cleanup of
    // `app-1`, equal to the stored app token (digest matching with g 1 leased, or V2 under V1′), or
    // with the slot unreadable. Its load reads both grant slots and the app-token slot (no other
    // load does); one revoke, byte for byte as with the slot missing; app-token state unchanged.
    void A32_collision_revoke_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("digest_matching") << 0;
        QTest::newRow("digest_mismatched") << 1;
        QTest::newRow("slot_unreadable") << 2;
        QTest::newRow("slot_unreadable_with_consumer") << 3;
    }
    void A32_collision_revoke() {
        QFETCH(int, variant);
        HttpRequest baseline;
        {
            AppHarness b(false);
            b.stored_application();
            b.auth->start();
            QVERIFY(slice1_cleanup_of_app1(b));
            QCOMPARE(b.http.count(Endpoint::revoke), 1);
            baseline = b.http.seen[first_request(b, Endpoint::revoke)].request;
        }
        AppHarness h(variant == 0 || variant == 3);
        h.store.values[Slot::application] =
            application_bytes("cid-A", variant == 1 ? "sec-2" : "sec-1");
        if (variant >= 2)
            h.store.unreadable.insert(Slot::app_token);
        else
            h.stored_app(1, "app-1");
        h.auth->start();
        h.auth->maintain(); // variant 0: V2 validated, healthy g 1; variant 3: `uncertain` (l.64)
        h.http.validate_by_token.erase("app-1");
        const auto state = h.auth->app_token_state();
        if (variant == 0)
            QVERIFY(h.leases(1, "app-1"));
        QVERIFY(slice1_cleanup_of_app1(h));
        QCOMPARE(h.http.count(Endpoint::revoke), 1);
        const auto &revoke = h.http.seen[first_request(h, Endpoint::revoke)];
        QCOMPARE(revoke.request.method, baseline.method);
        QCOMPARE(revoke.request.url, baseline.url);
        QVERIFY(revoke.request.headers == baseline.headers);
        QCOMPARE(revoke.request.form_body, baseline.form_body);
        QCOMPARE(param(revoke.form, "token"), std::optional<std::string>("app-1"));
        QCOMPARE(param(revoke.form, "client_id"), std::optional<std::string>("cid-A"));
        std::size_t loads = 0, cleanup = 0;
        for (const auto &event : h.events) {
            if (event == "http:revoke")
                break;
            if (event == "load")
                cleanup = loads++;
        }
        QVERIFY(load_set(h, cleanup) ==
                (std::vector<Slot>{Slot::broadcaster, Slot::bot, Slot::app_token}));
        int with_slot = 0;
        for (const auto &read : h.store.load_slots)
            with_slot += int(std::ranges::count(read, Slot::app_token));
        QCOMPARE(with_slot, 2); // the start() load and the cleanup load only (l.90-92)
        QCOMPARE(h.auth->app_token_state(), state);
        QVERIFY(h.app.ended_calls.empty());
        QVERIFY(h.app_units().empty());
        if (variant == 0)
            QVERIFY(state == AppTokenState::healthy && h.auth->app_token_current(1) &&
                    h.leases(1, "app-1"));
    }
};

QTEST_GUILESS_MAIN(TwitchAppIsolation)
#include "isolation_tests.moc"
