// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001b (#965) T2: optional sign-in (App §4 at b3312e9f; A17, A19-A30; the refusal
// precedence of App l.174-176 over PR #960 §4). Intentional red against stub.cpp until the
// implementation. Case table, sweep and near-miss probes: the T2 README.
#include "app_fixture.hpp"

using namespace twitch_test;

namespace {
const std::vector<Slot> cleanup_slots{Slot::broadcaster, Slot::bot, Slot::app_token};
// The T1 harness over the #965 constructor with `availability` (tests only pass `available`).
struct SignInHarness : AppHarness {
    explicit SignInHarness(bool consumer = false,
                           SignInAvailability availability = SignInAvailability::available)
        : AppHarness(false) {
        auth.reset();
        auth = std::make_unique<Authorization>(http, clock, states, store, authority, observer,
                                               audit, app, availability);
        if (consumer)
            auth->register_app_token_consumer("c-app");
    }
};
// begin_sign_in with binding `bind-1`; the attempt's state, "" when refused.
std::string sign_in(Harness &h) {
    auto out = h.auth->begin_sign_in(bytes_of("bind-1"), context());
    auto *url = std::get_if<std::string>(&out);
    if (!url || url->find('?') == std::string::npos)
        return {};
    return param(decode_params(url->substr(url->find('?') + 1)), "state").value_or("");
}
std::string with_state(const std::string &state) { return "code=c-1&state=" + state; }
// The two-argument complete_callback; `binding` nullopt is a request without one.
Outcome<CallbackResult> complete(Harness &h, const std::string &query,
                                 std::optional<std::string> binding = "bind-1") {
    const auto bytes = bytes_of(binding.value_or(""));
    std::optional<std::span<const unsigned char>> view;
    if (binding)
        view = std::span<const unsigned char>(bytes);
    return h.auth->complete_callback({query}, view);
}
// A D3 validate body for sign-in: `cid-A`, user `u-500`, login `viewer`, the empty scope set;
// one field's raw JSON replaced, or left out when `raw` is empty (as body_with).
std::string signin_body(std::string_view field = {}, std::string_view raw = {}) {
    const std::pair<std::string_view, std::string_view> base[] = {{"client_id", "\"cid-A\""},
                                                                  {"user_id", "\"u-500\""},
                                                                  {"login", "\"viewer\""},
                                                                  {"scopes", "[]"},
                                                                  {"expires_in", "5011271"}};
    std::string out = "{";
    for (const auto &[key, value] : base)
        if (const auto v = key == field ? raw : value; !v.empty())
            out += (out.size() > 1 ? ",\"" : "\"") + std::string(key) + "\":" + std::string(v);
    return out + "}";
}
// Exchange 200 with `token`; validate of `token` returns signin_body().
void sign_in_ok(Harness &h, const std::string &token = "sg-1") {
    h.http.reply(Endpoint::token, 200, json({{"access_token", "\"" + token + "\""}}));
    h.http.validate_by_token[token] = HttpResponse{200, {}, signin_body()};
}
bool identity(const Outcome<CallbackResult> &out) {
    const auto *result = std::get_if<CallbackResult>(&out);
    const auto *id = result ? std::get_if<VerifiedTwitchIdentity>(result) : nullptr;
    return id && id->user_id == "u-500" && id->login == "viewer";
}
// Revoke requests (POST) whose decoded form is exactly {client_id cid-A, token `token`} (D5).
int revokes_of(const Harness &h, std::string_view token) {
    int n = 0;
    for (const auto &s : h.http.seen) {
        auto form = s.form;
        std::ranges::sort(form);
        n += s.endpoint == Endpoint::revoke && s.request.method == "POST" &&
             form == Params{{"client_id", "cid-A"}, {"token", std::string(token)}};
    }
    return n;
}
// A credential change whose unit ends writer_unavailable: store-unavailable (State l.132).
void store_unavailable(Harness &h) {
    h.http.reply(Endpoint::token, 200, json({{"access_token", "\"probe-1\""}}));
    h.http.validate_by_token["probe-1"] = HttpResponse{200, {}, app_body()};
    h.store.stage_script.push_back({StageResult::writer_unavailable});
    h.auth->submit_application(binding(), "cid-A", bytes_of("sec-2"), context());
}
// One single-call callback case: the query ($ = the state), the binding ("-" = none), a fault,
// the exchange and validate replies (status 0 = outcome_unknown), the refusal, the requests of
// that call, and whether the attempt is consumed.
struct Case {
    const char *name, *query, *binding;
    int fault; // 1 store-unavailable, 2 TTL elapsed, 3 elapsed unknown, 4 client cid-B,
               // 5 UTC lost at validate, 6 a 5000-byte code, 7 a 9000-byte query
    int xstatus;
    const char *xbody; // "" = {"access_token":"sg-1"}; "long" = a 4097-byte access_token
    int vstatus;
    const char *vfield, *vraw;
    Refusal refusal;
    int requests;
    bool consumed;
};
constexpr const char *ok = "code=c-1&state=$";
constexpr Case cases[] = {
    {"code_5000_bytes", ok, "bind-1", 6, 200, "", 200, "", "", Refusal::resource_limit, 0, false},
    {"query_9000_bytes", ok, "bind-1", 7, 200, "", 200, "", "", Refusal::resource_limit, 0, false},
    {"duplicate_code", "code=c-1&code=c-2&state=$", "bind-1", 0, 200, "", 200, "", "",
     Refusal::invalid_input, 0, false},
    {"empty_code", "code=&state=$", "bind-1", 0, 200, "", 200, "", "", Refusal::invalid_input, 0,
     false},
    {"bounds_before_store_unavailable", "code=&state=$", "bind-1", 1, 200, "", 200, "", "",
     Refusal::invalid_input, 0, false},
    {"A29_store_unavailable", ok, "bind-1", 1, 200, "", 200, "", "", Refusal::store_failed, 0,
     false},
    {"A29_store_unavailable_unknown_state", "code=c-1&state=nope", "bind-1", 1, 200, "", 200, "",
     "", Refusal::store_failed, 0, false},
    {"state_missing", "code=c-1", "bind-1", 0, 200, "", 200, "", "", Refusal::unknown_state, 0,
     false},
    {"state_unknown", "code=c-1&state=nope", "bind-1", 0, 200, "", 200, "", "",
     Refusal::unknown_state, 0, false},
    {"unknown_state_before_binding", "code=c-1&state=nope", "bind-2", 0, 200, "", 200, "", "",
     Refusal::unknown_state, 0, false},
    {"ttl_elapsed", ok, "bind-1", 2, 200, "", 200, "", "", Refusal::attempt_expired, 0, true},
    {"elapsed_unknown", ok, "bind-1", 3, 200, "", 200, "", "", Refusal::attempt_expired, 0, true},
    {"expired_before_binding", ok, "bind-2", 2, 200, "", 200, "", "", Refusal::attempt_expired, 0,
     true},
    {"A27_binding_absent", ok, "-", 0, 200, "", 200, "", "", Refusal::binding_mismatch, 0, true},
    {"A27_binding_other", ok, "bind-2", 0, 200, "", 200, "", "", Refusal::binding_mismatch, 0,
     true},
    {"A27_binding_longer", ok, "bind-10", 0, 200, "", 200, "", "", Refusal::binding_mismatch, 0,
     true},
    {"A27_binding_prefix", ok, "bind-", 0, 200, "", 200, "", "", Refusal::binding_mismatch, 0,
     true},
    {"binding_before_error", "error=access_denied&state=$", "bind-2", 0, 200, "", 200, "", "",
     Refusal::binding_mismatch, 0, true},
    {"error", "error=access_denied&state=$", "bind-1", 0, 200, "", 200, "", "",
     Refusal::authorization_not_completed, 0, true},
    {"code_missing", "state=$", "bind-1", 0, 200, "", 200, "", "",
     Refusal::authorization_not_completed, 0, true},
    {"error_before_client_change", "error=access_denied&state=$", "bind-1", 4, 200, "", 200, "", "",
     Refusal::authorization_not_completed, 0, true},
    {"client_changed", ok, "bind-1", 4, 200, "", 200, "", "", Refusal::stale_application, 0, true},
    {"exchange_outcome_unknown", ok, "bind-1", 0, 0, "", 200, "", "", Refusal::transport, 1, true},
    {"exchange_400", ok, "bind-1", 0, 400, "", 200, "", "", Refusal::provider_unclassified, 1,
     true},
    {"A28_id_token_only", ok, "bind-1", 0, 200, "{\"id_token\":\"idt-1\"}", 200, "", "",
     Refusal::provider_unclassified, 1, true},
    {"access_token_4097_bytes", ok, "bind-1", 0, 200, "long", 200, "", "",
     Refusal::provider_unclassified, 1, true},
    {"access_token_empty", ok, "bind-1", 0, 200, "{\"access_token\":\"\"}", 200, "", "",
     Refusal::provider_unclassified, 1, true},
    {"validate_outcome_unknown", ok, "bind-1", 0, 200, "", 0, "", "", Refusal::transport, 2, true},
    {"validate_401", ok, "bind-1", 0, 200, "", 401, "", "", Refusal::provider_unclassified, 2,
     true},
    {"validate_503", ok, "bind-1", 0, 200, "", 503, "", "", Refusal::provider_unclassified, 2,
     true},
    {"validate_clock_unknown", ok, "bind-1", 5, 200, "", 200, "", "", Refusal::clock_unavailable, 2,
     true},
    {"validate_cid_B", ok, "bind-1", 0, 200, "", 200, "client_id", "\"cid-B\"",
     Refusal::client_mismatch, 2, true},
    {"A21_scopes_chat_read", ok, "bind-1", 0, 200, "", 200, "scopes", "[\"chat:read\"]",
     Refusal::scope_mismatch, 2, true},
    {"validate_user_id_null", ok, "bind-1", 0, 200, "", 200, "user_id", "null",
     Refusal::provider_unclassified, 2, true},
    {"validate_login_missing", ok, "bind-1", 0, 200, "", 200, "login", "",
     Refusal::provider_unclassified, 2, true},
    {"validate_expires_in_0", ok, "bind-1", 0, 200, "", 200, "expires_in", "0",
     Refusal::provider_unclassified, 2, true},
};
// A17: a same-pair submission, begin_authorization and a broadcaster callback each admitted.
bool slice1_admitted(AppHarness &h) {
    h.http.reply(Endpoint::token, 200, json({{"access_token", "\"probe-1\""}}));
    h.http.validate_by_token["probe-1"] = HttpResponse{200, {}, app_body()};
    const bool submitted = std::holds_alternative<ApplicationGuidance>(
        h.auth->submit_application(binding(), "cid-A", bytes_of("sec-1"), context()));
    const auto state = begin(h, GrantRole::broadcaster);
    link_ok(h, "u-100");
    return submitted && !state.empty() && std::holds_alternative<GrantHealth>(cb(h, state));
}
} // namespace

class TwitchSignIn : public QObject {
    Q_OBJECT
  private slots:
    // A19, A20's bounds and the begin_sign_in sweep (333.16; App l.165-176; PR #960 §4): one
    // invalid input per row over SignInAvailability and ApplicationState, then pairs for the
    // order bounds → sign_in_unavailable → callback_unconfigured → application: each application
    // input after callback_unconfigured, absent and unknown after sign_in_unavailable, and
    // store-unavailable after the bounds. PENDING_limit_after_application pairs the application
    // with the pending limit. Every call makes no I/O and no load; a refusal draws no state.
    void BEGIN_refusal_sweep_data() {
        QTest::addColumn<int>("availability"); // 0 #965 unavailable, 1 available, 2 slice-1 ctor
        QTest::addColumn<int>("binding");      // its length in bytes
        QTest::addColumn<bool>("callback");
        QTest::addColumn<int>("application"); // 0 V1, 1 absent, 2 unreadable, 3 unknown, 4 store
        QTest::addColumn<int>("refusal");     // -1: a URL
        const auto row = [](const char *name, int a, int b, bool c, int app, int r) {
            QTest::newRow(name) << a << b << c << app << r;
        };
        row("binding_1_byte", 1, 1, true, 0, -1);
        row("binding_64_bytes", 1, 64, true, 0, -1);
        row("binding_65_bytes", 1, 65, true, 0, int(Refusal::resource_limit));
        row("binding_empty", 1, 0, true, 0, int(Refusal::invalid_input));
        row("A19_production", 0, 6, true, 0, int(Refusal::sign_in_unavailable));
        row("A19_slice1_constructor", 2, 6, true, 0, int(Refusal::sign_in_unavailable));
        row("callback_unconfigured", 1, 6, false, 0, int(Refusal::callback_unconfigured));
        row("application_absent", 1, 6, true, 1, int(Refusal::application_missing));
        row("application_unreadable", 1, 6, true, 2, int(Refusal::credential_unreadable));
        row("application_unknown", 1, 6, true, 3, int(Refusal::store_failed));
        row("store_unavailable", 1, 6, true, 4, int(Refusal::store_failed));
        row("bounds_before_unavailable", 0, 65, true, 0, int(Refusal::resource_limit));
        row("empty_before_unavailable", 0, 0, true, 0, int(Refusal::invalid_input));
        row("unavailable_before_callback", 0, 6, false, 0, int(Refusal::sign_in_unavailable));
        row("unavailable_before_application", 0, 6, true, 1, int(Refusal::sign_in_unavailable));
        row("callback_before_application", 1, 6, false, 1, int(Refusal::callback_unconfigured));
        row("callback_before_unreadable", 1, 6, false, 2, int(Refusal::callback_unconfigured));
        row("callback_before_unknown", 1, 6, false, 3, int(Refusal::callback_unconfigured));
        row("callback_before_store_unavailable", 1, 6, false, 4,
            int(Refusal::callback_unconfigured));
        row("unavailable_before_unknown", 0, 6, true, 3, int(Refusal::sign_in_unavailable));
        row("bounds_before_store_unavailable", 1, 65, true, 4, int(Refusal::resource_limit));
    }
    void BEGIN_refusal_sweep() {
        QFETCH(int, availability);
        QFETCH(int, binding);
        QFETCH(bool, callback);
        QFETCH(int, application);
        QFETCH(int, refusal);
        SignInHarness h(false, availability == 1
                                   ? SignInAvailability::available
                                   : SignInAvailability::unavailable_until_live_check);
        if (availability == 2)
            h.make();
        if (application != 1)
            h.stored_application();
        if (application == 2)
            h.store.unreadable.insert(Slot::application);
        if (application == 4)
            h.store.load_hook = [] { return std::optional(LoadFailure::writer_unavailable); };
        if (application != 3)
            h.auth->start();
        QCOMPARE(h.auth->sign_in_availability(),
                 availability == 1 ? SignInAvailability::available
                                   : SignInAvailability::unavailable_until_live_check);
        const auto loads = h.store.loads;
        const auto out = h.auth->begin_sign_in(bytes_of(std::string(std::size_t(binding), 'b')),
                                               context(callback));
        QCOMPARE(h.store.loads, loads);
        QVERIFY(h.http.seen.empty());
        if (refusal >= 0) {
            QVERIFY(refused_with(out, Refusal(refusal)));
            QVERIFY(h.states.issued.empty());
            return;
        }
        QVERIFY(std::holds_alternative<std::string>(out));
        QCOMPARE(h.states.issued.size(), 1u);
    }
    // A20 (333.16; D2; App l.177-179): the URL carries exactly client_id, redirect_uri,
    // response_type=code, `scope=` present and empty, and the first drawn state; no
    // force_verify. 32 attempts stay pending: a 33rd refuses resource_limit, and the first is
    // still completed afterwards.
    void A20_url_and_pending_limit() {
        SignInHarness h;
        h.stored_application();
        h.auth->start();
        const auto out = h.auth->begin_sign_in(bytes_of("bind-1"), context());
        const auto *url = std::get_if<std::string>(&out);
        QVERIFY(url && url->find('?') != std::string::npos);
        QCOMPARE(url->substr(0, url->find('?')),
                 std::string("https://id.twitch.tv/oauth2/authorize"));
        const auto query = url->substr(url->find('?') + 1);
        auto params = decode_params(query);
        std::ranges::sort(params);
        QVERIFY(params == (Params{{"client_id", "cid-A"},
                                  {"redirect_uri", callback_url},
                                  {"response_type", "code"},
                                  {"scope", ""},
                                  {"state", state_fe_url}}));
        QVERIFY(("&" + query + "&").find("&scope=&") != std::string::npos); // present, empty
        for (int i = 1; i < 32; ++i)
            QVERIFY(!sign_in(h).empty());
        QVERIFY(refused_with(h.auth->begin_sign_in(bytes_of("bind-1"), context()),
                             Refusal::resource_limit));
        QVERIFY(h.http.seen.empty());
        sign_in_ok(h);
        QVERIFY(identity(complete(h, with_state(state_fe_url))));
    }
    // App l.170-173: the application step precedes the pending limit. With 32 attempts pending,
    // a credential change ends `stale` and its reload fails, so the application is unknown: the
    // next begin_sign_in refuses store_failed, not resource_limit.
    void PENDING_limit_after_application() {
        SignInHarness h;
        h.stored_application();
        h.auth->start();
        for (int i = 0; i < 32; ++i)
            QVERIFY(!sign_in(h).empty());
        h.http.reply(Endpoint::token, 200, json({{"access_token", "\"probe-1\""}}));
        h.http.validate_by_token["probe-1"] = HttpResponse{200, {}, app_body()};
        h.store.stage_script.push_back({StageResult::stale});
        h.store.load_hook = [&h]() -> std::optional<LoadFailure> {
            if (h.store.staged.empty())
                return std::nullopt;
            return LoadFailure::load_failed;
        };
        h.auth->submit_application(binding(), "cid-A", bytes_of("sec-2"), context());
        QCOMPARE(h.store.staged.size(), 1u);
        QVERIFY(refused_with(h.auth->begin_sign_in(bytes_of("bind-1"), context()),
                             Refusal::store_failed));
    }
    // A21 (l.339; App l.183-193): with its binding, the callback exchanges once with the recorded
    // redirect_uri and code, validates sg-1 once and returns u-500/viewer; zero authority calls,
    // zero stage calls, no audit. Its cleanup is CLEANUP's A21 row.
    void A21_identity() {
        SignInHarness h;
        h.stored_application();
        h.auth->start();
        const auto state = sign_in(h);
        sign_in_ok(h);
        QVERIFY(identity(complete(h, with_state(state))));
        QCOMPARE(h.http.seen.size(), 2u);
        QCOMPARE(h.http.seen[0].endpoint, Endpoint::token);
        QCOMPARE(h.http.seen[0].request.url, std::string("https://id.twitch.tv/oauth2/token"));
        auto form = h.http.seen[0].form;
        std::ranges::sort(form);
        QVERIFY(form == (Params{{"client_id", "cid-A"},
                                {"client_secret", "sec-1"},
                                {"code", "c-1"},
                                {"grant_type", "authorization_code"},
                                {"redirect_uri", callback_url}}));
        QCOMPARE(h.http.seen[0].request.method, std::string("POST"));
        QCOMPARE(validations(h, "sg-1"), 1);
        QCOMPARE(h.authority.current_calls + h.authority.unit_calls, 0);
        QVERIFY(h.store.staged.empty() && h.audit.facts.empty());
    }
    // A27-A30 and the callback sweep (App l.180-193, l.174-176; State §7 steps 1-4, 6-9; PR
    // #960 §4 callback mapping): one call per row with one invalid input, then adjacent pairs
    // of the order; the refusal and that call's requests are exact. Afterwards the right
    // callback gets unknown_state exactly when the attempt was consumed, and every row that
    // reached validate queues sg-1 for cleanup (one revoke).
    void CALLBACK_refusal_sweep_data() {
        QTest::addColumn<int>("row");
        for (int i = 0; i < int(std::size(cases)); ++i)
            QTest::newRow(cases[i].name) << i;
    }
    void CALLBACK_refusal_sweep() {
        QFETCH(int, row);
        const auto &c = cases[row];
        SignInHarness h;
        h.stored_application();
        h.auth->start();
        const auto state = sign_in(h);
        QVERIFY(!state.empty());
        if (c.fault == 1)
            store_unavailable(h);
        if (c.fault == 2)
            *h.clock.elapsed += 600000;
        if (c.fault == 3)
            h.clock.elapsed.reset();
        if (c.fault == 4) { // a committed change of the application to cid-B
            h.http.reply(Endpoint::token, 200, json({{"access_token", "\"probe-1\""}}));
            h.http.validate_by_token["probe-1"] =
                HttpResponse{200, {}, body_with("client_id", "\"cid-B\"")};
            QVERIFY(std::holds_alternative<ApplicationGuidance>(
                h.auth->submit_application(binding(), "cid-B", bytes_of("sec-1"), context())));
        }
        if (c.fault == 5)
            h.http.on_exchange = [&h](const HttpRequest &r) {
                if (endpoint_of(r.url) == Endpoint::validate)
                    h.clock.utc.reset();
            };
        const std::string xbody = c.xbody;
        if (!c.xstatus)
            h.http.fail(Endpoint::token, TransportFailure::outcome_unknown);
        else
            h.http.reply(Endpoint::token, c.xstatus,
                         xbody.empty() ? json({{"access_token", "\"sg-1\""}})
                         : xbody == "long"
                             ? json({{"access_token", "\"" + std::string(4097, 's') + "\""}})
                             : xbody);
        if (!c.vstatus)
            h.http.fail(Endpoint::validate, TransportFailure::outcome_unknown);
        else
            h.http.reply(Endpoint::validate, c.vstatus, signin_body(c.vfield, c.vraw));
        std::string query = c.query;
        if (const auto at = query.find('$'); at != std::string::npos)
            query.replace(at, 1, state);
        if (c.fault == 6)
            query = "code=" + std::string(5000, 'c') + "&state=" + state;
        if (c.fault == 7)
            for (const char *name : {"&a=", "&b=", "&d="})
                query += name + std::string(3000, 'x');
        const auto before = h.http.seen.size();
        const auto out = complete(
            h, query,
            c.binding == std::string("-") ? std::nullopt : std::optional<std::string>(c.binding));
        QVERIFY(refused_with(out, c.refusal));
        QCOMPARE(int(h.http.seen.size() - before), c.requests);
        h.http.on_exchange = nullptr;
        h.clock.utc = t0;
        h.clock.elapsed = 0;
        if (c.fault != 1)
            QCOMPARE(refused_with(complete(h, with_state(state)), Refusal::unknown_state),
                     c.consumed);
        if (c.requests == 2) {
            settle(h);
            QCOMPARE(revokes_of(h, "sg-1"), 1);
        }
    }
    // A21-A26 and A29's held cell (V333-23; App l.196-202; State l.139-141): the identity is
    // returned either way; the cleanup load reads both grant slots and the app-token slot. One
    // revoke (D5: client_id and token), after that load, when no blocker holds (A21, A26: at-7
    // beside stored at-0 and app-1); none when the token equals a stored grant's access or refresh
    // token (A22: the broadcaster stays leased), a held unit's written access or refresh token
    // (A23: still held afterwards) or the stored app token (A24), or when the app-token slot
    // (A24) or a grant slot is unreadable or the cleanup load fails (A25).
    void CLEANUP_blockers_data() {
        QTest::addColumn<int>("setup"); // 0 none; 1 broadcaster at-1; 2 held bot result at-2;
                                        // 3 V2; 4 slot unreadable; 5 load fails; 6 at-0 and V2;
                                        // 7 bot slot unreadable; 8 broadcaster refresh rt-8;
                                        // 9 bot at-9
        QTest::addColumn<QString>("token");
        QTest::addColumn<int>("revokes"); // -1: not asserted
        const auto row = [](const char *name, int setup, const char *token, int revokes) {
            QTest::newRow(name) << setup << QString::fromLatin1(token) << revokes;
        };
        row("A21_no_blocker", 0, "sg-1", 1);
        row("A22_stored_grant", 1, "at-1", 0);
        row("A23_held_unit_write", 2, "at-2", 0);
        row("held_unit_refresh_token", 2, "rt-2", 0);
        row("A24_stored_app_token", 3, "app-1", 0);
        row("A24_slot_unreadable", 4, "sg-1", 0);
        row("A25_cleanup_load_failed", 5, "sg-1", 0);
        row("A26_distinct", 6, "at-7", 1);
        row("A29_held_unit", 2, "sg-1", -1);
        row("grant_slot_unreadable", 7, "sg-1", 0);
        row("stored_grant_refresh_token", 8, "rt-8", 0);
        row("stored_bot_grant", 9, "at-9", 0);
    }
    void CLEANUP_blockers() {
        QFETCH(int, setup);
        QFETCH(QString, token);
        QFETCH(int, revokes);
        const auto text = token.toStdString();
        bool failed = false;
        SignInHarness h;
        if (setup == 1 || setup == 6 || setup == 8) {
            auto broadcaster = broadcaster_u100;
            broadcaster.access = setup == 1 ? "at-1" : "at-0";
            if (setup == 8)
                broadcaster.refresh = "rt-8";
            h.start_healthy(Slot::broadcaster, broadcaster);
        }
        if (setup == 3 || setup == 6)
            h.stored_app(1, "app-1");
        if (setup == 4)
            h.store.unreadable.insert(Slot::app_token);
        if (setup == 7)
            h.store.unreadable.insert(Slot::bot);
        if (setup == 9)
            h.start_healthy(Slot::bot, bot_u200);
        if (setup == 2) { // EX23a: a held refresh result writing at-2
            near_margin(h);
            refresh_ok(h, "at-2", "rt-2");
            h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back},
                                    {StageResult::rolled_back},     {StageResult::rolled_back},
                                    {StageResult::rolled_back},     {StageResult::rolled_back}};
            turns_until(h, [&h] { return h.store.staged.size() >= 2; });
            QCOMPARE(h.store.staged.size(), 2u);
        } else {
            h.stored_application();
            h.auth->start();
            settle(h);
        }
        const auto state = sign_in(h);
        sign_in_ok(h, text);
        QVERIFY(identity(complete(h, with_state(state))));
        if (setup == 5)
            h.store.load_hook = [&h, &failed]() -> std::optional<LoadFailure> {
                const auto &read = h.store.load_slots.back();
                if (std::ranges::count(read, Slot::bot) && !std::exchange(failed, true))
                    return LoadFailure::load_failed;
                return std::nullopt;
            };
        const auto loads = std::size_t(h.store.loads);
        settle(h);
        bool cleanup = false;
        for (auto k = loads; k < std::size_t(h.store.loads); ++k)
            cleanup = cleanup || load_set(h, k) == cleanup_slots;
        QVERIFY(cleanup);
        if (setup == 2) // the unit is still held after the cleanup turns (965.3 N3)
            QCOMPARE(h.store.staged.back().outcome.result, StageResult::rolled_back);
        QVERIFY(setup != 5 || failed);
        if (revokes >= 0)
            QCOMPARE(revokes_of(h, text), revokes);
        if (revokes == 1) { // the last load before the revoke is the cleanup load
            std::size_t load = 0, last = 0;
            for (const auto &event : h.events) {
                if (event == "http:revoke")
                    break;
                if (event == "load")
                    last = load++;
            }
            QVERIFY(load_set(h, last) == cleanup_slots);
        }
        if (setup == 1)
            QVERIFY(h.auth->lease_current(GrantRole::broadcaster, 1));
    }
    // A28's second cell (333.14; App l.188-189): an exchange 200 with an access and a refresh
    // token returns the identity; the refresh token is never stored, sent or revoked.
    void A28_refresh_token_dropped() {
        SignInHarness h;
        h.stored_application();
        h.auth->start();
        const auto state = sign_in(h);
        h.http.reply(Endpoint::token, 200,
                     json({{"access_token", "\"sg-1\""}, {"refresh_token", "\"rt-s\""}}));
        h.http.validate_by_token["sg-1"] = HttpResponse{200, {}, signin_body()};
        QVERIFY(identity(complete(h, with_state(state))));
        settle(h);
        QCOMPARE(revokes_of(h, "sg-1"), 1);
        QVERIFY(h.store.staged.empty());
        for (const auto &s : h.http.seen) {
            QVERIFY(!form_value_is(s.form, "rt-s"));
            for (const auto &[name, value] : s.request.headers)
                QVERIFY(credential_token(value) != "rt-s");
        }
    }
    // A30 (App l.180-182): the one-argument complete_callback with a sign-in state is
    // unknown_state with zero I/O and consumes nothing: the two-argument call then completes it.
    void A30_one_argument_callback() {
        SignInHarness h;
        h.stored_application();
        h.auth->start();
        const auto state = sign_in(h);
        QVERIFY(!state.empty());
        sign_in_ok(h);
        QVERIFY(refused_with(cb(h, state), Refusal::unknown_state));
        QVERIFY(h.http.seen.empty());
        QVERIFY(identity(complete(h, with_state(state))));
    }
    // A17 (C965-5; App l.157-160): after a renewal turn (g 2 committed) or a sign-in callback, a
    // same-pair submission, begin_authorization and a grant callback are each admitted.
    void A17_admission_after_flow_data() {
        QTest::addColumn<bool>("renewal");
        QTest::newRow("renewal_turn") << true;
        QTest::newRow("sign_in_callback") << false;
    }
    void A17_admission_after_flow() {
        QFETCH(bool, renewal);
        SignInHarness h(renewal);
        if (renewal) {
            healthy_g1(h, "400");
            margin_due(h);
            h.renewal_ok("app-2");
            h.auth->maintain();
            QCOMPARE(h.app_units().size(), 1u);
            QCOMPARE(h.app_units()[0]->outcome.result, StageResult::committed);
        } else {
            h.stored_application();
            h.auth->start();
            const auto state = sign_in(h);
            sign_in_ok(h);
            QVERIFY(identity(complete(h, with_state(state))));
        }
        QVERIFY(slice1_admitted(h));
    }
    // S9b/S12b (State l.132-134; App l.145 "adds no new cause", l.172; A29): after an app-token
    // renewal unit ends writer_terminal, begin_sign_in and the callback of a sign-in attempt
    // begun before it each refuse store_failed, with zero requests.
    void STORE_unavailable_after_app_token_unit() {
        SignInHarness h(true);
        healthy_g1(h, "400");
        const auto state = sign_in(h);
        QVERIFY(!state.empty());
        margin_due(h);
        h.renewal_ok("app-2");
        h.store.stage_script.push_back({StageResult::writer_terminal, false});
        h.auth->maintain();
        QCOMPARE(h.app_units().back()->outcome.result, StageResult::writer_terminal);
        sign_in_ok(h);
        const auto requests = h.http.seen.size();
        QVERIFY(refused_with(h.auth->begin_sign_in(bytes_of("bind-1"), context()),
                             Refusal::store_failed));
        QVERIFY(refused_with(complete(h, with_state(state)), Refusal::store_failed));
        QCOMPARE(h.http.seen.size(), requests);
    }
};

QTEST_GUILESS_MAIN(TwitchSignIn)
#include "sign_in_tests.moc"
