// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001: guidance, setup and the authorize URL (PR #960 ex. 1-7 with reading R333-P3, and the
// C333-REG, C333-CB, C333-STAGE, C333-STATE, C333-WB, C333-ADM, C333-UNREAD, C333-DUP and
// C333-UNLOADED rows; state §§3-4, §7; PR §3-§4). Since I3 the suite passes; new rows are red until
// their fix.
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

    // #1545, §4 Probe step 2. Keep duplicate members on the wire (C333-DUP).
    void setup_probe_forms_data() {
        QTest::addColumn<QString>("fields");
        QTest::addColumn<bool>("accepted");
        const auto row = [](const char *name, const char *fields, bool accepted) {
            QTest::newRow(name) << QString::fromLatin1(fields) << accepted;
        };
        row("absent_scopes_null", R"("scopes":null)", true);
        row("absent_scopes_empty", R"("scopes":[])", true);
        row("both_null_scopes_null", R"("user_id":null,"login":null,"scopes":null)", true);
        row("user_id_absent", R"("login":null,"scopes":[])", true);
        row("login_absent", R"("user_id":null,"scopes":[])", true);

        row("user_id_string", R"("user_id":"u-100","login":null,"scopes":[])", false);
        row("login_string", R"("user_id":null,"login":"caster","scopes":[])", false);
        row("user_id_twice", R"("user_id":null,"user_id":null,"login":null,"scopes":[])", false);
        row("login_twice", R"("user_id":null,"login":null,"login":null,"scopes":[])", false);
        row("scopes_null_twice", R"("scopes":null,"scopes":null)", false);
        row("scopes_empty_twice", R"("scopes":[],"scopes":[])", false);
        row("scopes_number", R"("user_id":null,"login":null,"scopes":7)", false);
        row("scopes_object", R"("user_id":null,"login":null,"scopes":{})", false);
        row("scopes_mixed", R"("user_id":null,"login":null,"scopes":["x",7])", false);
    }
    void setup_probe_forms() {
        QFETCH(QString, fields);
        QFETCH(bool, accepted);
        Harness h;
        h.auth->start();
        h.http.reply(Endpoint::token, 200, json({{"access_token", "\"app-1\""}}));
        h.http.reply(Endpoint::validate, 200,
                     R"({"client_id":"cid-A",)" + fields.toStdString() +
                         R"(,"expires_in":5011271})");
        const auto out = submit(h);
        if (!accepted) {
            QVERIFY(refused_with(out, Refusal::provider_unclassified));
            QCOMPARE(h.http.count(Endpoint::token), 1);
            QCOMPARE(h.http.count(Endpoint::validate), 1);
            QVERIFY(h.store.staged.empty());
            QVERIFY(!h.store.values.contains(Slot::application));
            QVERIFY(h.audit.facts.empty());
            return;
        }
        const auto *guidance = std::get_if<ApplicationGuidance>(&out);
        QVERIFY(guidance);
        QCOMPARE(guidance->state, ApplicationState::validated);
        QCOMPARE(guidance->client_id, std::optional<std::string>("cid-A"));
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.store.values.at(Slot::application), application_bytes("cid-A", "sec-1"));
        QCOMPARE(h.audit.facts.size(), 1u);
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
        // C333-STATE's other forms: padded base64url, unpadded standard, padded standard, and
        // a case-flipped base64url (C333P1-2).
        std::string flipped = state_fe_url;
        for (auto &c : flipped)
            c = c == 'v' ? 'V' : c;
        for (const auto &variant : {padded, standard, standard + "%3D", flipped})
            QVERIFY(refused_with(h.auth->complete_callback({"code=c-1&state=" + variant}),
                                 Refusal::unknown_state));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(refused_with(
            h.auth->complete_callback({"error=access_denied&state=" + std::string(state_fe_url)}),
            Refusal::authorization_not_completed));
        QCOMPARE(h.http.seen.size(), 0u);
    }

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
        QVERIFY(refused_with(submit(none, false), Refusal::callback_unconfigured));
        QCOMPARE(none.http.seen.size(), 0u);
        QCOMPARE(none.store.staged.size(), 0u);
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

    // Ex. 3 (V333-29, V333-30; PR §4 probe mapping; state §3 writer outcomes and restart).
    void EX03_probe_and_unit_failures_data() {
        QTest::addColumn<QString>("variant");
        for (auto v :
             {"cc_no_token", "cc_empty_token", "cc_number_token", "cc_oversized_token", "cc_401",
              "validate_scopes_string", "validate_scopes_missing", "validate_cid_b",
              "unit_rolled_back", "terminal_restart_missing", "terminal_restart_landed"})
            QTest::newRow(v) << QString::fromLatin1(v);
    }
    void EX03_probe_and_unit_failures() {
        QFETCH(QString, variant);
        const auto v = variant.toStdString();
        Harness h;
        h.auth->start();
        Refusal expected = Refusal::provider_unclassified;
        int validates = 1, stages = 0;
        if (v.starts_with("cc_")) {
            validates = 0;
            if (v == "cc_401")
                h.http.reply(Endpoint::token, 401, "{}");
            else
                h.http.reply(Endpoint::token, 200,
                             v == "cc_no_token"      ? json({{"token_type", "\"bearer\""}})
                             : v == "cc_empty_token" ? json({{"access_token", "\"\""}})
                             : v == "cc_number_token"
                                 ? json({{"access_token", "7"}})
                                 : json({{"access_token", "\"" + std::string(4097, 'a') + "\""}}));
        } else if (v == "validate_scopes_string") {
            script_probe(h, "\"x\"");
        } else if (v == "validate_scopes_missing") {
            h.http.reply(Endpoint::token, 200, json({{"access_token", "\"app-1\""}}));
            h.http.reply(Endpoint::validate, 200,
                         json({{"client_id", "\"cid-A\""},
                               {"login", "null"},
                               {"user_id", "null"},
                               {"expires_in", "5011271"}}));
        } else if (v == "validate_cid_b") {
            script_probe(h, "[]", "\"cid-B\"");
            expected = Refusal::client_mismatch;
        } else {
            script_probe(h);
            stages = 1;
            expected = Refusal::store_failed;
            h.store.stage_script.push_back(
                v == "unit_rolled_back" ? FakeStore::Scripted{StageResult::rolled_back}
                                        : FakeStore::Scripted{StageResult::writer_terminal,
                                                              v == "terminal_restart_landed"});
        }
        QVERIFY(refused_with(submit(h), expected));
        QCOMPARE(h.http.count(Endpoint::token), 1);
        QCOMPARE(h.http.count(Endpoint::validate), validates);
        QCOMPARE(static_cast<int>(h.store.staged.size()), stages);
        QCOMPARE(h.audit.facts.size(), 0u);
        if (!v.starts_with("terminal_")) {
            QVERIFY(!h.store.values.contains(Slot::application));
            QVERIFY(h.auth->guidance(context()).store_available);
            return;
        }
        QVERIFY(!h.auth->guidance(context()).store_available); // store-unavailable (WT09)
        const auto requests = h.http.seen.size();
        h.make().start();
        auto g = h.auth->guidance(context());
        QVERIFY(g.store_available);
        QCOMPARE(g.state, v == "terminal_restart_landed" ? ApplicationState::validated
                                                         : ApplicationState::absent);
        QCOMPARE(h.http.seen.size(), requests); // nothing replayed
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.audit.facts.size(), 0u);
    }

    // Ex. 4 (333.10; l.347, l.348): fresh authentication at the pre-check and in the unit.
    void EX04_fresh_authentication() {
        Harness h;
        h.auth->start();
        const int loads = h.store.loads;
        h.authority.sessions["S1"].fresh = false;
        script_probe(h);
        QVERIFY(refused_with(submit(h), Refusal::denied));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QCOMPARE(h.store.loads, loads);

        Harness lapse;
        lapse.auth->start();
        lapse.store.on_unit_entry = [&] { lapse.authority.sessions["S1"].fresh = false; };
        script_probe(lapse);
        QVERIFY(refused_with(submit(lapse), Refusal::denied));
        QCOMPARE(lapse.http.seen.size(), 2u);
        QCOMPARE(lapse.store.staged.size(), 1u);
        QCOMPARE(lapse.store.staged[0].outcome.result, StageResult::denied);
        QVERIFY(!lapse.store.values.contains(Slot::application));
        QCOMPARE(lapse.audit.facts.size(), 0u);
    }

    // Ex. 5 (l.486; PR §4).
    void EX05_begin_preconditions() {
        Harness h;
        h.stored_application();
        h.auth->start();
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context(false)),
                             Refusal::callback_unconfigured));
        Harness bare;
        bare.auth->start();
        QVERIFY(refused_with(bare.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                            AuthorizationIntent::link, context()),
                             Refusal::application_missing));
        QCOMPARE(h.http.seen.size() + bare.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size() + bare.store.staged.size(), 0u);
    }

    // C333-WB (333.31): a not_started unit is recoverable and leaves the service admitted; a
    // closed writer is reported by the next unit (writer_unavailable: store-unavailable, after
    // which management calls refuse before any I/O). The seam half is M03 in store_outcome_tests.
    void WB01_begin_failure_then_closed_writer() {
        Harness h;
        h.auth->start();
        script_probe(h);
        h.store.stage_script.push_back({StageResult::not_started});
        QVERIFY(refused_with(submit(h), Refusal::store_failed));
        QVERIFY(h.auth->guidance(context()).store_available);
        script_probe(h);
        h.store.stage_script.push_back({StageResult::writer_unavailable});
        QVERIFY(refused_with(submit(h), Refusal::store_failed));
        QCOMPARE(h.http.seen.size(), 4u); // still admitted: the second submit probed again
        QCOMPARE(h.store.staged.size(), 2u);
        QVERIFY(!h.auth->guidance(context()).store_available);
        script_probe(h);
        const int loads = h.store.loads; // before any I/O: no HTTP, no unit, no store read
        QVERIFY(refused_with(submit(h), Refusal::store_failed));
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.http.seen.size(), 4u);
        QCOMPARE(h.store.staged.size(), 2u);
        QCOMPARE(h.audit.facts.size(), 0u);
    }

    // C333-ADM (333.33): a not_started unit (queue_full) is never retried inside the same call
    // (state §3: management units are "never held or retried"). An internal retry would reach
    // the fake's default commit. The seam half is M13 in store_outcome_tests.
    void ADM01_queue_full_not_retried() {
        Harness h;
        h.auth->start();
        script_probe(h);
        h.store.stage_script.push_back({StageResult::not_started});
        QVERIFY(refused_with(submit(h), Refusal::store_failed));
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(h.http.seen.size(), 2u);
        QVERIFY(!h.store.values.contains(Slot::application));
        QCOMPARE(h.audit.facts.size(), 0u);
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

    // C333-UNREAD (1)-(2) (advisor 333.39): an application slot that fails #270 loading, or that
    // #270 reads but TWA1 decoding refuses (records V7: V1 plus one trailing byte), is unreadable:
    // guidance `unreadable` with the store available, installation `unknown`, and submit and
    // begin refuse credential_unreadable before any I/O: no HTTP request, no unit and no store
    // read (V1102-1). The record is preserved.
    void UNR01_unreadable_application_data() {
        QTest::addColumn<bool>("decode_refused");
        QTest::newRow("load_error") << false;
        QTest::newRow("decode_refused") << true;
    }
    void UNR01_unreadable_application() {
        QFETCH(bool, decode_refused);
        Harness h;
        auto stored = application_bytes("cid-A", "sec-1");
        if (decode_refused)
            stored.push_back(0x00);
        else
            h.store.unreadable.insert(Slot::application);
        h.store.values[Slot::application] = stored;
        h.auth->start();
        const auto g = h.auth->guidance(context());
        QCOMPARE(g.state, ApplicationState::unreadable);
        QVERIFY(g.store_available);
        QCOMPARE(h.auth->report(GrantRole::broadcaster).installation,
                 subathon::server::ConnectorInstallation::unknown);
        script_probe(h);
        const int loads = h.store.loads; // the startup load stays outside (V1102-1)
        QVERIFY(refused_with(submit(h), Refusal::credential_unreadable));
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context()),
                             Refusal::credential_unreadable));
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QCOMPARE(h.store.values.at(Slot::application), stored);
        QCOMPARE(h.audit.facts.size(), 0u);
    }

    // C333-DUP (advisor 333.39): a client-credentials body that repeats `access_token` is
    // inadmissible, even with equal values: provider_unclassified with no validate request
    // (state §4 Probe step 1).
    void DUP02_token_body_duplicate_member() {
        Harness h;
        h.auth->start();
        h.http.reply(Endpoint::token, 200,
                     json({{"access_token", "\"app-1\""}, {"access_token", "\"app-1\""}}));
        QVERIFY(refused_with(submit(h), Refusal::provider_unclassified));
        QCOMPARE(h.http.count(Endpoint::token), 1);
        QCOMPARE(h.http.count(Endpoint::validate), 0);
        QCOMPARE(h.store.staged.size(), 0u);
        QCOMPARE(h.audit.facts.size(), 0u);
    }

    // C333-UNLOADED (advisor 333.42): a validated application is stored, but the start-up load
    // fails, so no clean committed load has read the slot. Guidance is `unknown`, with the store
    // available after load_failed (retried) and unavailable after writer_terminal (§3); the
    // installation projects `unknown`; submit and begin refuse store_failed after the pre-check
    // and before any I/O (no HTTP request, no unit, no store read), never application_missing.
    void UNL01_unloaded_application_data() {
        QTest::addColumn<bool>("terminal");
        QTest::newRow("load_failed") << false;
        QTest::newRow("writer_terminal") << true;
    }
    void UNL01_unloaded_application() {
        QFETCH(bool, terminal);
        Harness h;
        h.stored_application();
        h.store.load_hook = [terminal]() -> std::optional<LoadFailure> {
            return terminal ? LoadFailure::writer_terminal : LoadFailure::load_failed;
        };
        h.auth->start();
        const auto g = h.auth->guidance(context());
        QCOMPARE(g.state, ApplicationState::unknown);
        QCOMPARE(g.store_available, !terminal);
        QCOMPARE(h.auth->report(GrantRole::broadcaster).installation,
                 subathon::server::ConnectorInstallation::unknown);
        script_probe(h);
        const int loads = h.store.loads;
        QVERIFY(refused_with(submit(h), Refusal::store_failed));
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context()),
                             Refusal::store_failed));
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.staged.size(), 0u);
        QCOMPARE(h.authority.current_calls, 2); // one pre-check each, before both refusals (T333I3-3)
        QCOMPARE(h.audit.facts.size(), 0u);
    }

    // C333-UNLOADED, last sentence (T333I3-4; a pinning row): after a start-up load_failed, the
    // next clean load in maintain() replaces the unknown application with the loaded state:
    // guidance `validated`, installation `validated`, and begin_authorization returns a URL.
    void UNL02_clean_reload_replaces_unknown() {
        Harness h;
        h.stored_application();
        bool fail = true;
        h.store.load_hook = [&fail]() -> std::optional<LoadFailure> {
            return fail ? std::optional(LoadFailure::load_failed) : std::nullopt;
        };
        h.auth->start();
        QCOMPARE(h.auth->guidance(context()).state, ApplicationState::unknown);
        fail = false;
        h.auth->maintain();
        const auto g = h.auth->guidance(context());
        QCOMPARE(g.state, ApplicationState::validated);
        QCOMPARE(g.client_id, std::optional<std::string>("cid-A"));
        QVERIFY(g.store_available);
        QCOMPARE(h.auth->report(GrantRole::broadcaster).installation,
                 subathon::server::ConnectorInstallation::validated);
        QVERIFY(std::holds_alternative<std::string>(h.auth->begin_authorization(
            binding(), GrantRole::broadcaster, AuthorizationIntent::link, context())));
        QCOMPARE(h.http.seen.size(), 0u);
    }
};

QTEST_GUILESS_MAIN(TwitchSetup)
#include "setup_tests.moc"
