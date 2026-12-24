// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR2b: grant authorization callbacks (PR #960 ex. 8-19 with 17a-d, ex. 42; state §7
// l.237-282, §3 l.83-143; PR §4 callback mapping), the #333 I0 rows for C333-UNREAD (3) and
// C333-DUP, and the I4 rows R333I3-7, C333-EMPTY, R333I4-1, R333I4-5 and V333I4-1.
#include "flows.hpp"

using namespace twitch_test;

class TwitchCallback : public QObject {
    Q_OBJECT
  private slots:
    // Ex. 8: exchange with the recorded redirect_uri, validate, one unit, healthy g1, audit.
    // V333-39: the audit outcome is grant_linked. C333-7: the step-16 guards are the stored bytes.
    void EX08_link_broadcaster() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        auto out = cb(h, state);
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, GrantState::healthy);
        QCOMPARE(g->generation, 1u);
        QCOMPARE(g->login, std::optional<std::string>("caster"));
        QCOMPARE(g->user_id, std::optional<std::string>("u-100"));
        QCOMPARE(h.http.seen.size(), 2u);
        QCOMPARE(h.http.seen[0].endpoint, Endpoint::token);
        QCOMPARE(h.http.seen[0].request.method, std::string("POST"));
        QCOMPARE(param(h.http.seen[0].form, "redirect_uri"),
                 std::optional<std::string>(callback_url));
        QCOMPARE(h.http.seen[1].endpoint, Endpoint::validate);
        QCOMPARE(h.store.staged.size(), 1u);
        const auto &unit = h.store.staged[0];
        // Both grant guards present, each expecting a missing record (§7 l.267-271; C333-7).
        const std::optional<std::optional<Bytes>> missing(std::in_place, std::nullopt);
        QCOMPARE(guard_of(unit, Slot::broadcaster), missing);
        QCOMPARE(guard_of(unit, Slot::bot), missing);
        QCOMPARE(guard_of(unit, Slot::application),
                 std::optional<std::optional<Bytes>>(application_bytes("cid-A", "sec-1")));
        QCOMPARE(unit.writes.size(), 1u);
        QCOMPARE(unit.writes[0].first, Slot::broadcaster);
        QVERIFY(
            same_grant(unit.writes[0].second,
                       {1, 2, 0, 1, "cid-A", "u-100", "caster", "at-1", "rt-1", 0, {"chat:read"}}));
        QVERIFY(unit.authority);
        QCOMPARE(unit.authority->binding.session_ref, std::string("S1"));
        QCOMPARE(unit.authority->operation, Operation::link_grant);
        QCOMPARE(unit.authority->role, std::optional<GrantRole>(GrantRole::broadcaster));
        QVERIFY(!unit.authority->require_fresh); // 333.10: link needs the permission only
        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].operation, Operation::link_grant);
        QCOMPARE(h.audit.facts[0].role, std::optional<GrantRole>(GrantRole::broadcaster));
        QCOMPARE(h.audit.facts[0].principal_ref, std::string("acct-1"));
        QCOMPARE(h.audit.facts[0].outcome, AuditOutcome::grant_linked);
        QCOMPARE(h.audit.facts[0].decision_ref, std::string("unit-1")); // C333-STAGE, R333-P3
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
    }

    // Ex. 9 (l.381; 333.4): the bot validating as the broadcaster's user is refused.
    void EX09_bot_is_broadcaster() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        ready(h);
        settle(h); // start-up validation may run as a maintain flow (ex. 27)
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        const auto from = h.events.size();
        const auto state = begin(h, GrantRole::bot);
        link_ok(h, "u-100");
        QVERIFY(refused_with(cb(h, state), Refusal::bot_is_broadcaster));
        settle(h);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::absent);
        QVERIFY(!h.store.values.contains(Slot::bot));
        QVERIFY(revoked_after_clean_load(h, from, "http:token", "at-1"));

        Harness ok;
        ok.start_healthy(Slot::broadcaster, broadcaster_u100);
        ready(ok);
        settle(ok);
        const auto before = ok.store.values.at(Slot::broadcaster);
        link_ok(ok, "u-200", "[]", "botty");
        QVERIFY(std::holds_alternative<GrantHealth>(cb(ok, begin(ok, GrantRole::bot))));
        QCOMPARE(ok.auth->health(GrantRole::bot).state, GrantState::healthy);
        QCOMPARE(ok.store.values.at(Slot::broadcaster), before);
    }

    // Ex. 10: the bot is linked as u-200 first; a broadcaster validating u-200 is refused.
    void EX10_broadcaster_is_bot() {
        Harness h;
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h); // start-up validation may run as a maintain flow (ex. 27)
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        link_ok(h, "u-200", "[\"chat:read\"]");
        QVERIFY(refused_with(cb(h, begin(h, GrantRole::broadcaster)), Refusal::bot_is_broadcaster));
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::absent);
        QVERIFY(!h.store.values.contains(Slot::broadcaster));
    }

    // Ex. 11: replace_account validating the stored bot user is refused; u-100 is unchanged.
    void EX11_replace_with_bot_user() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h); // start-up validation may run as a maintain flow (ex. 27)
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        const auto before = h.store.values.at(Slot::broadcaster);
        link_ok(h, "u-200", "[\"chat:read\"]");
        QVERIFY(refused_with(
            cb(h, begin(h, GrantRole::broadcaster, AuthorizationIntent::replace_account)),
            Refusal::bot_is_broadcaster));
        QCOMPARE(h.store.values.at(Slot::broadcaster), before);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).user_id,
                 std::optional<std::string>("u-100"));
    }

    // Ex. 12 (l.346; §7 step 14): link keeps the user; replace_account may change it.
    void EX12_account_changed_and_replace() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        ready(h);
        settle(h); // start-up validation may run as a maintain flow (ex. 27)
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        const auto before = h.store.values.at(Slot::broadcaster);
        link_ok(h, "u-300", "[\"chat:read\"]");
        QVERIFY(refused_with(cb(h, begin(h, GrantRole::broadcaster)), Refusal::account_changed));
        QCOMPARE(h.store.values.at(Slot::broadcaster), before);

        link_ok(h, "u-300", "[\"chat:read\"]", "other");
        auto out = cb(h, begin(h, GrantRole::broadcaster, AuthorizationIntent::replace_account));
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, GrantState::healthy);
        QCOMPARE(g->user_id, std::optional<std::string>("u-300"));
        QCOMPARE(g->generation, 2u);
        QVERIFY(
            same_grant(h.store.values.at(Slot::broadcaster),
                       {1, 2, 0, 2, "cid-A", "u-300", "other", "at-1", "rt-1", 0, {"chat:read"}}));
        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].outcome, AuditOutcome::grant_replaced);
    }

    // Ex. 13 (SPIKE-002 case 3): validation compares the recorded scope set, not registrations.
    void EX13_recorded_scopes() {
        Harness h;
        ready(h);
        h.auth->register_required_scopes(GrantRole::broadcaster, "c1",
                                         ScopeSet{{"bits:read", "chat:read"}});
        const auto state = begin(h, GrantRole::broadcaster);
        h.auth->register_required_scopes(GrantRole::broadcaster, "c1", ScopeSet{{"chat:read"}});
        link_ok(h, "u-100", "[\"bits:read\",\"chat:read\"]");
        auto out = cb(h, state);
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, GrantState::healthy);
        QVERIFY(g->missing.values.empty());

        Harness narrow;
        ready(narrow);
        narrow.auth->register_required_scopes(GrantRole::broadcaster, "c1",
                                              ScopeSet{{"bits:read", "chat:read"}});
        const auto from = narrow.events.size();
        const auto wide = begin(narrow, GrantRole::broadcaster);
        // Narrowed after begin: the recorded {bits:read, chat:read} still decides (§7 l.241,
        // l.263).
        narrow.auth->register_required_scopes(GrantRole::broadcaster, "c1",
                                              ScopeSet{{"chat:read"}});
        link_ok(narrow, "u-100", "[\"chat:read\"]");
        QVERIFY(refused_with(cb(narrow, wide), Refusal::scope_mismatch));
        settle(narrow);
        QCOMPARE(narrow.store.staged.size(), 0u);
        QVERIFY(revoked_after_clean_load(narrow, from, "http:token", "at-1"));
    }

    // Ex. 14 (D2; §7 step 8): error is uninterpreted, consumes the attempt and does no I/O.
    void EX14_authorization_not_completed() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        h.authority.sessions["S1"].rights.erase({Operation::link_grant, 1});
        const int checks = h.authority.current_calls, loads = h.store.loads;
        QVERIFY(refused_with(cb(h, state, "error=access_denied&error_description=no"),
                             Refusal::authorization_not_completed));
        QCOMPARE(h.authority.current_calls, checks);
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.loads, loads); // §7 l.257: no I/O
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(refused_with(cb(h, state, "error=access_denied"), Refusal::unknown_state));
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::absent);
    }

    // Ex. 15 (D2; §7 step 4): unknown states consume nothing; the real one still works.
    void EX15_unknown_state() {
        Harness h;
        ready(h);
        const auto first = begin(h, GrantRole::broadcaster);
        QVERIFY(refused_with(h.auth->complete_callback({"code=c-1"}), Refusal::unknown_state));
        QVERIFY(refused_with(cb(h, "zzz"), Refusal::unknown_state));
        QVERIFY(refused_with(cb(h, first, "error=e"), Refusal::authorization_not_completed));
        QVERIFY(refused_with(cb(h, first, "error=e"), Refusal::unknown_state)); // used once
        const auto superseded = begin(h, GrantRole::broadcaster);
        const auto current = begin(h, GrantRole::broadcaster);
        QVERIFY(refused_with(cb(h, superseded), Refusal::unknown_state));
        QVERIFY(refused_with(cb(h, current, "error=e"), Refusal::authorization_not_completed));
        const auto before_restart = begin(h, GrantRole::broadcaster);
        h.make().start();
        QVERIFY(refused_with(cb(h, before_restart), Refusal::unknown_state));
        QCOMPARE(h.http.count(Endpoint::token), 0);
    }

    // Ex. 16 (333.8): TTL expiry consumes the attempt. 600001 ms: the contract does not fix
    // whether exactly 600000 ms has expired (tolerant).
    void EX16_attempt_expired() {
        Harness early; // §7 l.239-240: 600000 ms TTL, so 599999 ms has not expired
        ready(early);
        const auto fresh = begin(early, GrantRole::broadcaster);
        early.clock.elapsed = 599999;
        QVERIFY(refused_with(cb(early, fresh, "error=e"), Refusal::authorization_not_completed));

        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        h.clock.elapsed = 600001;
        QVERIFY(refused_with(cb(h, state), Refusal::attempt_expired));
        QVERIFY(refused_with(cb(h, state), Refusal::unknown_state));
        QCOMPARE(h.http.seen.size(), 0u);
    }

    // Ex. 17a (l.348; 333.25): S1 revoked before the pre-check; S2 never substitutes.
    void EX17a_session_revoked_at_precheck() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        h.authority.sessions["S1"].active = false;
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(refused_with(cb(h, state), Refusal::denied));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(refused_with(cb(h, state), Refusal::unknown_state)); // consumed
    }

    // Ex. 17b (333.25): S1 revoked after the last pre-check; the unit sees it first.
    void EX17b_session_revoked_in_unit() {
        Harness h;
        ready(h);
        const auto from = h.events.size();
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        h.store.on_unit_entry = [&] { h.authority.sessions["S1"].active = false; };
        QVERIFY(refused_with(cb(h, state), Refusal::denied));
        h.store.on_unit_entry = nullptr;
        settle(h);
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.store.staged[0].outcome.result, StageResult::denied);
        QVERIFY(!h.store.values.contains(Slot::broadcaster));
        QCOMPARE(h.audit.facts.size(), 0u);
        QVERIFY(revoked_after_clean_load(h, from, "stage", "at-1"));
    }

    // Ex. 17c: S1's link right revoked after the last pre-check: as 17b.
    void EX17c_right_revoked_in_unit() {
        Harness h;
        ready(h);
        const auto from = h.events.size();
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        h.store.on_unit_entry = [&] {
            h.authority.sessions["S1"].rights.erase({Operation::link_grant, 1});
        };
        QVERIFY(refused_with(cb(h, state), Refusal::denied));
        h.store.on_unit_entry = nullptr;
        settle(h);
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.store.staged[0].outcome.result, StageResult::denied);
        QVERIFY(!h.store.values.contains(Slot::broadcaster));
        QCOMPARE(h.audit.facts.size(), 0u);
        QVERIFY(revoked_after_clean_load(h, from, "stage", "at-1"));
    }

    // Ex. 17d (l.345): a decision for the bot role does not authorize a broadcaster begin.
    void EX17d_role_mismatch() {
        Harness h;
        ready(h);
        QVERIFY(!begin(h, GrantRole::bot).empty());
        h.authority.sessions["S1"].rights.erase({Operation::link_grant, 1});
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context()),
                             Refusal::denied));
    }

    // Ex. 18 (V333-22): a committed credential change between begin and callback.
    void EX18_stale_application() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        h.http.reply(Endpoint::token, 200, json({{"access_token", "\"app-2\""}}));
        h.http.reply(Endpoint::validate, 200,
                     json({{"client_id", "\"cid-B\""},
                           {"login", "null"},
                           {"scopes", "[]"},
                           {"user_id", "null"},
                           {"expires_in", "5011271"}}));
        QVERIFY(std::holds_alternative<ApplicationGuidance>(
            h.auth->submit_application(binding(), "cid-B", bytes_of("sec-2"), context())));
        QCOMPARE(h.store.values.at(Slot::application), application_bytes("cid-B", "sec-2"));
        const auto requests = h.http.seen.size();
        QVERIFY(refused_with(cb(h, state), Refusal::stale_application));
        QCOMPARE(h.http.seen.size(), requests);
        QVERIFY(refused_with(cb(h, state), Refusal::unknown_state)); // consumed
    }

    // Ex. 19 (§7 step 12; PR §4): incomplete pair, an undocumented status, a lost response.
    void EX19_exchange_failures() {
        Harness h;
        ready(h);
        const auto from = h.events.size();
        h.http.reply(Endpoint::token, 200, json({{"access_token", "\"at-1\""}}));
        QVERIFY(
            refused_with(cb(h, begin(h, GrantRole::broadcaster)), Refusal::provider_unclassified));
        settle(h);
        QCOMPARE(h.http.count(Endpoint::validate), 0);
        QVERIFY(revoked_after_clean_load(h, from, "http:token", "at-1"));

        Harness status;
        ready(status);
        status.http.reply(Endpoint::token, 503, "{}");
        QVERIFY(refused_with(cb(status, begin(status, GrantRole::broadcaster)),
                             Refusal::provider_unclassified));
        QCOMPARE(status.http.count(Endpoint::validate), 0);

        Harness lost;
        ready(lost);
        lost.http.fail(Endpoint::token, TransportFailure::outcome_unknown);
        QVERIFY(refused_with(cb(lost, begin(lost, GrantRole::broadcaster)), Refusal::transport));
        QCOMPARE(lost.http.count(Endpoint::validate), 0);
        QCOMPARE(h.store.staged.size() + status.store.staged.size() + lost.store.staged.size(), 0u);
    }

    // #1545: a new link still needs both identity strings and an exact scope set (§1).
    void link_validate_fields_data() {
        QTest::addColumn<QString>("fields");
        QTest::addColumn<Refusal>("expected");
        const auto row = [](const char *name, const char *fields, Refusal expected) {
            QTest::newRow(name) << QString::fromLatin1(fields) << expected;
        };
        row("user_id_absent", R"("login":"caster","scopes":["chat:read"])",
            Refusal::provider_unclassified);
        row("user_id_null", R"("user_id":null,"login":"caster","scopes":["chat:read"])",
            Refusal::provider_unclassified);
        row("login_absent", R"("user_id":"u-100","scopes":["chat:read"])",
            Refusal::provider_unclassified);
        row("login_null", R"("user_id":"u-100","login":null,"scopes":["chat:read"])",
            Refusal::provider_unclassified);
        row("scopes_null", R"("user_id":"u-100","login":"caster","scopes":null)",
            Refusal::scope_mismatch);
    }
    void link_validate_fields() {
        QFETCH(QString, fields);
        QFETCH(Refusal, expected);
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        h.http.reply(Endpoint::token, 200,
                     json({{"access_token", "\"at-1\""}, {"refresh_token", "\"rt-1\""}}));
        h.http.reply(Endpoint::validate, 200,
                     R"({"client_id":"cid-A",)" + fields.toStdString() +
                         R"(,"expires_in":5011271})");
        QVERIFY(refused_with(cb(h, state), expected));
        QCOMPARE(h.http.count(Endpoint::validate), 1);
        QVERIFY(h.store.staged.empty());
        QVERIFY(!h.store.values.contains(Slot::broadcaster));
    }

    // Ex. 42 (D2; §7 step 11): the exchange uses the attempt's recorded redirect_uri.
    void EX42_recorded_redirect_uri() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        subathon::server::ConnectorSetupContext moved;
        moved.installation_callback_url = "https://h.example/other/cb";
        QCOMPARE(h.auth->guidance(moved).callback_url, moved.installation_callback_url);
        // A second, per-role attempt under the changed context while the first is pending
        // (§7 l.239-242): each attempt records its own redirect_uri.
        QVERIFY(std::holds_alternative<std::string>(h.auth->begin_authorization(
            binding(), GrantRole::bot, AuthorizationIntent::link, moved)));
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(std::holds_alternative<GrantHealth>(cb(h, state)));
        QCOMPARE(h.http.count(Endpoint::token), 1);
        QCOMPARE(param(h.http.seen[0].form, "redirect_uri"),
                 std::optional<std::string>(callback_url));
    }

    // I333-C333-1-C2-AFTER-CONTRACT under C333-UNREAD (3) (advisor 333.39): the other role's slot
    // becomes unreadable after the begin. The callback loads that slot at admission, before the
    // token exchange, and refuses credential_unreadable: the attempt is consumed, no exchange,
    // nothing written, the record preserved, nothing revoked (state l.139-141), and the store
    // stays available.
    void UNR02_callback_other_role_unreadable() {
        Harness h;
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy); // read at start
        const auto state = begin(h, GrantRole::broadcaster);
        QVERIFY(!state.empty());
        h.store.unreadable.insert(Slot::bot);
        const auto before = h.store.values.at(Slot::bot);
        const auto staged = h.store.staged.size();
        const auto loads = h.store.load_slots.size();
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(refused_with(cb(h, state), Refusal::credential_unreadable));
        QVERIFY(h.auth->guidance(context()).store_available); // one slot, not the store (333.36)
        QCOMPARE(h.http.count(Endpoint::token), 0);
        bool bot_loaded = false; // the admission load read the bot slot
        for (auto i = loads; i < h.store.load_slots.size(); ++i)
            bot_loaded = bot_loaded || std::ranges::find(h.store.load_slots[i], Slot::bot) !=
                                           h.store.load_slots[i].end();
        QVERIFY(bot_loaded);
        QVERIFY(refused_with(cb(h, state), Refusal::unknown_state)); // consumed
        settle(h);
        QCOMPARE(h.http.count(Endpoint::token), 0);
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        QCOMPARE(h.store.staged.size(), staged);
        QCOMPARE(h.store.values.at(Slot::bot), before);
        QCOMPARE(h.audit.facts.size(), 0u);
    }

    // C333-DUP (advisor 333.39): a validate body that repeats `client_id`, even with equal values,
    // is mismatch{client_id} at its first duplicated named field: client_mismatch (PR §4 callback
    // mapping), and nothing is written.
    void DUP01_validate_duplicate_member() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        h.http.reply(Endpoint::token, 200,
                     json({{"access_token", "\"at-1\""}, {"refresh_token", "\"rt-1\""}}));
        h.http.reply(Endpoint::validate, 200,
                     json({{"client_id", "\"cid-A\""},
                           {"client_id", "\"cid-A\""},
                           {"login", "\"caster\""},
                           {"scopes", "[\"chat:read\"]"},
                           {"user_id", "\"u-100\""},
                           {"expires_in", "5011271"}}));
        QVERIFY(refused_with(cb(h, state), Refusal::client_mismatch));
        QCOMPARE(h.http.count(Endpoint::validate), 1);
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(!h.store.values.contains(Slot::broadcaster));
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::absent);
    }

    // R333I3-7 (state §2 l.50-51, §3 l.119-121): the healthy broadcaster is a guarded slot of a
    // bot link whose unit ends `stale`. The reconcile's reload is load_failed, which leaves the
    // affected roles uncertain and is retried by maintain(). The broadcaster thereby leaves
    // leasable, so ended(broadcaster, 1) fires, exactly once, also across the failing retry.
    void R7_reconcile_load_failed_ends_leasable() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        ready(h);
        settle(h); // start-up validation may run as a maintain flow (ex. 27)
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        const auto state = begin(h, GrantRole::bot);
        QVERIFY(!state.empty());
        link_ok(h, "u-200", "[]", "botty");
        // The application slot changes before the unit checks its guards: the unit is stale.
        h.store.on_unit_entry = [&] {
            h.store.values[Slot::application] = application_bytes("cid-A", "sec-9");
        };
        const auto units = h.store.staged.size();
        h.store.load_hook = [&]() -> std::optional<LoadFailure> {
            if (h.store.staged.size() == units)
                return std::nullopt; // loads before the unit are not affected
            return LoadFailure::load_failed;
        };
        QVERIFY(refused_with(cb(h, state), Refusal::store_failed));
        QCOMPARE(h.store.staged.size(), units + 1);
        QCOMPARE(h.store.staged.back().outcome.result, StageResult::stale);
        settle(h); // maintain() retries the reload; it is load_failed again
        const auto ended = std::ranges::count(h.observer.ended_calls,
                                              std::pair{GrantRole::broadcaster, std::uint64_t{1}});
        QCOMPARE(int(ended), 1);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::uncertain);
        QCOMPARE(h.http.count(Endpoint::revoke), 0); // §3 l.139-141: no revoke after load_failed
        QCOMPARE(h.audit.facts.size(), 0u);
    }

    // C333-EMPTY (i) (advisor 333.47; ex. 7, 333.16): a bot with no registered scope receives a
    // callback with `scope=` present and empty. An empty `scope` is accepted at step 2 with no
    // effect, so the link completes as in ex. 8.
    void EMP01_empty_scope_link_completes() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::bot);
        link_ok(h, "u-200", "[]", "botty");
        auto out = cb(h, state, "code=c-1&scope=");
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, GrantState::healthy);
        QCOMPARE(g->user_id, std::optional<std::string>("u-200"));
        QCOMPARE(h.http.count(Endpoint::token), 1);
    }

    // C333-EMPTY (ii): an empty `code` (or, T333I4-4, an empty `error`) with a live `state` is
    // invalid_input at step 2, before the state lookup: nothing consumed, nothing exchanged. The
    // same attempt then completes.
    void EMP02_empty_code_refused_attempt_kept_data() {
        QTest::addColumn<QString>("rest");
        QTest::newRow("empty_code") << QStringLiteral("code=");
        QTest::newRow("empty_error") << QStringLiteral("error=");
    }
    void EMP02_empty_code_refused_attempt_kept() {
        QFETCH(QString, rest);
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(refused_with(cb(h, state, rest.toStdString()), Refusal::invalid_input));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        auto out = cb(h, state); // the attempt was not consumed
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, GrantState::healthy);
    }

    // C333-EMPTY (iii): an empty `state` is invalid_input at step 2 (not unknown_state), with no
    // exchange; the pending attempt is untouched and still completes.
    void EMP03_empty_state_refused() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(
            refused_with(h.auth->complete_callback({"code=c-1&state="}), Refusal::invalid_input));
        QCOMPARE(h.http.seen.size(), 0u);
        QVERIFY(std::holds_alternative<GrantHealth>(cb(h, state)));
    }

    // R333I4-1 (state §5 l.209, §7 step 17): a start-up validation answered 401 queues a refresh
    // of the stored `02`@1. A link of the same user commits `02`@2 before the next maintain turn.
    // The queued follow-up belonged to g1; nothing triggers a refresh of g2, so the new grant is
    // never refreshed and stays healthy at g2, not ended.
    void RL01_relink_drops_queued_refresh() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        h.http.validate_by_token["at-0"] = HttpResponse{401, {}, "{}"};
        ready(h);
        turns_until(h, [&] { return validations_of(h, 0, "at-0") >= 1; });
        QVERIFY(validations_of(h, 0, "at-0") >= 1);
        const auto state = begin(h, GrantRole::broadcaster);
        QVERIFY(!state.empty());
        link_ok(h, "u-100", "[\"chat:read\"]");
        auto out = cb(h, state);
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->generation, 2u);
        settle(h);
        QCOMPARE(refresh_sends(h, "rt-1"), 0); // the new grant's refresh token is never sent
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).generation, 2u);
        QVERIFY(!ended(h, 2, GrantRole::broadcaster));
    }

    // R333I4-5 (C333-UNLOADED; PR §4 store_failed): after a stale link unit whose reconcile
    // reload of the application slot fails, the application is not known. A callback for another
    // pending attempt then refuses store_failed at step 9, never stale_application (an unknown
    // fact is not reported as a known change), and sends no exchange.
    void UNL03_callback_application_unknown() {
        Harness h;
        ready(h);
        const auto pending = begin(h, GrantRole::broadcaster);
        const auto state = begin(h, GrantRole::bot);
        QVERIFY(!pending.empty() && !state.empty());
        link_ok(h, "u-200", "[]", "botty");
        h.store.on_unit_entry = [&] {
            h.store.values[Slot::application] = application_bytes("cid-A", "sec-9");
        };
        const auto units = h.store.staged.size();
        h.store.load_hook = [&]() -> std::optional<LoadFailure> {
            if (h.store.staged.size() == units)
                return std::nullopt;
            return LoadFailure::load_failed;
        };
        QVERIFY(refused_with(cb(h, state), Refusal::store_failed));
        QCOMPARE(h.auth->guidance(context()).state, ApplicationState::unknown);
        const auto tokens = h.http.count(Endpoint::token);
        QVERIFY(refused_with(cb(h, pending), Refusal::store_failed));
        QCOMPARE(h.http.count(Endpoint::token), tokens);
    }

    // V333I4-1 (C333-UNREAD (1), (3); state §7 step 9): the application record read at the
    // callback's admission decides, not the cached one. (a) TWA1 refuses it (one trailing byte):
    // the slot is unreadable, so credential_unreadable before any provider I/O. (b) It is readable
    // but holds another client ID than the attempt's: stale_application, no exchange. Both send
    // nothing and write nothing.
    void CA01_admission_application_checked_data() {
        QTest::addColumn<bool>("malformed");
        QTest::newRow("malformed_record") << true;
        QTest::newRow("other_client_id") << false;
    }
    void CA01_admission_application_checked() {
        QFETCH(bool, malformed);
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        QVERIFY(!state.empty());
        auto application =
            malformed ? application_bytes("cid-A", "sec-1") : application_bytes("cid-B", "sec-2");
        if (malformed)
            application.push_back(0x00);
        h.store.values[Slot::application] = application;
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(refused_with(cb(h, state), malformed ? Refusal::credential_unreadable
                                                     : Refusal::stale_application));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(!h.store.values.contains(Slot::broadcaster));
        QCOMPARE(h.store.values.at(Slot::application), application); // preserved
    }

    // #1657 (state §7 "Completion with a caller"): only exactly the recorded binding completes the
    // attempt. For any other it is unknown_state and stays usable.
    void CALLER01_own_attempt_only() {
        Harness h;
        ready(h);
        const CallbackQuery query{"code=c-1&state=" + begin(h, GrantRole::broadcaster)};
        link_ok(h, "u-100", "[\"chat:read\"]");
        auto digest = binding(), session = binding(), account = binding(), place = binding();
        digest.digest.back() ^= 1;
        session.session_ref = "S2";
        account.account_ref = "acct-2";
        place.installation_ref = "inst-2";
        for (const auto &other : {binding("S2"), digest, session, account, place})
            QVERIFY(refused_with(h.auth->complete_callback(other, query), Refusal::unknown_state));
        QCOMPARE(h.http.seen.size(), 0u);
        auto out = h.auth->complete_callback(binding(), query);
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->login, std::optional<std::string>("caster"));
        QCOMPARE(h.store.staged.size(), 1u);
        QVERIFY(session_unit(h.store.staged[0], Operation::link_grant, GrantRole::broadcaster,
                             false, AuthorizationIntent::link));
        QVERIFY(refused_with(h.auth->complete_callback(binding(), query), Refusal::unknown_state));
    }
    // Step 4 is decided before the busy step 5. The held unit is that of refresh row EX41_25e.
    void CALLER02_unknown_before_busy() {
        Harness h;
        near_margin(h);
        const CallbackQuery query{"code=c-1&state=" + begin(h, GrantRole::broadcaster)};
        h.http.fail(Endpoint::token, TransportFailure::not_sent);
        h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back}};
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        const auto requests = h.http.seen.size();
        QVERIFY(
            refused_with(h.auth->complete_callback(binding("S2"), query), Refusal::unknown_state));
        QVERIFY(refused_with(h.auth->complete_callback(binding(), query), Refusal::store_failed));
        QCOMPARE(h.http.seen.size(), requests);
        turns_until(h, [&] { return h.store.values.at(Slot::bot) == grant_bytes(bot_g1); });
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(std::holds_alternative<GrantHealth>(h.auth->complete_callback(binding(), query)));
    }
    // #1657: the read function follows the attempt and changes nothing.
    void ATTEMPT01_state() {
        constexpr auto role = GrantRole::broadcaster;
        Harness h;
        ready(h);
        QCOMPARE(h.auth->attempt(role), AttemptState::none);
        h.clock.elapsed = 5;
        const auto state = begin(h, role);
        QCOMPARE(h.auth->attempt(role), AttemptState::waiting);
        QCOMPARE(h.auth->attempt(GrantRole::bot), AttemptState::none);
        h.clock.elapsed = 5 + 599999;
        QCOMPARE(h.auth->attempt(role), AttemptState::waiting);
        h.clock.elapsed = 5 + 600000;
        QCOMPARE(h.auth->attempt(role), AttemptState::expired);
        h.clock.elapsed.reset();
        QCOMPARE(h.auth->attempt(role), AttemptState::expired);
        h.clock.elapsed = 5 + 599999;
        const int checks = h.authority.current_calls, loads = h.store.loads;
        QCOMPARE(h.auth->attempt(role), AttemptState::waiting);
        QVERIFY(h.authority.current_calls == checks && h.store.loads == loads &&
                h.http.seen.empty());
        link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(std::holds_alternative<GrantHealth>(cb(h, state)));
        QCOMPARE(h.auth->attempt(role), AttemptState::none);
    }
};

QTEST_GUILESS_MAIN(TwitchCallback)
#include "callback_tests.moc"
