// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR2b: grant authorization callbacks (PR #960 ex. 8-19 with 17a-d, ex. 42; state §7
// l.237-282, §3 l.83-143; PR §4 callback mapping). Intended red until the implementation.
#include "fixture.hpp"
#include <algorithm>

using namespace twitch_test;

namespace {
const GrantFields broadcaster_u100{1, 2, 0, 1, "cid-A", "u-100", "caster", "at-0", "rt-0", 0, {}};
const GrantFields bot_u200{2, 2, 0, 1, "cid-A", "u-200", "botty", "at-9", "rt-9", 0, {}};

// begin_authorization for `role`; returns the attempt's state ("" when no URL came back).
std::string begin(Harness &h, GrantRole role,
                  AuthorizationIntent intent = AuthorizationIntent::link) {
    auto out = h.auth->begin_authorization(binding(), role, intent, context());
    auto *url = std::get_if<std::string>(&out);
    if (!url || url->find('?') == std::string::npos)
        return {};
    return param(decode_params(std::string_view(*url).substr(url->find('?') + 1)), "state")
        .value_or("");
}
Outcome<GrantHealth> cb(Harness &h, const std::string &state,
                        const std::string &rest = "code=c-1") {
    return h.auth->complete_callback({rest + "&state=" + state});
}
// Exchange 200 with at-1/rt-1, then validate of at-1 as `user` with `scopes` (a JSON array).
void link_ok(Harness &h, const std::string &user, const std::string &scopes = "[]",
             const std::string &login = "caster") {
    h.http.reply(Endpoint::token, 200,
                 json({{"access_token", "\"at-1\""}, {"refresh_token", "\"rt-1\""}}));
    h.http.reply(Endpoint::validate, 200,
                 json({{"client_id", "\"cid-A\""},
                       {"login", "\"" + login + "\""},
                       {"scopes", scopes},
                       {"user_id", "\"" + user + "\""},
                       {"expires_in", "5011271"}}));
}
// Runs follow-up flows (cleanup is a separate queued flow, PR §3 budget).
void settle(Harness &h) {
    for (int i = 0; i < 4; ++i)
        h.auth->maintain();
}
// §3 l.139 token cleanup: after the event that handed the service the token (`anchor`, the
// first one at or after event index `from`), a load that includes both grant slots comes
// strictly before a revoke of `token`, whose form carries D5's client_id and token.
bool revoked_after_clean_load(const Harness &h, std::size_t from, std::string_view anchor,
                              const std::string &token) {
    std::size_t at = from, loads_before = 0;
    while (at < h.events.size() && h.events[at] != anchor)
        ++at;
    for (std::size_t i = 0; i < at && i < h.events.size(); ++i)
        loads_before += h.events[i] == "load";
    bool clean = false;
    std::size_t load_index = loads_before;
    for (std::size_t i = at + 1; i < h.events.size(); ++i) {
        if (h.events[i] == "load") {
            const auto &read = h.store.load_slots.at(load_index++);
            clean = clean || (std::ranges::find(read, Slot::broadcaster) != read.end() &&
                              std::ranges::find(read, Slot::bot) != read.end());
        }
        if (h.events[i] == "http:revoke")
            break;
    }
    std::size_t revokes = 0;
    for (const auto &s : h.http.seen)
        if (s.endpoint == Endpoint::revoke && s.request.method == "POST" &&
            param(s.form, "client_id") == std::optional<std::string>("cid-A") &&
            param(s.form, "token") == std::optional<std::string>(token))
            ++revokes;
    return at < h.events.size() && clean && revokes == 1;
}
std::optional<std::optional<Bytes>> guard_of(const FakeStore::Staged &unit, Slot slot) {
    for (const auto &[s, bytes] : unit.guards)
        if (s == slot)
            return bytes;
    return std::nullopt;
}
// Stored application, start(), and the broadcaster's registered scope chat:read.
void ready(Harness &h) {
    h.stored_application();
    h.auth->start();
    h.auth->register_required_scopes(GrantRole::broadcaster, "c1", ScopeSet{{"chat:read"}});
}
} // namespace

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
};

QTEST_GUILESS_MAIN(TwitchCallback)
#include "callback_tests.moc"
