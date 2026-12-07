// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001b (#965) T1: the app-token consumer gate, classifier, leasing and renewal (App §§1-3;
// A1-A9, A10 parts, A15, A34; PR #1189 T1 carry-list pins 1-3, 5-10). Intentional red against
// stub.cpp until the implementation. Case table, T1/T2 split and limits: the T1 README.
#include "app_fixture.hpp"

using namespace twitch_test;

namespace {
// An acquisition queued at the first client-credentials request (state §2 Waiting: calls are
// queued, so it is answered after the running flow).
struct Waiter {
    QObject ctx;
    bool posted = false;
    std::optional<Outcome<AppTokenLease>> answer;
    void arm(AppHarness &h, std::function<void()> also = {}) {
        h.http.on_exchange = [this, &h, also](const HttpRequest &r) {
            if (endpoint_of(r.url) != Endpoint::token || std::exchange(posted, true))
                return;
            if (also)
                also();
            QMetaObject::invokeMethod(
                &ctx, [this, &h] { answer = h.auth->acquire_app_token(); }, Qt::QueuedConnection);
        };
    }
    bool got(std::uint64_t g, std::string_view token) const {
        const auto *lease = answer ? std::get_if<AppTokenLease>(&*answer) : nullptr;
        return lease && lease->generation == g && text_of(lease->access_token.bytes()) == token;
    }
};
// The first unit entered finds the app-token slot replaced by `bytes` (a `stale` renewal).
void replace_on_entry(AppHarness &h, bool &done, Bytes bytes) {
    h.store.on_unit_entry = [&h, &done, bytes] {
        if (!std::exchange(done, true))
            h.store.values[Slot::app_token] = bytes;
    };
}
// The first unit entered finds UTC unknown (lost after the renewal's step-2 validate).
void lose_utc_on_entry(AppHarness &h, bool &done) {
    h.store.on_unit_entry = [&h, &done] {
        if (!std::exchange(done, true))
            h.clock.utc.reset();
    };
}
} // namespace

class TwitchAppLifecycle : public QObject {
    Q_OBJECT
  private slots:
    // A7 (pin 1, 965.3 N1; pin 6 l.39-41): without a consumer, slot missing or holding a usable
    // `02`: zero requests and stage calls over start() and 4 turns; acquire grant_unavailable.
    void A07_no_consumer_data() {
        QTest::addColumn<bool>("stored");
        QTest::newRow("slot_missing") << false;
        QTest::newRow("v2_stored") << true;
    }
    void A07_no_consumer() {
        QFETCH(bool, stored);
        AppHarness h(false);
        h.stored_application();
        if (stored)
            h.stored_app(1, "app-1");
        h.auth->start();
        settle(h);
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(h.app.ended_calls.empty());
    }
    // A8 (App l.55-61, §3; pins 1 and 10): registering makes no I/O; the next turn classifies the
    // missing slot and renews in that turn, adding no load: one service unit guarded at V1 and
    // missing, writing g 1 with digest D1; healthy g 1.
    void A08_registration_then_one_turn() {
        AppHarness h(false);
        h.stored_application();
        h.auth->start();
        settle(h);
        const int loads = h.store.loads;
        h.auth->register_app_token_consumer("c-app");
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.http.seen.size(), 0u);
        h.renewal_ok("app-1");
        h.auth->maintain();
        QCOMPARE(client_credentials(h, "cid-A", "sec-1"), 1);
        QCOMPARE(validations(h, "app-1"), 1);
        QCOMPARE(h.http.seen.size(), 2u);
        QCOMPARE(h.store.loads, loads);
        const auto units = h.app_units();
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(units.size(), 1u);
        QVERIFY(guards_of(*units[0]) == (Guards{{Slot::application, v1}, {Slot::app_token, {}}}));
        QCOMPARE(units[0]->writes.size(), 1u);
        QCOMPARE(units[0]->writes[0].second, app_bytes(1, d1_hex, "app-1", t0 + 5011271000));
        QVERIFY(!units[0]->authority); // a service unit (§3 step 3)
        QCOMPARE(h.auth->app_token_state(), AppTokenState::healthy);
        QVERIFY(h.leases(1, "app-1"));
        QVERIFY(h.auth->app_token_current(1));
    }
    // A9 (965.2 C2; pin 10; fixture note: receipt 1795296400000 + 3600 s gives V14's expiry): V2
    // beside V1′ gets zero validates; the first maintain after start() renews with sec-2, guarded
    // at V1′ and V2, writing V14.
    void A09_mismatched_digest() {
        AppHarness h;
        h.store.values[Slot::application] = application_bytes("cid-A", "sec-2");
        h.stored_app(1, "app-1");
        h.auth->start();
        h.clock.utc = 1795296400000;
        h.renewal_ok("app-2", "3600");
        h.auth->maintain();
        QCOMPARE(validations(h, "app-1"), 0);
        QCOMPARE(client_credentials(h, "cid-A", "sec-2"), 1);
        QCOMPARE(h.http.count(Endpoint::token), 1);
        const auto units = h.app_units();
        QCOMPARE(units.size(), 1u);
        QVERIFY(guards_of(*units[0]) ==
                (Guards{{Slot::application, application_bytes("cid-A", "sec-2")},
                        {Slot::app_token, from_hex(v2_hex)}}));
        QCOMPARE(units[0]->writes[0].second, from_hex(v14_hex));
        QVERIFY(h.app.ended_calls.empty()); // V2 was never leasable
        QVERIFY(h.leases(2, "app-2"));
    }
    // A1 (V333-24; App l.27-34; pin 6; fixture note: complete body, UTC known, expires_in > 300 s):
    // no `scopes` content fails the classifier: healthy, zero client-credentials requests.
    void A01_scopes_contents_data() {
        QTest::addColumn<QString>("scopes");
        std::string many = "[";
        for (int i = 0; i < 65; ++i)
            many += (i ? ",\"s" : "\"s") + std::to_string(i) + "\"";
        QTest::newRow("empty") << QStringLiteral("[]");
        QTest::newRow("duplicate") << QStringLiteral("[\"x\",\"x\"]");
        QTest::newRow("65_elements") << QString::fromStdString(many + "]");
        QTest::newRow("200_byte_element")
            << QString::fromStdString("[\"" + std::string(200, 's') + "\"]");
    }
    void A01_scopes_contents() {
        QFETCH(QString, scopes);
        AppHarness h;
        h.stored_application();
        h.stored_app(1, "app-1");
        h.http.validate_by_token["app-1"].body = body_with("scopes", scopes.toStdString());
        h.auth->start();
        h.auth->maintain();
        QCOMPARE(h.auth->app_token_state(), AppTokenState::healthy);
        QCOMPARE(validations(h, "app-1"), 1);
        QCOMPARE(h.http.count(Endpoint::token), 0);
        QVERIFY(h.leases(1, "app-1"));
    }
    // A2-A6 (App §1, l.80-81; L6: one field varied): an hourly validate of leasable g 1 that
    // fails a checked field ends g once, sends zero revokes and leads to one renewal by the next
    // turn. Whether that renewal shares the validate's turn is open (L7), so `uncertain` between
    // the turns is not asserted.
    void A02_A06_hourly_mismatch_data() {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QString>("raw");
        const auto row = [](const char *name, const char *field, const char *raw) {
            QTest::newRow(name) << QString::fromLatin1(field) << QString::fromLatin1(raw);
        };
        row("A2_scopes_string", "scopes", "\"x\"");
        row("A2_scopes_missing", "scopes", "");
        row("A3_user_id", "user_id", "\"u-1\"");
        row("A4_login_missing", "login", "");
        row("A5_client_id", "client_id", "\"cid-B\"");
        row("A6_expires_in_zero", "expires_in", "0");
    }
    void A02_A06_hourly_mismatch() {
        QFETCH(QString, field);
        QFETCH(QString, raw);
        AppHarness h;
        healthy_g1(h);
        h.http.validate_by_token["app-1"].body = body_with(field.toStdString(), raw.toStdString());
        *h.clock.utc += 3601000; // past one hour (D3), far from the margin
        *h.clock.elapsed += 3601000;
        h.renewal_ok("app-2");
        h.auth->maintain();
        QCOMPARE(validations(h, "app-1"), 2);
        QCOMPARE(h.app.ended_calls, Gens{1});
        QVERIFY(!h.auth->app_token_current(1));
        h.auth->maintain();
        QCOMPARE(h.http.count(Endpoint::token), 1);
        QCOMPARE(h.app_units().size(), 1u);
        QCOMPARE(h.app_units()[0]->writes[0].second,
                 app_bytes(2, d1_hex, "app-2", t0 + 3601000 + 5011271000));
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        QCOMPARE(h.app.ended_calls, Gens{1});
    }
    // Pin 9 (V965C5-5; App l.20, State l.34): UTC is lost while the Start validate is out, so its
    // receipt UTC is unknown: `unavailable{clock}` (uncertain, not `valid`); with UTC back,
    // maintain retries the validate and renews nothing (not `invalid` or `mismatch`).
    void P9_receipt_clock_unknown() {
        AppHarness h;
        h.stored_application();
        h.stored_app(1, "app-1");
        h.auth->start();
        h.http.on_exchange = [&h](const HttpRequest &r) {
            if (endpoint_of(r.url) == Endpoint::validate)
                h.clock.utc.reset();
        };
        h.auth->maintain();
        QCOMPARE(validations(h, "app-1"), 1);
        QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
        h.http.on_exchange = nullptr;
        h.clock.utc = t0;
        turns_until(h, [&h] { return validations(h, "app-1") >= 2; });
        QCOMPARE(validations(h, "app-1"), 2);
        QCOMPARE(h.http.count(Endpoint::token), 0);
        QCOMPARE(h.auth->app_token_state(), AppTokenState::healthy);
        QVERIFY(h.leases(1, "app-1"));
        QVERIFY(h.app.ended_calls.empty());
    }
    // Pin 5 (R965C6-2; App l.84-89, A10 first cell): g 2 comes from a margin renewal with UTC known
    // and before its expiry at every later check (L1). In g 2's own margin renewal, an acquisition
    // before it gets 2; one queued during it is answered after that maintain() call: 3 if 3
    // committed and is leasable, else 2 while 2 is leasable, else grant_unavailable (2 expired).
    void P5_margin_arrival_orders_data() {
        QTest::addColumn<QString>("branch");
        for (const auto *name : {"before", "during_committed", "during_failed", "during_expired"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }
    void P5_margin_arrival_orders() {
        QFETCH(QString, branch);
        Waiter waiter;
        AppHarness h;
        healthy_g1(h, "400"); // expiry t0 + 400 s
        margin_due(h);
        h.renewal_ok("app-2", "400");
        h.auth->maintain(); // g 2, expiry t0 + 600 s
        QCOMPARE(h.app_units().size(), 1u);
        QCOMPARE(h.app_units()[0]->writes[0].second, app_bytes(2, d1_hex, "app-2", t0 + 600000));
        margin_due(h); // t0 + 400 s
        QVERIFY(h.auth->app_token_current(2));
        if (branch == "before")
            QVERIFY(h.leases(2, "app-2"));
        if (branch == "before" || branch == "during_committed")
            h.renewal_ok("app-3");
        else
            h.http.reply(Endpoint::token, 401, "{}");
        waiter.arm(h, [&h, &branch] {
            if (branch == "during_expired")
                h.clock.utc = t0 + 600000; // g 2's confirmed expiry
        });
        h.auth->maintain();
        QCoreApplication::processEvents();
        if (branch == "during_failed") {
            QVERIFY(waiter.got(2, "app-2"));
            QCOMPARE(h.app.ended_calls, Gens{1});
            QVERIFY(h.auth->app_token_current(2));
            return;
        }
        QCOMPARE(h.app.ended_calls, (Gens{1, 2}));
        if (branch == "during_expired")
            QVERIFY(waiter.answer && refused_with(*waiter.answer, Refusal::grant_unavailable));
        else
            QVERIFY(waiter.got(3, "app-3") && !h.auth->app_token_current(2));
    }
    // Pins 2 and 3 (R965C4-1; V965C4-2's fresh-acquisition half; App l.144): g 1's margin renewal
    // is `stale`; the reload shows a usable `02`@5 above the watermark, validated in that turn
    // outside the 2-request budget; an acquisition after the turn gets 5.
    // pin 3 waiter half: T2, after erratum 965.15.
    void P2_stale_reconciles_above_watermark() {
        bool replaced = false;
        AppHarness h;
        healthy_g1(h, "400");
        margin_due(h);
        h.renewal_ok("app-2");
        h.http.validate_by_token["app-5"] = HttpResponse{200, {}, app_body()};
        replace_on_entry(h, replaced, app_bytes(5, d1_hex, "app-5"));
        const auto before = h.http.seen.size();
        h.auth->maintain();
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.store.staged[0].outcome.result, StageResult::stale);
        QCOMPARE(h.app.ended_calls, Gens{1});
        QCOMPARE(validations(h, "app-5"), 1);
        QCOMPARE(h.http.seen.size() - before, 3u); // client credentials, app-2, app-5
        QCOMPARE(h.auth->app_token_state(), AppTokenState::healthy);
        QVERIFY(h.leases(5, "app-5"));
        QVERIFY(h.auth->app_token_current(5));
    }
    // A15 (333.22; pin 6 App l.154-156; fixture note as A9): a credential change to sec-2 runs the
    // unchanged state §4 unit (guards exactly the application and both grant slots). Committed:
    // ended(1), absent, grant_unavailable; the next turn renews with sec-2, guarded at V1′ and V2,
    // writing V14. Rolled back: nothing written, g 1 still leased, no ended.
    void A15_credential_change_data() {
        QTest::addColumn<bool>("commits");
        QTest::newRow("committed") << true;
        QTest::newRow("rolled_back") << false;
    }
    void A15_credential_change() {
        QFETCH(bool, commits);
        AppHarness h;
        healthy_g1(h);
        h.http.reply(Endpoint::token, 200, json({{"access_token", "\"probe-1\""}}));
        h.http.validate_by_token["probe-1"] = HttpResponse{200, {}, app_body()};
        if (!commits)
            h.store.stage_script.push_back({StageResult::rolled_back});
        const auto out =
            h.auth->submit_application(binding(), "cid-A", bytes_of("sec-2"), context());
        QCOMPARE(h.store.staged.size(), 1u);
        std::vector<Slot> guarded;
        for (const auto &[slot, bytes] : guards_of(h.store.staged[0]))
            guarded.push_back(slot);
        QVERIFY(guarded == (std::vector<Slot>{Slot::application, Slot::broadcaster, Slot::bot}));
        QCOMPARE(std::holds_alternative<ApplicationGuidance>(out), commits);
        if (!commits) {
            QVERIFY(refused_with(out, Refusal::store_failed));
            QVERIFY(h.leases(1, "app-1") && h.auth->app_token_current(1));
            QVERIFY(h.app.ended_calls.empty());
            return;
        }
        QCOMPARE(h.app.ended_calls, Gens{1});
        QCOMPARE(h.auth->app_token_state(), AppTokenState::absent);
        QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        h.clock.utc = 1795296400000;
        h.renewal_ok("app-2", "3600");
        h.auth->maintain();
        QCOMPARE(client_credentials(h, "cid-A", "sec-2"), 2); // the probe and the renewal
        QCOMPARE(client_credentials(h, "cid-A", "sec-1"), 0);
        const auto units = h.app_units();
        QCOMPARE(units.size(), 1u);
        QVERIFY(guards_of(*units[0]) ==
                (Guards{{Slot::application, application_bytes("cid-A", "sec-2")},
                        {Slot::app_token, from_hex(v2_hex)}}));
        QCOMPARE(units[0]->writes[0].second, from_hex(v14_hex));
        QVERIFY(h.leases(2, "app-2"));
    }
    // Pin 7, A34 (App l.124-129, l.271; no lease call while UTC is unknown): UTC is lost after the
    // renewal's step-2 validate and the unit commits g + 1 = 2 with expiry E. Either the next turn
    // finds UTC unknown (zero requests; ended(2), uncertain), then UTC known before E (2 never
    // leased), or it finds UTC known after E. One renewal, guarded at that `02`@2, writes 3. Both:
    // ended(1) then ended(2) once each, 2 client-credentials and 2 validate requests.
    void P7_A34_utc_lost_after_validate_data() {
        QTest::addColumn<bool>("late");
        QTest::newRow("unknown_then_before_E") << false;
        QTest::newRow("known_after_E") << true;
    }
    void P7_A34_utc_lost_after_validate() {
        QFETCH(bool, late);
        bool lost = false;
        AppHarness h;
        healthy_g1(h, "400");
        margin_due(h);
        const std::uint64_t e = t0 + 200000 + (late ? 400000 : 5011271000);
        h.renewal_ok("app-2", late ? "400" : "5011271");
        lose_utc_on_entry(h, lost);
        const auto from = h.http.seen.size();
        h.auth->maintain();
        auto units = h.app_units();
        QCOMPARE(units.size(), 1u);
        QCOMPARE(units[0]->outcome.result, StageResult::committed);
        QCOMPARE(units[0]->writes[0].second, app_bytes(2, d1_hex, "app-2", e));
        if (!late) {
            const auto requests = h.http.seen.size();
            h.auth->maintain();
            QCOMPARE(h.http.seen.size(), requests);
            QCOMPARE(h.app.ended_calls, (Gens{1, 2}));
            QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
            h.clock.utc = t0 + 300000;
            QVERIFY(refused_with(h.auth->acquire_app_token(), Refusal::grant_unavailable));
        } else {
            h.clock.utc = e + 1000;
        }
        h.renewal_ok("app-3");
        turns_until(h, [&h] { return h.app_units().size() >= 2; });
        units = h.app_units();
        QCOMPARE(units.size(), 2u);
        QVERIFY(guards_of(*units[1]) ==
                (Guards{{Slot::application, v1}, {Slot::app_token, units[0]->writes[0].second}}));
        QCOMPARE(units[1]->writes[0].second,
                 app_bytes(3, d1_hex, "app-3", *h.clock.utc + 5011271000));
        QCOMPARE(h.app.ended_calls, (Gens{1, 2}));
        int tokens = 0, validates = 0;
        for (auto i = from; i < h.http.seen.size(); ++i) {
            tokens += h.http.seen[i].endpoint == Endpoint::token;
            validates += h.http.seen[i].endpoint == Endpoint::validate;
        }
        QCOMPARE(tokens, 2);
        QCOMPARE(validates, 2);
        QVERIFY(h.leases(3, "app-3"));
    }
    // Pin 8 (R965C7-3; App l.124-129, A10's UTC-lost half): the acquisition queued during the
    // renewal is answered after g + 1 = 2 committed with UTC still unknown: grant_unavailable,
    // ended(1) then ended(2), uncertain. Watermark 2: with UTC back, a `stale` reload showing a
    // matching `02`@2 with new bytes gets no validate request (App l.144).
    void P8_waiter_with_utc_unknown() {
        bool lost = false, replaced = false;
        Waiter waiter;
        AppHarness h;
        healthy_g1(h, "400");
        margin_due(h);
        h.renewal_ok("app-2");
        lose_utc_on_entry(h, lost);
        waiter.arm(h);
        h.auth->maintain();
        QCOMPARE(h.app_units().size(), 1u);
        QCOMPARE(h.app_units()[0]->outcome.result, StageResult::committed);
        QCoreApplication::processEvents();
        QVERIFY(waiter.answer && refused_with(*waiter.answer, Refusal::grant_unavailable));
        QCOMPARE(h.app.ended_calls, (Gens{1, 2}));
        QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
        h.http.on_exchange = nullptr;
        h.clock.utc = t0 + 300000;
        h.http.validate_by_token["app-2b"] = HttpResponse{200, {}, app_body()};
        replace_on_entry(h, replaced, app_bytes(2, d1_hex, "app-2b"));
        h.renewal_ok("app-3");
        turns_until(h, [&replaced] { return replaced; });
        QCOMPARE(h.store.staged.back().outcome.result, StageResult::stale);
        QCOMPARE(validations(h, "app-2b"), 0);
        QCOMPARE(h.app.ended_calls, (Gens{1, 2}));
    }
    // Pin 6 (App l.74-75, l.102-104): a report for the current leasable g is validated by the
    // next turn (L7: not counted earlier); `invalid` ends g, and one renewal follows by the turn
    // after, with zero revokes.
    void VAL_report_rejected() {
        AppHarness h;
        healthy_g1(h);
        h.http.validate_by_token["app-1"] = HttpResponse{401, {}, "{}"};
        h.renewal_ok("app-2");
        h.auth->report_app_token_rejected(1);
        h.auth->maintain();
        QCOMPARE(validations(h, "app-1"), 2);
        QCOMPARE(h.app.ended_calls, Gens{1});
        h.auth->maintain();
        QCOMPARE(h.http.count(Endpoint::token), 1);
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        QVERIFY(h.leases(2, "app-2"));
    }
};

QTEST_GUILESS_MAIN(TwitchAppLifecycle)
#include "lifecycle_tests.moc"
