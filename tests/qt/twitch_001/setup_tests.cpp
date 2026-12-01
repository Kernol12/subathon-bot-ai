// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR1: first setup and the authorize URL (PR #960 ex. 2 with reading R333-P3, ex. 6,
// and the C333-REG, C333-CB, C333-STAGE and C333-STATE rows; state §§3-4, §7; PR §3). Intended red.
// Ex. 1, 3, 4, 5 and 7 are PR2 rows (800-line cap).
#include "fixture.hpp"
#include <QByteArray>

using namespace twitch_test;

namespace {
// A clean client-credentials probe of the submitted pair (state §4 Probe).
void script_probe(Harness &h, std::string_view scopes = "[]",
                  std::string_view client_id = "\"cid-A\"") {
    h.http.reply(Endpoint::token, 200, json({{"access_token", "\"app-1\""}}));
    h.http.reply(Endpoint::validate, 200,
                 json({{"client_id", client_id},
                       {"login", "null"},
                       {"scopes", scopes},
                       {"user_id", "null"},
                       {"expires_in", "5011271"}}));
}
// submit_application(S1, cid-A, sec-1) with the given setup context (C333-CB).
Outcome<ApplicationGuidance> submit(Harness &h, bool with_callback = true) {
    return h.auth->submit_application(binding(), "cid-A", bytes_of("sec-1"),
                                      context(with_callback));
}
bool form_has_value(const Params &form, std::string_view value) {
    for (const auto &[key, v] : form)
        if (v == value)
            return true;
    return false;
}
bool header_contains(const HttpRequest &request, std::string_view needle) {
    for (const auto &[key, v] : request.headers)
        if (v.find(needle) != std::string::npos)
            return true;
    return false;
}
// The authorize URL's query, decoded.
Params authorize_params(const Outcome<std::string> &out) {
    auto *url = std::get_if<std::string>(&out);
    if (!url || url->find('?') == std::string::npos)
        return {};
    return decode_params(std::string_view(*url).substr(url->find('?') + 1));
}
std::string scope_of(Harness &h, GrantRole role) {
    auto scope = param(authorize_params(h.auth->begin_authorization(
                           binding(), role, AuthorizationIntent::link, context())),
                       "scope");
    return scope.value_or("<no scope parameter>");
}
} // namespace

class TwitchSetup : public QObject {
    Q_OBJECT
  private slots:
    // Ex. 2 (l.486; D2, D3; V333-29): probe, one unit guarded as missing, audit (V333-39 part:
    // application_configured, not "confirmed"). Includes reading R333-P3 (advisor 333.29): the
    // audit decision_ref is the in-unit decision's ("unit-N"), not the pre-check's ("pre-N").
    void EX02_first_setup_data() {
        QTest::addColumn<QString>("scopes");
        QTest::newRow("scopes_empty") << QStringLiteral("[]");
        QTest::newRow("scopes_duplicate") << QStringLiteral("[\"x\",\"x\"]");
    }
    void EX02_first_setup() {
        QFETCH(QString, scopes);
        Harness h;
        h.auth->start();
        script_probe(h, scopes.toStdString());
        auto out = submit(h);
        auto *g = std::get_if<ApplicationGuidance>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, ApplicationState::validated);
        QCOMPARE(g->client_id, std::optional<std::string>("cid-A"));

        QCOMPARE(h.http.seen.size(), 2u);
        QCOMPARE(h.http.seen[0].endpoint, Endpoint::token);
        QCOMPARE(h.http.seen[0].request.method, std::string("POST"));
        QVERIFY(form_has_value(h.http.seen[0].form, "cid-A"));
        QVERIFY(form_has_value(h.http.seen[0].form, "sec-1"));
        QCOMPARE(h.http.seen[1].endpoint, Endpoint::validate);
        QCOMPARE(h.http.seen[1].request.method, std::string("GET"));
        QVERIFY(header_contains(h.http.seen[1].request, "app-1"));

        QCOMPARE(h.store.staged.size(), 1u);
        const auto &unit = h.store.staged[0];
        QCOMPARE(unit.guards.size(), 1u);
        QCOMPARE(unit.guards[0].first, Slot::application);
        QVERIFY(!unit.guards[0].second);
        QCOMPARE(unit.writes.size(), 1u);
        QCOMPARE(unit.writes[0].first, Slot::application);
        QCOMPARE(unit.writes[0].second, application_bytes("cid-A", "sec-1")); // app-1 is not stored
        QVERIFY(unit.authority);
        QCOMPARE(unit.authority->binding.session_ref, std::string("S1"));
        QCOMPARE(unit.authority->operation, Operation::configure_application);
        QVERIFY(!unit.authority->role);
        QVERIFY(unit.authority->require_fresh);
        QCOMPARE(h.http.count(Endpoint::revoke), 0);

        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].operation, Operation::configure_application);
        QCOMPARE(h.audit.facts[0].principal_ref, std::string("acct-1"));
        QVERIFY(!h.audit.facts[0].role);
        QCOMPARE(h.audit.facts[0].outcome, AuditOutcome::application_configured);
        QVERIFY(h.authority.current_calls >= 1); // the pre-check count is not contracted
        QCOMPARE(h.authority.unit_calls, 1);
        QCOMPARE(h.audit.facts[0].decision_ref, std::string("unit-1"));

        auto after = h.auth->guidance(context());
        QCOMPARE(after.state, ApplicationState::validated);
        QCOMPARE(after.client_id, std::optional<std::string>("cid-A"));
        QVERIFY(after.store_available);
        QVERIFY(after.client_id != std::optional<std::string>("sec-1") &&
                after.callback_url != std::optional<std::string>("sec-1"));
    }

    // C333-CB: submit reads the callback from its own context, not one guidance() saw.
    void CB01_submit_reads_its_own_context() {
        Harness h;
        h.auth->start();
        QVERIFY(h.auth->guidance(context()).callback_url);
        script_probe(h);
        const int loads = h.store.loads; // the startup load stays outside
        QVERIFY(refused_with(submit(h, false), Refusal::callback_unconfigured));
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
    }

    // C333-STAGE: a committed management unit without a decision is writer_terminal:
    // store_failed, store-unavailable, no audit fact.
    void STG01_committed_without_decision() {
        Harness h;
        h.auth->start();
        QVERIFY(h.auth->guidance(context()).store_available); // healthy before the unit
        script_probe(h);
        h.store.drop_decision = true;
        QVERIFY(refused_with(submit(h), Refusal::store_failed));
        QCOMPARE(h.http.seen.size(), 2u);
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.store.staged[0].outcome.result, StageResult::committed);
        QCOMPARE(h.audit.facts.size(), 0u);
        QVERIFY(!h.auth->guidance(context()).store_available);
    }

    // Ex. 6 (D2; 333.3; PR §3 authorize URL): exactly the six parameters.
    void EX06_authorize_url_parameters() {
        Harness h;
        h.stored_application();
        h.auth->start();
        // Registered in ex. 6's order; the URL carries the sorted bytes.
        h.auth->register_required_scopes(GrantRole::broadcaster, "eventsub",
                                         ScopeSet{{"chat:read", "bits:read"}});
        auto params = authorize_params(h.auth->begin_authorization(
            binding(), GrantRole::broadcaster, AuthorizationIntent::link, context()));
        std::multiset<std::string> names;
        for (const auto &[key, value] : params)
            names.insert(key);
        QCOMPARE(names, (std::multiset<std::string>{"client_id", "force_verify", "redirect_uri",
                                                    "response_type", "scope", "state"}));
        QCOMPARE(param(params, "client_id"), std::optional<std::string>("cid-A"));
        QCOMPARE(param(params, "force_verify"), std::optional<std::string>("true"));
        QCOMPARE(param(params, "redirect_uri"), std::optional<std::string>(callback_url));
        QCOMPARE(param(params, "response_type"), std::optional<std::string>("code"));
        QCOMPARE(param(params, "scope"), std::optional<std::string>("bits:read chat:read"));
        // C333-STATE: unpadded base64url of the attempt's 32 bytes, exactly 43 characters.
        QCOMPARE(h.states.issued.size(), 1u);
        QCOMPARE(param(params, "state"), std::optional<std::string>(state_fe_url));
        QCOMPARE(h.http.seen.size(), 0u);
    }

    // C333-STATE and state §7 step 4: a padded or standard-Base64 variant of the recorded state
    // matches no attempt: unknown_state, nothing consumed, no exchange, no write. The exact
    // state then still finds the attempt (step 8: authorization_not_completed, no I/O).
    void STATE01_encoding_variant_is_mismatch() {
        Harness h;
        h.stored_application();
        h.auth->start();
        QVERIFY(std::holds_alternative<std::string>(h.auth->begin_authorization(
            binding(), GrantRole::broadcaster, AuthorizationIntent::link, context())));
        const std::string padded = std::string(state_fe_url) + "%3D";
        const std::string standard =
            "%2Fv7%2B%2Fv7%2B%2Fv7%2B%2Fv7%2B%2Fv7%2B%2Fv7%2B%2Fv7%2B%2Fv7%2B"
            "%2Fv7%2B%2Fv7%2B%2Fv4";
        // C333-STATE's other forms: padded base64url, unpadded standard, padded standard.
        for (const auto &variant : {padded, standard, standard + "%3D"})
            QVERIFY(refused_with(h.auth->complete_callback({"code=c-1&state=" + variant}),
                                 Refusal::unknown_state));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(refused_with(
            h.auth->complete_callback({"error=access_denied&state=" + std::string(state_fe_url)}),
            Refusal::authorization_not_completed));
        QCOMPARE(h.http.seen.size(), 0u);
    }

    // Clarification C333-REG: per-role union over consumers; a consumer's call replaces its set.
    void REG_union_and_replace() {
        Harness h;
        h.stored_application();
        h.auth->start();
        // Consumer-order concatenation is unsorted in both steps, so the sort is pinned too.
        // chat:read is shared: it appears once, and survives c1's replace because c2 holds it.
        h.auth->register_required_scopes(GrantRole::broadcaster, "c1",
                                         ScopeSet{{"chat:read", "user:read:chat"}});
        h.auth->register_required_scopes(GrantRole::broadcaster, "c2",
                                         ScopeSet{{"bits:read", "chat:read"}});
        QCOMPARE(scope_of(h, GrantRole::broadcaster),
                 std::string("bits:read chat:read user:read:chat"));
        h.auth->register_required_scopes(GrantRole::broadcaster, "c1",
                                         ScopeSet{{"moderator:read:chatters"}});
        QCOMPARE(scope_of(h, GrantRole::broadcaster),
                 std::string("bits:read chat:read moderator:read:chatters"));
        QCOMPARE(scope_of(h, GrantRole::bot), std::string(""));
    }
};

QTEST_GUILESS_MAIN(TwitchSetup)
#include "setup_tests.moc"
