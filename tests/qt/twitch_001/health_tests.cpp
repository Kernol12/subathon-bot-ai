// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR3b: validation, health, disconnect and store failures (PR #960 ex. 27-30, 34, 35,
// 37, 38, 40, 45-47; E_C3, E_GEN, I333-EX36-EDGE), the I5 rows of 333.53 (I5a, I5b, I5c) and
// R333I5-1, V333I5-1 to -6. State §1-§5, §8; PR §3-§4; records l.80-86. Green since I5.
#include "flows.hpp"

using namespace twitch_test;

namespace {
HttpResponse validate_reply(std::string cid, std::string user, std::string login,
                            std::string scopes, std::string expires = "5011271") {
    return {200,
            {},
            json({{"client_id", "\"" + cid + "\""},
                  {"login", "\"" + login + "\""},
                  {"scopes", scopes},
                  {"user_id", "\"" + user + "\""},
                  {"expires_in", expires}})};
}
// A healthy bot `02`@g (start-up validation as stored), with the given validation expiry.
void healthy_bot(Harness &h, const GrantFields &g = bot_g1, std::string_view expires = "5011271") {
    h.start_healthy(Slot::bot, g, expires);
    ready(h);
    settle(h);
}
void advance(Harness &h, std::uint64_t ms) {
    *h.clock.utc += ms;
    *h.clock.elapsed += ms;
}
// True when a request after index `from` carries `token` whole: a decoded form value or a header
// credential (credential_token).
bool carried_after(const Harness &h, std::size_t from, std::string_view token) {
    for (auto i = from; i < h.http.seen.size(); ++i) {
        const auto &url = h.http.seen[i].request.url; // R333B-2: the decoded URL query too
        if (form_value_is(h.http.seen[i].form, token) ||
            (url.find('?') != std::string::npos &&
             form_value_is(decode_params(std::string_view(url).substr(url.find('?') + 1)), token)))
            return true;
        for (const auto &[name, value] : h.http.seen[i].request.headers)
            if (credential_token(value) == token)
                return true;
    }
    return false;
}
std::size_t event_index(const Harness &h, std::string_view name, std::size_t from = 0) {
    while (from < h.events.size() && h.events[from] != name)
        ++from;
    return from;
}
const GrantFields absent_bot{2, 1, 0, 2, "", "", "", "", "", 0, {}};
} // namespace

class TwitchHealth : public QObject {
    Q_OBJECT
  private slots:
    // Ex. 27 (D3, D4; §5 l.190-195): leases wait for a successful start-up validation.
    void EX27_startup_validation_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("unavailable_then_served") << 0;
        QTest::newRow("invalid_then_refresh_401") << 1;
        QTest::newRow("mismatch_user_u900") << 2;
        QTest::newRow("outcome_unknown") << 3;
    }
    void EX27_startup_validation() {
        QFETCH(int, variant);
        Harness h;
        h.start_healthy(Slot::bot, bot_g1);
        const auto valid = h.http.validate_by_token.at("at-0");
        if (variant == 0 || variant == 3) {
            h.http.validate_by_token.erase("at-0");
            h.http.fail(Endpoint::validate, variant == 0 ? TransportFailure::not_sent
                                                         : TransportFailure::outcome_unknown);
        } else if (variant == 1) {
            h.http.validate_by_token["at-0"] = HttpResponse{401, {}, "{}"};
            h.http.reply(Endpoint::token, 401, "{}");
        } else {
            h.http.validate_by_token["at-0"] =
                validate_reply("cid-A", "u-900", "botty", "[\"chat:read\"]");
        }
        ready(h);
        // R333B-1 (PR #960 l.261; §5 l.188; records "Unknown expiry"): no lease after the load
        // and before a validation, whatever its timing.
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        if (variant == 1 || variant == 2) { // `rejected` (§2 l.62-63; §5 l.195)
            settle(h);
            QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 3, 1, 2, "", "")));
            QCOMPARE(h.auth->health(GrantRole::bot).reason,
                     std::optional<ReauthorizationReason>(ReauthorizationReason::rejected));
            return;
        }
        turns_until(h, [&] { return validations_of(h, 0, "at-0") >= 1; });
        QVERIFY(validations_of(h, 0, "at-0") >= 1);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        QCOMPARE(h.store.staged.size(), 0u);
        if (variant == 3)
            return;                               // stays uncertain, retried
        h.http.validate_by_token["at-0"] = valid; // the next validation succeeds: served
        settle(h);
        auto out = h.auth->acquire_user_token(GrantRole::bot, chat);
        auto *lease = std::get_if<TokenLease>(&out);
        QVERIFY(lease);
        QCOMPARE(lease->generation, 1u);
    }

    // #1545: start-up validation still requires the stored user_id (§1, §5).
    void startup_requires_user_id_data() {
        QTest::addColumn<bool>("present");
        QTest::newRow("user_id_absent") << false;
        QTest::newRow("user_id_null") << true;
    }
    void startup_requires_user_id() {
        QFETCH(bool, present);
        Harness h;
        h.store.values[Slot::bot] = grant_bytes(bot_g1);
        std::string body = R"({"client_id":"cid-A","login":"botty","scopes":["chat:read"],)";
        if (present)
            body += R"("user_id":null,)";
        h.http.reply(Endpoint::validate, 200, body + R"("expires_in":5011271})");
        ready(h);
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        settle(h);
        QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 3, 1, 2, "", "")));
        QCOMPARE(h.auth->health(GrantRole::bot).reason,
                 std::optional<ReauthorizationReason>(ReauthorizationReason::rejected));
    }

    // Ex. 28 (D3; §5 l.197-206): report_rejected validates at once; a stale report is ignored.
    void EX28_report_rejected_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("valid_unchanged") << 0;
        QTest::newRow("invalid_refresh_ok") << 1;
        QTest::newRow("outcome_unknown") << 2;
        QTest::newRow("stale_generation") << 3;
    }
    void EX28_report_rejected() {
        QFETCH(int, variant);
        Harness h;
        healthy_bot(h, with(bot_g1, 2, 0, 2, "at-0", "rt-0"));
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        const auto from = h.http.seen.size();
        if (variant == 1) {
            h.http.validate_by_token["at-0"] = HttpResponse{401, {}, "{}"};
            refresh_ok(h, "at-2", "rt-2");
        } else if (variant == 2) {
            h.http.validate_by_token.erase("at-0");
            h.http.fail(Endpoint::validate, TransportFailure::outcome_unknown);
        }
        h.auth->report_rejected(GrantRole::bot, variant == 3 ? 1 : 2);
        settle(h);
        if (variant == 3) { // g − 1 is ignored
            QCOMPARE(validations_of(h, from, "at-0"), 0);
            QCOMPARE(h.auth->health(GrantRole::bot).generation, 2u);
            QVERIFY(!ended(h, 2));
            return;
        }
        QVERIFY(validations_of(h, from, "at-0") >= 1);
        if (variant == 0) {
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
            QCOMPARE(h.auth->health(GrantRole::bot).generation, 2u); // unchanged (V1094-3)
            QVERIFY(!ended(h, 2));
        } else if (variant == 1) {
            QVERIFY(ended(h, 2));
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
            QCOMPARE(h.auth->health(GrantRole::bot).generation, 3u);
        } else {
            QVERIFY(ended(h, 2));
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
            QVERIFY(refresh_sends(h, "rt-0") >= 1);
        }
    }

    // Ex. 29 (§2 l.42-48; C333-2): a newly registered scope leaves the grant leasable.
    void EX29_new_required_scope() {
        Harness h;
        healthy_bot(h);
        h.auth->register_required_scopes(GrantRole::bot, "c9",
                                         ScopeSet{{"chat:read", "user:read:chat"}});
        const auto health = h.auth->health(GrantRole::bot);
        QCOMPARE(health.state, GrantState::healthy);
        QCOMPARE(health.missing.values, std::vector<std::string>{"user:read:chat"});
        QCOMPARE(h.auth->report(GrantRole::bot).account_consent,
                 subathon::server::ConnectorConsent::granted);
        QVERIFY(
            std::holds_alternative<TokenLease>(h.auth->acquire_user_token(GrantRole::bot, chat)));
        QVERIFY(refused_with(
            h.auth->acquire_user_token(GrantRole::bot, ScopeSet{{"chat:read", "user:read:chat"}}),
            Refusal::grant_unavailable));
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        QVERIFY(!ended(h, 1));
    }

    // Ex. 30 (D3; §2 l.56-57; §5 l.197-208): hourly validation with the confirmed expiry T + 2 h.
    void EX30_hourly_validation_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("not_sent_unverified_then_margin") << 0;
        QTest::newRow("clock_past_expiry") << 1;
        QTest::newRow("mismatch_u900") << 2;
        QTest::newRow("invalid_then_refresh_not_sent") << 3;
    }
    void EX30_hourly_validation() {
        QFETCH(int, variant);
        Harness h;
        healthy_bot(h, bot_g1, "10800"); // expiry = start + 3 h
        advance(h, 3600000);             // T = start + 1 h: expiry is T + 2 h
        const auto from = h.http.seen.size();
        const auto events = h.events.size();
        if (variant == 1) { // the clock jumps past the expiry with no turn in between
            advance(h, 7200001);
            QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
            turns_until(h, [&] { return refresh_sends(h, "rt-0") >= 1; });
            QVERIFY(ended(h, 1));
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
            QVERIFY(refresh_sends(h, "rt-0") >= 1);
            return;
        }
        if (variant == 0) {
            h.http.validate_by_token.erase("at-0");
            h.http.fail(Endpoint::validate, TransportFailure::not_sent);
        } else if (variant == 2) {
            h.http.validate_by_token["at-0"] =
                validate_reply("cid-A", "u-900", "botty", "[\"chat:read\"]");
        } else {
            h.http.validate_by_token["at-0"] = HttpResponse{401, {}, "{}"};
            h.http.fail(Endpoint::token, TransportFailure::not_sent);
        }
        turns_until(h, [&] { return validations_of(h, from, "at-0") >= 1; });
        QVERIFY(validations_of(h, from, "at-0") >= 1);
        if (variant == 0) { // unverified, leases served; then a margin refresh
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::unverified);
            QVERIFY(std::holds_alternative<TokenLease>(
                h.auth->acquire_user_token(GrantRole::bot, chat)));
            advance(h, 7200000 - 300000); // T + 2 h − 300000 ms
            turns_until(h, [&] { return refresh_sends(h, "rt-0") >= 1; });
            QVERIFY(refresh_sends(h, "rt-0") >= 1);
        } else if (variant == 2) { // ended, `03`{rejected}, old token revoked after the commit
            settle(h);
            QVERIFY(ended(h, 1));
            QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 3, 1, 2, "", "")));
            QVERIFY(revoked_after_clean_load(h, events, "stage", "at-0"));
        } else { // refresh sent with rt-0 and cid-A; ended, uncertain, g never leased again
            settle(h);
            QVERIFY(refresh_sends(h, "rt-0") >= 1); // whole-token form values (V1094-2)
            QVERIFY(ended(h, 1));
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
            QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
            QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                                 Refusal::grant_unavailable));
        }
    }

    // Ex. 34 (D5; §8 l.285-291, l.299; V333-39): disconnect makes absence durable, then revokes.
    void EX34_disconnect_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("revoke_200") << 0;
        QTest::newRow("revoke_400") << 1;
        QTest::newRow("revoke_404") << 2;
        QTest::newRow("revoke_outcome_unknown") << 3;
        QTest::newRow("bot_03") << 4;
        QTest::newRow("stop_after_commit") << 5;
    }
    void EX34_disconnect() {
        QFETCH(int, variant);
        Harness h;
        if (variant == 5) { // the restart after a stop between the commit and the revoke
            h.stored_application();
            h.store.values[Slot::bot] = grant_bytes(absent_bot);
            h.auth->start();
            settle(h);
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::absent);
            QCOMPARE(h.auth->report(GrantRole::bot).account_consent, // PR #960 §3: absent → missing
                     subathon::server::ConnectorConsent::missing);
            QCOMPARE(h.http.count(Endpoint::revoke), 0);
            return;
        }
        if (variant == 4) {
            h.store.values[Slot::bot] = grant_bytes(with(bot_g1, 3, 1, 2, "", ""));
            ready(h);
        } else {
            healthy_bot(h);
        }
        const auto before = h.store.values.at(Slot::bot);
        if (variant == 3)
            h.http.fail(Endpoint::revoke, TransportFailure::outcome_unknown);
        else if (variant < 3)
            h.http.reply(Endpoint::revoke, variant == 0 ? 200 : variant == 1 ? 400 : 404, "");
        auto out = h.auth->disconnect(binding(), GrantRole::bot);
        auto *report = std::get_if<DisconnectReport>(&out);
        QVERIFY(report);
        QCOMPARE(report->health.state, GrantState::absent);
        QCOMPARE(report->refresh_token, RefreshTokenEffect::unconfirmed);
        QCOMPARE(h.store.staged.size(), 1u);
        const auto &unit = h.store.staged[0];
        QCOMPARE(guard_of(unit, Slot::bot), std::optional<std::optional<Bytes>>(before));
        QCOMPARE(unit.writes.size(), 1u);
        auto absent = absent_bot;
        absent.generation = variant == 4 ? 3 : 2;
        QCOMPARE(unit.writes[0].second, grant_bytes(absent));
        QVERIFY(unit.authority && unit.authority->operation == Operation::disconnect_grant &&
                unit.authority->role == std::optional<GrantRole>(GrantRole::bot) &&
                !unit.authority->require_fresh);
        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].operation, Operation::disconnect_grant);
        QCOMPARE(h.audit.facts[0].role, std::optional<GrantRole>(GrantRole::bot));
        QCOMPARE(h.audit.facts[0].outcome, AuditOutcome::grant_disconnected);
        QCOMPARE(h.audit.facts[0].decision_ref, std::string("unit-1"));
        if (variant == 4) { // no held token: not attempted
            QCOMPARE(report->access_token, RevokeResult::not_attempted);
            QCOMPARE(h.http.count(Endpoint::revoke), 0);
            return;
        }
        QVERIFY(ended(h, 1));
        const RevokeResult mapped[] = {RevokeResult::confirmed, RevokeResult::token_invalid,
                                       RevokeResult::client_unknown, RevokeResult::unconfirmed};
        QCOMPARE(report->access_token, mapped[variant]);
        QCOMPARE(h.http.count(Endpoint::revoke), 1);
        const auto &revoke = h.http.seen[first_request(h, Endpoint::revoke)];
        QCOMPARE(param(revoke.form, "client_id"), std::optional<std::string>("cid-A"));
        QCOMPARE(param(revoke.form, "token"), std::optional<std::string>("at-0"));
        QVERIFY(event_index(h, "stage") < event_index(h, "http:revoke")); // absence first
    }

    // Ex. 35 (V333-31, V333-32; §8 l.294-297; §3 l.119-130): a disconnect of `02`@3 refused.
    void EX35_disconnect_refused_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("rolled_back") << 0;
        QTest::newRow("stale_03_rejected_g4") << 1;
        QTest::newRow("stale_01_g4") << 2;
        QTest::newRow("denied_in_unit") << 3;
        QTest::newRow("terminal_landed") << 4;
        QTest::newRow("terminal_not_landed") << 5;
    }
    void EX35_disconnect_refused() {
        QFETCH(int, variant);
        Harness h;
        healthy_bot(h, with(bot_g1, 2, 0, 3, "at-0", "rt-0"));
        const auto before = h.store.values.at(Slot::bot);
        const auto requests = h.http.seen.size();
        bool once = true;
        const GrantFields post[] = {with(bot_g1, 3, 1, 4, "", ""),
                                    {2, 1, 0, 4, "", "", "", "", "", 0, {}}};
        if (variant == 0)
            h.store.stage_script = {{StageResult::rolled_back}};
        else if (variant == 1 || variant == 2) // the postimage changes as the unit is entered
            h.store.on_unit_entry = [&] {
                if (std::exchange(once, false))
                    h.store.values[Slot::bot] = grant_bytes(post[variant - 1]);
            };
        else if (variant == 3)
            h.store.on_unit_entry = [&] { h.authority.sessions["S1"].active = false; };
        else
            h.store.stage_script = {{StageResult::writer_terminal, variant == 4}};
        auto out = h.auth->disconnect(binding(), GrantRole::bot);
        h.store.on_unit_entry = nullptr;
        QVERIFY(refused_with(out, variant == 3 ? Refusal::denied : Refusal::store_failed));
        QCOMPARE(h.audit.facts.size(), 0u);
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        if (variant == 3) { // the disconnect itself sends no provider request
            QCOMPARE(h.http.seen.size(), requests);
            QCOMPARE(h.store.values.at(Slot::bot), before);
            return;
        }
        if (variant >= 4) { // store-unavailable; the restart reads back what landed
            QVERIFY(!h.auth->guidance(context()).store_available);
            const auto at = h.http.seen.size();
            h.make().start();
            settle(h);
            if (variant == 4)
                QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::absent);
            else
                QVERIFY(validations_of(h, at, "at-0") >= 1); // as loaded: validated
            QCOMPARE(h.http.count(Endpoint::revoke), 0);
            return;
        }
        settle(h);
        if (variant == 0) { // nothing written, ended(3), refresh for g 4
            QVERIFY(ended(h, 3));
            QVERIFY(refresh_sends(h, "rt-0") >= 1);
        } else if (variant == 1) {
            QCOMPARE(h.auth->health(GrantRole::bot).reason,
                     std::optional<ReauthorizationReason>(ReauthorizationReason::rejected));
            QCOMPARE(h.http.count(Endpoint::token), 0); // no refresh
        } else {
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::absent);
        }
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
    }

    // Ex. 37 (API-005; PR #960 §3 projection): report(broadcaster) per state.
    void EX37_projection_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("absent") << 0;
        QTest::newRow("healthy") << 1;
        QTest::newRow("unverified") << 2;
        QTest::newRow("uncertain") << 3;
        QTest::newRow("reauthorization_required") << 4;
        QTest::newRow("store_unavailable") << 5;
        QTest::newRow("no_application") << 6;
    }
    void EX37_projection() {
        QFETCH(int, variant);
        using namespace subathon::server;
        Harness h;
        const auto g = broadcaster_u100;
        if (variant == 1 || variant == 2) {
            h.start_healthy(Slot::broadcaster, g, variant == 2 ? "10800" : "5011271");
            ready(h);
            settle(h);
            if (variant == 2) { // an hourly validation that is not sent: unverified
                advance(h, 3600000);
                const auto from = h.http.seen.size();
                h.http.validate_by_token.erase("at-0");
                h.http.fail(Endpoint::validate, TransportFailure::not_sent);
                turns_until(h, [&] { return validations_of(h, from, "at-0") >= 1; });
            }
        } else if (variant == 3) { // start-up validation unanswered: uncertain
            h.store.values[Slot::broadcaster] = grant_bytes(g);
            ready(h);
            // R333I3-3: the stored `02` is actually validated (state §5), in start() or a maintain
            // turn; the unscripted reply (not_sent) keeps it uncertain.
            turns_until(h, [&] { return validations_of(h, 0, "at-0") >= 1; });
            QVERIFY(validations_of(h, 0, "at-0") >= 1);
        } else if (variant == 4) {
            h.store.values[Slot::broadcaster] = grant_bytes(with(g, 3, 1, 2, "", ""));
            ready(h);
        } else if (variant == 5) {
            h.store.load_hook = [] { return std::optional(LoadFailure::writer_terminal); };
            ready(h);
        } else if (variant == 0) {
            ready(h);
        } else {
            h.auth->start();
        }
        const GrantState state[] = {GrantState::absent,
                                    GrantState::healthy,
                                    GrantState::unverified,
                                    GrantState::uncertain,
                                    GrantState::reauthorization_required,
                                    GrantState::uncertain,
                                    GrantState::absent};
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, state[variant]);
        const auto r = h.auth->report(GrantRole::broadcaster);
        QCOMPARE(r.installation, variant == 5   ? ConnectorInstallation::unknown
                                 : variant == 6 ? ConnectorInstallation::missing
                                                : ConnectorInstallation::validated);
        QCOMPARE(r.account_consent, variant == 1 || variant == 2   ? ConnectorConsent::granted
                                    : variant == 3 || variant == 5 ? ConnectorConsent::unknown
                                                                   : ConnectorConsent::missing);
        QCOMPARE(r.connection, ConnectorConnection::unknown);
        QCOMPARE(r.gap, ConnectorGap::unknown);
        const std::map<ConnectorFeature, ConnectorSupport> features{
            {ConnectorFeature::application_registration, ConnectorSupport::supported},
            {ConnectorFeature::browser_link, ConnectorSupport::supported},
            {ConnectorFeature::public_client_setup, ConnectorSupport::unsupported}};
        QVERIFY(r.capabilities.features == features); // all others omitted
    }

    // Ex. 38 (D3 "Int"; §1 l.24-36): expires_in must be a JSON integer 1..2147483647 and the
    // receipt UTC known; at start-up and in a callback.
    void EX38_expires_in_data() {
        QTest::addColumn<QString>("expires");
        QTest::addColumn<bool>("utc_known");
        QTest::addColumn<bool>("callback");
        for (bool cb_ : {false, true})
            for (bool known : {true, false}) {
                for (auto [tag, raw] : {std::pair{"string", "\"5520838\""},
                                        {"zero", "0"},
                                        {"too_big", "2147483648"},
                                        {"fraction", "1.5"}})
                    QTest::newRow(QString("%1_%2_%3")
                                      .arg(cb_ ? "callback" : "startup", tag,
                                           known ? "utc_known" : "utc_unknown")
                                      .toLatin1()
                                      .constData())
                        << QString::fromLatin1(raw) << known << cb_;
                if (!known)
                    QTest::newRow(cb_ ? "callback_valid_utc_unknown" : "startup_valid_utc_unknown")
                        << QStringLiteral("5011271") << false << cb_;
            }
    }
    void EX38_expires_in() {
        QFETCH(QString, expires);
        QFETCH(bool, utc_known);
        QFETCH(bool, callback);
        const bool valid = expires == QStringLiteral("5011271");
        Harness h;
        if (!callback) {
            h.start_healthy(Slot::bot, bot_g1, expires.toStdString());
            if (!utc_known)
                h.clock.utc.reset();
            ready(h);
            settle(h);
            if (valid) { // unknown receipt UTC: stays uncertain
                // R333I3-3: uncertain because the validation ran and the clock was unknown (§1
                // step 3), not because no validation was sent.
                QVERIFY(validations_of(h, 0, "at-0") >= 1);
                QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
                QCOMPARE(h.store.staged.size(), 0u);
            } else { // mismatch{expires_in} → `03`{rejected}
                QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 3, 1, 2, "", "")));
            }
            return;
        }
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        h.http.reply(Endpoint::token, 200,
                     json({{"access_token", "\"at-1\""}, {"refresh_token", "\"rt-1\""}}));
        h.http.validate_by_token["at-1"] =
            validate_reply("cid-A", "u-100", "caster", "[\"chat:read\"]", expires.toStdString());
        if (!utc_known)
            h.clock.utc.reset();
        QVERIFY(refused_with(cb(h, state),
                             valid ? Refusal::clock_unavailable : Refusal::provider_unclassified));
    }

    // Ex. 40 (§2 l.50-57): an unknown UTC ends g; it stays ended; a refresh follows either way.
    // T333I5-1 (333.53 I5c): the same cut-off for an `unverified` grant (§2 l.42-48, l.56-57).
    void EX40_clock_unknown_data() {
        QTest::addColumn<bool>("after_expiry");
        QTest::addColumn<bool>("unverified");
        QTest::newRow("returns_before_expiry") << false << false;
        QTest::newRow("returns_after_expiry") << true << false;
        QTest::newRow("unverified_returns_before_expiry") << false << true;
    }
    void EX40_clock_unknown() {
        QFETCH(bool, after_expiry);
        QFETCH(bool, unverified);
        Harness h;
        if (unverified) { // as EX30 variant 0: an hourly validation that is not sent
            healthy_bot(h, bot_g1, "10800");
            advance(h, 3600000);
            const auto from = h.http.seen.size();
            h.http.validate_by_token.erase("at-0");
            h.http.fail(Endpoint::validate, TransportFailure::not_sent);
            turns_until(h, [&] { return validations_of(h, from, "at-0") >= 1; });
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::unverified);
        } else {
            healthy_bot(h);
        }
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        const auto utc = *h.clock.utc;
        h.clock.utc.reset();
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        h.auth->maintain();
        QVERIFY(ended(h, 1));
        if (unverified)
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        h.clock.utc = utc + (after_expiry ? 5011271000ull + 1000 : 1000);
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        turns_until(h, [&] { return refresh_sends(h, "rt-0") >= 1; });
        QVERIFY(refresh_sends(h, "rt-0") >= 1);             // a refresh for g + 1
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1)); // g stays ended
    }

    // Ex. 45 (V333-30, V333-33, V333-40; §3 l.78-81, l.132; §5 l.185-187): start-up loads that
    // fail. The busy case closes V333-42's second half (uncertain, admitted, retried).
    void EX45_startup_load_failures_data() {
        QTest::addColumn<int>("failure");
        QTest::newRow("writer_terminal") << int(LoadFailure::writer_terminal);
        QTest::newRow("load_failed_busy") << int(LoadFailure::load_failed);
        QTest::newRow("writer_unavailable") << int(LoadFailure::writer_unavailable);
    }
    void EX45_startup_load_failures() {
        QFETCH(int, failure);
        const auto f = static_cast<LoadFailure>(failure);
        int fails = f == LoadFailure::load_failed ? 1 : 1000; // outlives h (R333B-5)
        Harness h;
        h.start_healthy(Slot::bot, bot_g1);
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster); // pending before the restart
        h.store.load_hook = [&]() -> std::optional<LoadFailure> {
            if (fails-- > 0)
                return f;
            return std::nullopt;
        };
        const auto requests = h.http.seen.size();
        h.make().start();
        const int loads = h.store.loads;
        if (f == LoadFailure::load_failed) {
            QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::uncertain);
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
            QVERIFY(h.auth->guidance(context()).store_available); // admitted
            settle(h);
            QVERIFY(h.store.loads > loads); // retried by maintain
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
            return;
        }
        settle(h);
        QVERIFY(!h.auth->guidance(context()).store_available);
        QCOMPARE(h.store.loads, loads);         // no retry
        QCOMPARE(h.http.seen.size(), requests); // no validation request
        QCOMPARE(h.audit.facts.size(), 0u);
        QVERIFY(refused_with(cb(h, state), Refusal::store_failed)); // before the state lookup
    }

    // Ex. 46 (V333-30; §3 l.139-141; V333-39): a cleanup load that is load_failed: no revoke,
    // at-1 erased and never sent again; the role state is unchanged. Whether the load is retried is
    // not asserted.
    void EX46_cleanup_load_failed() {
        // Declared before the harness so that the load hook's capture outlives it (C1094-1).
        std::vector<std::vector<Slot>> failed; // the slots of each load the hook failed
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"bits:read\"]"); // recorded {chat:read}: scope_mismatch
        h.store.load_hook = [&]() -> std::optional<LoadFailure> {
            if (std::ranges::find(h.events, std::string("http:validate")) == h.events.end())
                return std::nullopt;
            failed.push_back(h.store.load_slots.back());
            return LoadFailure::load_failed;
        };
        QVERIFY(refused_with(cb(h, state), Refusal::scope_mismatch));
        settle(h);
        // The failed cleanup load ran and covered both grant slots (V1094-1).
        QVERIFY(std::ranges::any_of(failed, [](const std::vector<Slot> &s) {
            return std::ranges::find(s, Slot::broadcaster) != s.end() &&
                   std::ranges::find(s, Slot::bot) != s.end();
        }));
        h.store.load_hook = nullptr;
        advance(h, 3600000);
        settle(h);
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        QVERIFY(!carried_after(h, first_request(h, Endpoint::validate) + 1, "at-1"));
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::absent);
    }

    // Ex. 47 (V333-32; §5 l.197-199): report_rejected is ignored while a unit is held.
    void EX47_report_while_held_data() {
        QTest::addColumn<bool>("refresh_result");
        QTest::newRow("held_v11_rewrite") << false;
        QTest::newRow("held_refresh_result") << true;
    }
    void EX47_report_while_held() {
        QFETCH(bool, refresh_result);
        Harness h;
        if (!refresh_result) {
            h.stored_application();
            h.store.values[Slot::broadcaster] =
                grant_bytes(with(broadcaster_u100, 4, 0, 1, "at-0", "rt-0"));
            h.auth->start();
            h.store.stage_script = {{StageResult::rolled_back}};
            h.auth->maintain(); // the V11 rewrite is held
            QCOMPARE(h.store.staged.size(), 1u);
        } else {
            near_margin(h, broadcaster_u100, Slot::broadcaster);
            h.http.reply(Endpoint::token, 200,
                         json({{"access_token", "\"at-2\""}, {"refresh_token", "\"rt-2\""}}));
            h.http.validate_by_token["at-2"] = validate_reply("cid-A", "u-100", "caster", "[]");
            h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back}};
            turns_until(h, [&] { return h.store.staged.size() >= 2; });
            QVERIFY(h.store.staged.size() >= 2); // the refresh result is held
        }
        const auto requests = h.http.seen.size();
        h.auth->report_rejected(GrantRole::broadcaster, 1);
        h.store.stage_script = {{StageResult::rolled_back}}; // still held
        h.auth->maintain();
        QCOMPARE(h.http.seen.size(), requests); // no validation, no refresh request
    }

    // E_C3 (C333-3; §4 l.180-181): a grant whose client_id differs from the stored application's
    // is `03`{application_changed}: no provider request, no lease. A rewrite is not asserted.
    void E_C3_client_id_defence() {
        Harness h;
        auto other = bot_g1;
        other.client_id = "cid-B";
        h.store.values[Slot::bot] = grant_bytes(other);
        ready(h);
        settle(h);
        QCOMPARE(h.auth->health(GrantRole::bot).reason,
                 std::optional<ReauthorizationReason>(ReauthorizationReason::application_changed));
        QCOMPARE(h.http.seen.size(), 0u);
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
    }

    // E_GEN (records l.80-86): at generation 2^64 − 1 an incrementing write refuses store_failed
    // and never wraps.
    void E_GEN_generation_ceiling() {
        Harness h;
        healthy_bot(h, with(bot_g1, 2, 0, UINT64_MAX, "at-0", "rt-0"));
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        const auto before = h.store.values.at(Slot::bot);
        const auto units = h.store.staged.size();
        QVERIFY(refused_with(h.auth->disconnect(binding(), GrantRole::bot), Refusal::store_failed));
        QCOMPARE(h.store.values.at(Slot::bot), before);
        for (auto k = units; k < h.store.staged.size(); ++k)
            for (const auto &[slot, bytes] : h.store.staged[k].writes)
                QVERIFY(slot != Slot::bot); // no wrapped write staged
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
    }

    // I333-EX36-EDGE (PR #960 §4 bounds and precedence): an 8192-byte query is accepted (it
    // reaches step 8); an 8193-byte query with a duplicate `code` is resource_limit, not
    // invalid_input. Every parameter stays under 4096 on both readings (R333C-7).
    void EX36_edge_query_bounds() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        QCOMPARE(state.size(), 43u); // C333-STATE
        std::string query = "error=e&state=" + state + "&a=" + std::string(4065, 'a') + "&b=";
        QCOMPARE(8192 - query.size(), std::size_t{4064});
        query.append(8192 - query.size(), 'b');
        QCOMPARE(query.size(), 8192u);
        QVERIFY(
            refused_with(h.auth->complete_callback({query}), Refusal::authorization_not_completed));
        const auto second = begin(h, GrantRole::broadcaster);
        std::string dup =
            "code=c-1&code=c-2&state=" + second + "&a=" + std::string(4065, 'a') + "&b=";
        QCOMPARE(8193 - dup.size(), std::size_t{4055});
        dup.append(8193 - dup.size(), 'b');
        QCOMPARE(dup.size(), 8193u);
        QVERIFY(refused_with(h.auth->complete_callback({dup}), Refusal::resource_limit));
        QCOMPARE(h.http.seen.size(), 0u);
    }

    // 333.53 I5a (§5 l.197-199, l.209): a counted report_rejected is the role's next flow on the
    // earliest maintain turn, ahead of a due margin refresh: that turn validates at-0 and sends no
    // refresh. The valid result leaves the grant unchanged (§5 report column).
    void RJ01_report_ahead_of_margin_refresh() {
        Harness h;
        near_margin(h); // healthy bot g1, confirmed expiry 200 s away: a margin refresh is due
        const auto from = h.http.seen.size();
        h.auth->report_rejected(GrantRole::bot, 1);
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1)); // unchanged until the result (T333I5-3)
        h.auth->maintain();
        QCOMPARE(validations_of(h, from, "at-0"), 1);
        QCOMPARE(h.http.count(Endpoint::token), 0);
        QVERIFY(!ended(h, 1));
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::bot).generation, 1u);
    }

    // 333.53 I5b (§5 l.197; 333.8 sibling): the hourly validation is timed on elapsed_ms since the
    // last validation. With the elapsed time unknown, the next maintain turn validates (fail
    // closed).
    void HV01_unknown_elapsed_validates_next_turn() {
        Harness h;
        healthy_bot(h);
        const auto from = h.http.seen.size();
        h.clock.elapsed.reset();
        h.auth->maintain();
        QCOMPARE(validations_of(h, from, "at-0"), 1);
    }

    // 333.53 I5b: no hourly validation before one hour of elapsed time since the last validation,
    // even with UTC a full hour on (T333I5-2); one once an hour of elapsed time has passed.
    void HV02_hourly_cadence_on_elapsed() {
        Harness h;
        healthy_bot(h);
        const auto from = h.http.seen.size();
        *h.clock.utc += 3600000;
        *h.clock.elapsed += 3599999;
        settle(h);
        QCOMPARE(validations_of(h, from, "at-0"), 0);
        *h.clock.elapsed += 1;
        h.auth->maintain();
        QCOMPARE(validations_of(h, from, "at-0"), 1);
    }

    // R333I5-1 (§5 l.208; 333.53 I5b): with the elapsed time unknown, a due hourly validation does
    // not displace a due margin refresh. The bot's confirmed expiry is 200 s away; the next turn
    // sends the refresh (rt-0), with no validation-only turn of at-0.
    void MG01_margin_refresh_with_elapsed_unknown() {
        Harness h;
        near_margin(h); // healthy bot g1, confirmed expiry 200 s away
        refresh_ok(h, "at-2", "rt-2");
        h.clock.elapsed.reset();
        const auto from = h.http.seen.size();
        h.auth->maintain();
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        QCOMPARE(validations_of(h, from, "at-0"), 0);
    }

    // V333I5-1 (§2 l.50-57, §5 l.209): a flow queued for g does not survive g's clock-loss cutoff.
    // (a) A margin refresh whose marker is rolled back queues its retry; (b) a counted
    // report_rejected queues its validation. The UTC then becomes unknown before the next turn: g
    // ends, and while the UTC stays unknown nothing is sent for it (no refresh, no validation).
    // Once the UTC is known again, the §2 recovery for the ended `02` refreshes for g + 1.
    void CO01_queued_flow_ends_with_cutoff_data() {
        QTest::addColumn<bool>("report");
        QTest::newRow("margin_marker_retry") << false;
        QTest::newRow("queued_report") << true;
    }
    void CO01_queued_flow_ends_with_cutoff() {
        QFETCH(bool, report);
        Harness h;
        if (report) {
            healthy_bot(h);
            h.auth->report_rejected(GrantRole::bot, 1);
        } else {
            near_margin(h); // the margin refresh is due on the next turn
            h.store.stage_script = {{StageResult::rolled_back}};
            h.auth->maintain(); // the marker is rolled back: g unchanged, the refresh retried
            QCOMPARE(h.store.staged.size(), 1u);
            QCOMPARE(h.store.staged[0].outcome.result, StageResult::rolled_back);
            QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        }
        const auto from = h.http.seen.size();
        const auto staged = h.store.staged.size();
        const auto utc = *h.clock.utc;
        h.clock.utc.reset();
        settle(h);
        QVERIFY(ended(h, 1));
        QCOMPARE(h.http.seen.size(), from); // no refresh, no validation while the UTC is unknown
        QCOMPARE(h.store.staged.size(), staged);
        h.clock.utc = utc + 1000;
        turns_until(h, [&] { return refresh_sends(h, "rt-0") >= 1; });
        QVERIFY(refresh_sends(h, "rt-0") >= 1); // recovery: a refresh for g + 1
        QCOMPARE(validations_of(h, from, "at-0"), 0);
    }

    // V333I5-2 (§2 l.49-52): a clock-loss cutoff observed through lease_current is final for g:
    // once a caller has seen false for an unknown UTC, the UTC returning (with no maintain turn in
    // between) does not make g current again; the next turn records ended(g).
    void LC01_observed_cutoff_is_final() {
        Harness h;
        healthy_bot(h);
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        const auto utc = *h.clock.utc;
        h.clock.utc.reset();
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        h.clock.utc = utc;
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        h.auth->maintain();
        QVERIFY(ended(h, 1));
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
    }

    // V333I5-3 (333.53 I5b; §7 step 13): the link's hourly timer starts at its validation request.
    // The elapsed time is unknown from the token exchange until the validate request reaches the
    // port (so when the service starts that request), and known again from then on, through the
    // response and the commit (T333I5-8). The hourly validation of at-1 is due on the next turn.
    void LK01_link_timer_at_validation_request() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        const auto elapsed = *h.clock.elapsed;
        h.http.on_exchange = [&](const HttpRequest &r) {
            if (endpoint_of(r.url) == Endpoint::token)
                h.clock.elapsed.reset();
            if (endpoint_of(r.url) == Endpoint::validate)
                h.clock.elapsed = elapsed;
        };
        auto out = cb(h, state);
        QVERIFY(std::holds_alternative<GrantHealth>(out));
        h.http.on_exchange = nullptr;
        QVERIFY(h.clock.elapsed); // known again
        const auto from = h.http.seen.size();
        h.auth->maintain();
        QCOMPARE(validations_of(h, from, "at-1"), 1);
    }

    // V333I5-4 (§2 l.49-52: ended "fires on every exit from leasable and is final"): one lease
    // call answers from one UTC observation. The clock's next two reads are scripted: known and
    // before the expiry, then unknown. Whatever the call answers, the answer and the recorded state
    // agree: false only together with ended(1), and final once the UTC is known again with no
    // maintain turn in between; true leaves g current and not ended.
    void LC02_one_utc_observation_per_call_data() {
        QTest::addColumn<bool>("acquire");
        QTest::newRow("lease_current") << false;
        QTest::newRow("acquire_user_token") << true;
    }
    void LC02_one_utc_observation_per_call() {
        QFETCH(bool, acquire);
        Harness h;
        healthy_bot(h);
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        h.clock.utc_reads = {*h.clock.utc, std::nullopt};
        const bool answer = acquire ? std::holds_alternative<TokenLease>(
                                          h.auth->acquire_user_token(GrantRole::bot, chat))
                                    : h.auth->lease_current(GrantRole::bot, 1);
        h.clock.utc_reads.clear(); // the UTC is known again; no maintain turn
        QCOMPARE(ended(h, 1), !answer);
        QCOMPARE(h.auth->lease_current(GrantRole::bot, 1), answer);
    }

    // V333I5-6 (§2 l.49-57, §5 l.208; 333.56): one maintain turn decides a role from one UTC
    // observation. The bot is leasable with a flow due; the clock's next reads are scripted. In
    // one maintain() the reads come in this order: the broadcaster's cutoff (#1), the bot's
    // cutoff (#2), the broadcaster's turn (#3, #4), then the bot's turn (#5 on) (T333I5-12):
    // - margin_due: the margin refresh is due; the bot's cutoff sees `now` (known, before the
    //   expiry), and every read of the bot's turn is unknown;
    // - hourly_due: the hourly validation is due; the same reads;
    // - expiry_crossing: the margin refresh is due; reads #1-#5 are `now`, so the bot's cutoff and
    //   its first turn check are before the expiry, and #6 on are past it: the crossing falls
    //   between the leasable and margin checks.
    // A turn deciding from the bot's one observation (its cutoff's `now`) starts the due flow; a
    // turn that reads again for scheduling does not (T333I5-13). If g also ended, that is final.
    void MT01_one_clock_observation_per_turn_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("margin_due") << 0;
        QTest::newRow("hourly_due") << 1;
        QTest::newRow("expiry_crossing") << 2;
    }
    void MT01_one_clock_observation_per_turn() {
        QFETCH(int, variant);
        Harness h;
        if (variant == 1) {
            healthy_bot(h);
            advance(h, 3600000); // the hourly validation is due
        } else {
            near_margin(h); // confirmed expiry 200 s away: the margin refresh is due
        }
        const auto now = *h.clock.utc;
        const auto from = h.http.seen.size();
        if (variant == 2) { // the expiry is 400 s after start, 200 s after `now`
            h.clock.utc_reads = {now, now, now, now, now};
            for (int i = 0; i < 4; ++i)
                h.clock.utc_reads.push_back(now + 201000);
        } else {
            h.clock.utc_reads = {now, now};
            for (int i = 0; i < 6; ++i)
                h.clock.utc_reads.push_back(std::nullopt);
        }
        h.auth->maintain();
        h.clock.utc_reads.clear(); // the UTC is known again; no further turn
        int refreshes = 0;         // refresh sends of rt-0 since `from` (T333I5-15)
        for (auto i = from; i < h.http.seen.size(); ++i)
            refreshes += h.http.seen[i].endpoint == Endpoint::token &&
                         form_value_is(h.http.seen[i].form, "rt-0") &&
                         form_value_is(h.http.seen[i].form, "cid-A");
        const bool started = variant == 1 ? validations_of(h, from, "at-0") >= 1 : refreshes >= 1;
        QVERIFY(started);
        if (ended(h, 1))
            QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
    }
};

QTEST_GUILESS_MAIN(TwitchHealth)
#include "health_tests.moc"
