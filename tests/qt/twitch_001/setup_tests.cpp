// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR1: guidance, first setup and the authorize URL (PR #960 ex. 1, 2, 6, 7, the
// C333-REG and R333-P3 rows; state §§3-4, §7; PR §3). Intended red until the implementation.
// Ex. 3-5 are PR2 rows (800-line cap).
#include "fixture.hpp"
#include <QByteArray>

using namespace twitch_test;

namespace {
// submit_application takes no setup context, so the configured callback URL reaches the
// service through guidance(context) (open reading Q-CB in the PR body; state §4 Callback URL).
void configure_callback(Harness &h) { (void)h.auth->guidance(context()); }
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
Outcome<ApplicationGuidance> submit(Harness &h, std::string_view client_id = "cid-A",
                                    std::string_view secret = "sec-1") {
    return h.auth->submit_application(binding(), client_id, bytes_of(secret));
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
    // Ex. 1 (l.486; state §4 Callback URL).
    void EX01_guidance_echoes_callback() {
        Harness h;
        h.auth->start();
        auto g = h.auth->guidance(context());
        QCOMPARE(g.callback_url, std::optional<std::string>(callback_url));
        QCOMPARE(g.state, ApplicationState::absent);
        QVERIFY(!g.client_id);
        QVERIFY(g.store_available);

        Harness none;
        none.auth->start();
        QVERIFY(!none.auth->guidance(context(false)).callback_url);
        script_probe(none);
        QVERIFY(refused_with(submit(none), Refusal::callback_unconfigured));
        QCOMPARE(none.http.seen.size(), 0u);
        QCOMPARE(none.store.staged.size(), 0u);
    }

    // Ex. 2 (l.486; D2, D3; V333-29): probe, one unit guarded as missing, audit (V333-39 part:
    // application_configured, not "confirmed").
    void EX02_first_setup_data() {
        QTest::addColumn<QString>("scopes");
        QTest::newRow("scopes_empty") << QStringLiteral("[]");
        QTest::newRow("scopes_duplicate") << QStringLiteral("[\"x\",\"x\"]");
    }
    void EX02_first_setup() {
        QFETCH(QString, scopes);
        Harness h;
        h.auth->start();
        configure_callback(h);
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

        auto after = h.auth->guidance(context());
        QCOMPARE(after.state, ApplicationState::validated);
        QCOMPARE(after.client_id, std::optional<std::string>("cid-A"));
        QVERIFY(after.client_id != std::optional<std::string>("sec-1") &&
                after.callback_url != std::optional<std::string>("sec-1"));
    }

    // Reading R333-P3 (advisor 333.29): the audit decision_ref is the in-unit decision's.
    void RP3_audit_decision_ref_from_unit() {
        Harness h;
        h.auth->start();
        configure_callback(h);
        script_probe(h);
        QVERIFY(std::holds_alternative<ApplicationGuidance>(submit(h)));
        QVERIFY(h.authority.current_calls >= 1);
        QCOMPARE(h.authority.unit_calls, 1);
        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].decision_ref, std::string("unit-1"));
    }

    // Ex. 6 (D2; 333.3; PR §3 authorize URL): exactly the six parameters.
    void EX06_authorize_url_parameters() {
        Harness h;
        h.stored_application();
        h.auth->start();
        h.auth->register_required_scopes(GrantRole::broadcaster, "eventsub",
                                         ScopeSet{{"bits:read", "chat:read"}});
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
        // State §7: base64url of the attempt's 32 random bytes (padding not contracted).
        QCOMPARE(h.states.issued.size(), 1u);
        auto state = QByteArray::fromStdString(param(params, "state").value_or(""));
        while (state.endsWith('='))
            state.chop(1);
        auto raw = QByteArray(reinterpret_cast<const char *>(h.states.issued[0].data()), 32);
        QCOMPARE(state,
                 raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
        QCOMPARE(h.http.seen.size(), 0u);
    }

    // Ex. 7 (333.16): no registered scope gives `scope=` present and empty; the begin proceeds.
    void EX07_empty_scope_present() {
        Harness h;
        h.stored_application();
        h.auth->start();
        auto out = h.auth->begin_authorization(binding(), GrantRole::bot, AuthorizationIntent::link,
                                               context());
        auto *url = std::get_if<std::string>(&out);
        QVERIFY(url);
        const auto query = url->substr(url->find('?') + 1);
        QVERIFY(("&" + query + "&").find("&scope=&") != std::string::npos);
        QCOMPARE(param(decode_params(query), "scope"), std::optional<std::string>(""));
    }

    // Clarification C333-REG: per-role union over consumers; a consumer's call replaces its set.
    void REG_union_and_replace() {
        Harness h;
        h.stored_application();
        h.auth->start();
        h.auth->register_required_scopes(GrantRole::broadcaster, "c1",
                                         ScopeSet{{"bits:read", "chat:read"}});
        h.auth->register_required_scopes(GrantRole::broadcaster, "c2",
                                         ScopeSet{{"chat:read", "user:read:chat"}});
        QCOMPARE(scope_of(h, GrantRole::broadcaster),
                 std::string("bits:read chat:read user:read:chat"));
        h.auth->register_required_scopes(GrantRole::broadcaster, "c1", ScopeSet{});
        QCOMPARE(scope_of(h, GrantRole::broadcaster), std::string("chat:read user:read:chat"));
        QCOMPARE(scope_of(h, GrantRole::bot), std::string(""));
    }
};

QTEST_GUILESS_MAIN(TwitchSetup)
#include "setup_tests.moc"
