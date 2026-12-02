// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR3a: leasing and grant refresh (PR #960 ex. 20-26 with 25a-f, 39, 44; ex. 41 with
// 25e's held clear, I333-EX41-25e). State §2 l.42-63, §3 l.95-141, §5 l.190-209, §6 l.212-235;
// C333-V11Q. Intended red until the implementation.
#include "flows.hpp"
#include <QCoreApplication>

using namespace twitch_test;

namespace {
// The bot grant used by the refresh rows: `02`@1 with chat:read (D3 validate returns it as stored).
const GrantFields bot_g1{2, 2, 0, 1, "cid-A", "u-200", "botty", "at-0", "rt-0", 0, {"chat:read"}};
const ScopeSet chat{{"chat:read"}};
GrantFields with(GrantFields g, unsigned state, unsigned reason, std::uint64_t generation,
                 std::string access, std::string refresh) {
    g.state = state, g.reason = reason, g.generation = generation;
    g.access = std::move(access), g.refresh = std::move(refresh);
    if (state != 2 && state != 4)
        g.scopes.clear();
    return g;
}
// A healthy bot whose confirmed expiry is 400 s after start (§1 l.34-35); the clock then moves
// 200 s, inside the 300000 ms margin (§5 l.208) and well short of an hourly validation.
void near_margin(Harness &h, const GrantFields &g = bot_g1) {
    h.start_healthy(Slot::bot, g, "400");
    ready(h);
    settle(h);
    *h.clock.utc += 200000;
    *h.clock.elapsed += 200000;
}
// Refresh 200 with a new pair, and a validation of the new access token as the stored grant.
void refresh_ok(Harness &h, const std::string &access, const std::string &refresh,
                std::string_view expires_in = "5011271") {
    h.http.reply(
        Endpoint::token, 200,
        json({{"access_token", "\"" + access + "\""}, {"refresh_token", "\"" + refresh + "\""}}));
    h.http.validate_by_token[access] = HttpResponse{200,
                                                    {},
                                                    json({{"client_id", "\"cid-A\""},
                                                          {"login", "\"botty\""},
                                                          {"scopes", "[\"chat:read\"]"},
                                                          {"user_id", "\"u-200\""},
                                                          {"expires_in", expires_in}})};
}
// Refresh requests (token endpoint) whose decoded form carries `token` and `cid-A` whole.
int refresh_sends(const Harness &h, std::string_view token) {
    int n = 0;
    for (const auto &s : h.http.seen)
        n += s.endpoint == Endpoint::token && form_value_is(s.form, token) &&
             form_value_is(s.form, "cid-A");
    return n;
}
// Runs maintain turns until `done` holds (at most 6 turns; the turn count is not asserted).
void turns_until(Harness &h, const std::function<bool()> &done) {
    for (int i = 0; i < 6 && !done(); ++i)
        h.auth->maintain();
}
bool ended(const Harness &h, std::uint64_t g) {
    return std::ranges::find(h.observer.ended_calls, std::pair{GrantRole::bot, g}) !=
           h.observer.ended_calls.end();
}
// Validate requests after request index `from` whose credential is exactly `token`.
int validations_of(const Harness &h, std::size_t from, std::string_view token) {
    int n = 0;
    for (auto i = from; i < h.http.seen.size(); ++i)
        for (const auto &[name, value] : h.http.seen[i].request.headers)
            n += h.http.seen[i].endpoint == Endpoint::validate && credential_token(value) == token;
    return n;
}
// Index in http.seen of the first request to `e` (seen.size() when none).
std::size_t first_request(const Harness &h, Endpoint e) {
    for (std::size_t i = 0; i < h.http.seen.size(); ++i)
        if (h.http.seen[i].endpoint == e)
            return i;
    return h.http.seen.size();
}
std::size_t nth_stage_event(const Harness &h, std::size_t k) {
    for (std::size_t i = 0, seen = 0; i < h.events.size(); ++i)
        if (h.events[i] == "stage" && seen++ == k)
            return i;
    return h.events.size();
}
} // namespace

class TwitchRefresh : public QObject {
    Q_OBJECT
  private slots:
    // Ex. 20 (§2 l.42-48): a lease at g with no I/O.
    void EX20_lease_healthy() {
        Harness h;
        h.start_healthy(Slot::bot, bot_g1);
        ready(h);
        settle(h);
        const auto requests = h.http.seen.size();
        const int loads = h.store.loads;
        auto out = h.auth->acquire_user_token(GrantRole::bot, chat);
        auto *lease = std::get_if<TokenLease>(&out);
        QVERIFY(lease);
        QCOMPARE(lease->generation, 1u);
        QCOMPARE(text_of(lease->access_token.bytes()), std::string("at-0"));
        QCOMPARE(lease->user_id, std::string("u-200"));
        QCOMPARE(h.http.seen.size(), requests);
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.store.staged.size(), 0u);
    }

    // Ex. 21 (§2 l.60-61; §6 l.216-226): acquisitions dispatched during the flow, after the marker
    // commit and before the replacement commit, both get g + 1. The interface is synchronous, so
    // the fake refresh exchange posts the two acquisitions onto the test thread's event loop
    // (plan point P6); they run once the flow returns.
    void EX21_waiters_get_new_generation() {
        Harness h;
        near_margin(h);
        refresh_ok(h, "at-2", "rt-2");
        std::vector<Outcome<TokenLease>> leases;
        QObject ctx; // the queued calls' context: destroyed first, so they never outlive this row
        bool posted = false;
        h.http.on_exchange = [&](const HttpRequest &r) {
            if (endpoint_of(r.url) != Endpoint::token || posted)
                return;
            posted = true;
            for (int i = 0; i < 2; ++i)
                QMetaObject::invokeMethod(
                    &ctx,
                    [&] { leases.push_back(h.auth->acquire_user_token(GrantRole::bot, chat)); },
                    Qt::QueuedConnection);
        };
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QVERIFY(h.store.staged.size() >= 2);
        QCoreApplication::processEvents();
        QCOMPARE(refresh_sends(h, "rt-0"), 1); // one refresh exchange
        QCOMPARE(h.http.count(Endpoint::token), 1);
        int markers = 0;
        for (const auto &s : h.store.staged)
            markers += s.outcome.result == StageResult::committed && !s.writes.empty() &&
                       same_grant(s.writes[0].second, with(bot_g1, 4, 0, 1, "at-0", "rt-0"));
        QCOMPARE(markers, 1);
        // V1091-1 (§6 l.216-222; records l.59-63): the committed marker precedes the exchange.
        std::size_t marker_event = h.events.size();
        for (std::size_t k = 0; k < h.store.staged.size(); ++k)
            if (h.store.staged[k].outcome.result == StageResult::committed &&
                same_grant(h.store.staged[k].writes.at(0).second,
                           with(bot_g1, 4, 0, 1, "at-0", "rt-0"))) {
                marker_event = nth_stage_event(h, k);
                break;
            }
        const auto exchange_event =
            std::size_t(std::ranges::find(h.events, std::string("http:token")) - h.events.begin());
        QVERIFY(marker_event < exchange_event);
        QVERIFY(exchange_event < h.events.size());
        QCOMPARE(leases.size(), 2u);
        for (auto &out : leases) {
            auto *lease = std::get_if<TokenLease>(&out);
            QVERIFY(lease);
            QCOMPARE(lease->generation, 2u);
            QCOMPARE(text_of(lease->access_token.bytes()), std::string("at-2"));
        }
    }

    // Ex. 22 (D3, D4; PR #960 l.251; §6 l.226): a valid replacement gives healthy g + 1; a
    // validation of the new token that returns 401, `cid-B`, `u-900` or `outcome_unknown` gives
    // `03`{refresh_uncertain} at g + 1 (as ex. 22 states), then cleanup of at-2.
    void EX22_refresh_result_data() {
        QTest::addColumn<QString>("validate");
        for (auto v : {"valid", "status_401", "client_cid_b", "user_u900", "outcome_unknown"})
            QTest::newRow(v) << QString::fromLatin1(v);
    }
    void EX22_refresh_result() {
        QFETCH(QString, validate);
        const auto v = validate.toStdString();
        Harness h;
        near_margin(h);
        const auto from = h.events.size();
        refresh_ok(h, "at-2", "rt-2");
        auto other = [&](std::string cid, std::string user) {
            h.http.validate_by_token["at-2"] = HttpResponse{200,
                                                            {},
                                                            json({{"client_id", cid},
                                                                  {"login", "\"botty\""},
                                                                  {"scopes", "[\"chat:read\"]"},
                                                                  {"user_id", user},
                                                                  {"expires_in", "5011271"}})};
        };
        if (v == "status_401")
            h.http.validate_by_token["at-2"] = HttpResponse{401, {}, "{}"};
        else if (v == "client_cid_b")
            other("\"cid-B\"", "\"u-200\"");
        else if (v == "user_u900")
            other("\"cid-A\"", "\"u-900\"");
        else if (v == "outcome_unknown") {
            h.http.validate_by_token.erase("at-2");
            h.http.fail(Endpoint::validate, TransportFailure::outcome_unknown);
        }
        settle(h);
        QCOMPARE(refresh_sends(h, "rt-0"), 1); // I333-REFRESH-TOKENS: rt-0 and cid-A, whole
        // V1091-2 (PR #960 l.251; §6 l.226): exactly at-2 is validated after the refresh exchange.
        QVERIFY(validations_of(h, first_request(h, Endpoint::token) + 1, "at-2") >= 1);
        if (v == "valid") {
            QVERIFY(
                same_grant(h.store.values.at(Slot::bot), with(bot_g1, 2, 0, 2, "at-2", "rt-2")));
            QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
            QCOMPARE(h.auth->health(GrantRole::bot).generation, 2u);
            QVERIFY(ended(h, 1));
            return;
        }
        QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 3, 3, 2, "", "")));
        QCOMPARE(h.auth->health(GrantRole::bot).reason,
                 std::optional<ReauthorizationReason>(ReauthorizationReason::refresh_uncertain));
        QVERIFY(revoked_after_clean_load(h, from, "http:token", "at-2"));
    }

    // Ex. 23a (§3 l.113-117; §6 l.226): a held refresh result, then the re-stage commits.
    void EX23a_held_refresh_result() {
        Harness h;
        near_margin(h);
        refresh_ok(h, "at-2", "rt-2");
        h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back}};
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QCOMPARE(h.store.staged.size(), 2u);
        QCOMPARE(h.store.staged[1].outcome.result, StageResult::rolled_back);
        QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 4, 0, 1, "at-0", "rt-0")));
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        QVERIFY(ended(h, 1));
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        turns_until(h, [&] { return h.store.staged.size() >= 3; });
        QVERIFY(h.store.staged.size() >= 3); // R333R-4
        QCOMPARE(h.store.staged[2].outcome.result, StageResult::committed);
        QCOMPARE(h.http.count(Endpoint::token), 1); // no refresh in between
        // §3 l.113-115: a held candidate is re-staged as it is; only a dropped one is cleaned up
        // (l.130), so the installed at-2 is never revoked (R333R-1).
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::bot).generation, 2u);
    }

    // Ex. 23b (§3 l.132-137; §6 l.234-235; V333-38): a refresh-flow unit ends writer_terminal,
    // and the restart classifies the postimage that landed (R333R-7: each tag drives its own unit).
    void EX23b_restart_postimage_data() {
        QTest::addColumn<int>("postimage");
        QTest::newRow("result_unit_not_landed_04_g1") << 0;
        QTest::newRow("result_unit_landed_02_g2") << 1;
        QTest::newRow("not_sent_clear_landed_02_g1") << 2;
        QTest::newRow("rejected_write_landed_03_g2") << 3;
    }
    void EX23b_restart_postimage() {
        QFETCH(int, postimage);
        Harness h;
        near_margin(h);
        if (postimage == 2)
            h.http.fail(Endpoint::token, TransportFailure::not_sent);
        else if (postimage == 3)
            h.http.reply(Endpoint::token, 401, "{}");
        else
            refresh_ok(h, "at-2", "rt-2");
        // The marker commits; the next unit (result, clear or `03` write) ends writer_terminal.
        h.store.stage_script = {{StageResult::committed, true},
                                {StageResult::writer_terminal, postimage != 0}};
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QVERIFY(h.store.staged.size() >= 2);
        QVERIFY(!h.auth->guidance(context()).store_available);
        const GrantFields disk[] = {with(bot_g1, 4, 0, 1, "at-0", "rt-0"),
                                    with(bot_g1, 2, 0, 2, "at-2", "rt-2"), bot_g1,
                                    with(bot_g1, 3, 1, 2, "", "")};
        QVERIFY(same_grant(h.store.values.at(Slot::bot), disk[postimage]));
        const auto requests = h.http.seen.size();
        h.make().start();
        settle(h);
        if (postimage == 0) { // `04` → V11 → refresh_uncertain, nothing sent
            QCOMPARE(h.http.seen.size(), requests);
            QCOMPARE(
                h.auth->health(GrantRole::bot).reason,
                std::optional<ReauthorizationReason>(ReauthorizationReason::refresh_uncertain));
        } else if (postimage == 1) { // validated freshly
            QVERIFY(validations_of(h, requests, "at-2") >= 1);
        } else if (postimage == 2) { // validated normally
            QVERIFY(validations_of(h, requests, "at-0") >= 1);
        } else { // `03`{rejected}: no refresh and no validation
            QCOMPARE(h.http.seen.size(), requests);
            QCOMPARE(h.auth->health(GrantRole::bot).reason,
                     std::optional<ReauthorizationReason>(ReauthorizationReason::rejected));
        }
    }

    // Ex. 24 (records V10/V11; §5 l.194; C333-V11Q): a loaded `04` is never leased or sent; the
    // first maintain turn stages V11.
    void EX24_loaded_marker() {
        Harness h;
        h.stored_application();
        const auto marker = grant_bytes(with(bot_g1, 4, 0, 1, "at-0", "rt-0"));
        h.store.values[Slot::bot] = marker;
        h.auth->start();
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        QCOMPARE(h.store.staged.size(), 0u); // queued, not staged by start()
        h.auth->maintain();
        QCOMPARE(h.store.staged.size(), 1u);
        QCOMPARE(guard_of(h.store.staged[0], Slot::bot),
                 std::optional<std::optional<Bytes>>(marker));
        QVERIFY(same_grant(h.store.staged[0].writes.at(0).second, with(bot_g1, 3, 3, 2, "", "")));
        settle(h);
        QCOMPARE(h.auth->health(GrantRole::bot).reason,
                 std::optional<ReauthorizationReason>(ReauthorizationReason::refresh_uncertain));
        QCOMPARE(h.http.seen.size(), 0u);
    }

    // Ex. 25a (§6 l.217; V333-40, V333-42): a recoverable marker unit leaves g leasable.
    void EX25a_marker_recoverable_data() {
        QTest::addColumn<int>("result");
        QTest::newRow("rolled_back") << int(StageResult::rolled_back);
        QTest::newRow("not_started_busy") << int(StageResult::not_started);
    }
    void EX25a_marker_recoverable() {
        QFETCH(int, result);
        Harness h;
        near_margin(h);
        const auto stored = h.store.values.at(Slot::bot);
        h.store.stage_script = {{static_cast<StageResult>(result)}};
        turns_until(h, [&] { return !h.store.staged.empty(); });
        QCOMPARE(h.store.values.at(Slot::bot), stored);
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        QVERIFY(h.auth->guidance(context()).store_available); // still admitted
        QCOMPARE(h.http.count(Endpoint::token), 0);
        turns_until(h, [&] { return h.store.staged.size() >= 2; }); // retried (§3 l.102)
        QVERIFY(h.store.staged.size() >= 2);
        QVERIFY(same_grant(h.store.staged[1].writes.at(0).second,
                           with(bot_g1, 4, 0, 1, "at-0", "rt-0")));
    }

    // Ex. 25b (§6 l.218-220; §3 l.132-137): a terminal marker unit sends nothing; restart reads
    // back what landed.
    void EX25b_marker_terminal_data() {
        QTest::addColumn<bool>("landed");
        QTest::newRow("disk_02_g1") << false;
        QTest::newRow("disk_04_g1") << true;
    }
    void EX25b_marker_terminal() {
        QFETCH(bool, landed);
        Harness h;
        near_margin(h);
        h.store.stage_script = {{StageResult::writer_terminal, landed}};
        turns_until(h, [&] { return !h.store.staged.empty(); });
        QCOMPARE(h.http.count(Endpoint::token), 0);
        QVERIFY(!h.auth->guidance(context()).store_available);
        const auto requests = h.http.seen.size();
        h.make().start();
        settle(h);
        if (!landed) {
            QVERIFY(validations_of(h, requests, "at-0") >= 1);
        } else {
            QCOMPARE(h.http.seen.size(), requests);
            QCOMPARE(
                h.auth->health(GrantRole::bot).reason,
                std::optional<ReauthorizationReason>(ReauthorizationReason::refresh_uncertain));
        }
    }

    // Ex. 25c (§6 l.228): margin refresh, not_sent, clear committed: g still leasable.
    void EX25c_not_sent_margin() {
        Harness h;
        near_margin(h);
        const auto stored = h.store.values.at(Slot::bot);
        h.http.fail(Endpoint::token, TransportFailure::not_sent);
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QVERIFY(h.store.staged.size() >= 2);
        QVERIFY(same_grant(h.store.staged.at(1).writes.at(0).second, bot_g1)); // clear: `02`@1
        QCOMPARE(guard_of(h.store.staged[1], Slot::bot),
                 std::optional<std::optional<Bytes>>(
                     grant_bytes(with(bot_g1, 4, 0, 1, "at-0", "rt-0"))));
        QCOMPARE(h.store.values.at(Slot::bot), stored);
        QVERIFY(h.auth->lease_current(GrantRole::bot, 1));
        auto out = h.auth->acquire_user_token(GrantRole::bot, chat);
        auto *lease = std::get_if<TokenLease>(&out);
        QVERIFY(lease);
        QCOMPARE(lease->generation, 1u);
    }

    // Ex. 25d (§5 l.205; §6 l.228): a 401-trigger refresh, not_sent, clear committed: uncertain.
    void EX25d_not_sent_after_401() {
        Harness h;
        h.start_healthy(Slot::bot, bot_g1);
        ready(h);
        settle(h);
        h.http.validate_by_token["at-0"] = HttpResponse{401, {}, "{}"};
        h.http.fail(Endpoint::token, TransportFailure::not_sent);
        h.auth->report_rejected(GrantRole::bot, 1);
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QVERIFY(h.store.staged.size() >= 2);
        QVERIFY(ended(h, 1));
        QVERIFY(same_grant(h.store.staged.at(1).writes.at(0).second, bot_g1));
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
    }

    // Ex. 25e (§3 l.113-117; §6 l.228): a held clear: uncertain, ended, no refresh until it
    // commits.
    void EX25e_held_clear() {
        Harness h;
        near_margin(h);
        h.http.fail(Endpoint::token, TransportFailure::not_sent);
        h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back}};
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QVERIFY(h.store.staged.size() >= 2);
        QCOMPARE(h.store.staged.at(1).outcome.result, StageResult::rolled_back);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        QVERIFY(ended(h, 1));
        h.store.stage_script = {{StageResult::rolled_back}};
        h.auth->maintain(); // re-staged, still held
        QCOMPARE(h.http.count(Endpoint::token), 1);
        turns_until(h, [&] { return h.store.values.at(Slot::bot) == grant_bytes(bot_g1); });
        QCOMPARE(h.store.values.at(Slot::bot), grant_bytes(bot_g1)); // the clear commits
    }

    // Ex. 25f (§3 l.100, l.132-137; 333.26): writer_unavailable on the marker unit.
    void EX25f_marker_writer_unavailable() {
        Harness h;
        near_margin(h);
        const auto stored = h.store.values.at(Slot::bot);
        h.store.stage_script = {{StageResult::writer_unavailable}};
        turns_until(h, [&] { return !h.store.staged.empty(); });
        QCOMPARE(h.store.values.at(Slot::bot), stored);
        QCOMPARE(h.audit.facts.size(), 0u);
        QVERIFY(!h.auth->guidance(context()).store_available);
        QVERIFY(ended(h, 1));
        QVERIFY(!h.auth->lease_current(GrantRole::bot, 1));
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        settle(h);
        QCOMPARE(h.http.count(Endpoint::token), 0);
        QCOMPARE(h.store.staged.size(), 1u);
    }

    // Ex. 26 (333.5; D4; §6 l.227-231): no automatic retry of a possibly consumed refresh token.
    void EX26_refresh_failures_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("outcome_unknown") << 0;
        QTest::newRow("status_503") << 1;
        QTest::newRow("status_400") << 2;
        QTest::newRow("status_401") << 3;
    }
    void EX26_refresh_failures() {
        QFETCH(int, variant);
        Harness h;
        near_margin(h);
        if (variant == 0)
            h.http.fail(Endpoint::token, TransportFailure::outcome_unknown);
        else
            h.http.reply(Endpoint::token,
                         variant == 1   ? 503
                         : variant == 2 ? 400
                                        : 401,
                         "{\"status\":0,\"message\":\"x\"}");
        settle(h);
        *h.clock.utc += 3600000;
        *h.clock.elapsed += 3600000;
        settle(h);
        QCOMPARE(h.http.count(Endpoint::token), 1); // invoked exactly once
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        QVERIFY(same_grant(h.store.values.at(Slot::bot),
                           with(bot_g1, 3, variant == 3 ? 1 : 3, 2, "", "")));
    }

    // Ex. 39 (D4 "may change"; §6 l.231-232): a returned rt-0 is sent once more by the next
    // refresh; an uncertain attempt's token is never sent again.
    void EX39_next_refresh_token() {
        Harness h;
        near_margin(h);
        refresh_ok(h, "at-2", "rt-0", "400"); // the replacement keeps rt-0
        turns_until(h, [&] { return h.auth->health(GrantRole::bot).generation == 2; });
        QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 2, 0, 2, "at-2", "rt-0")));
        *h.clock.utc += 200000; // into the new margin
        *h.clock.elapsed += 200000;
        refresh_ok(h, "at-3", "rt-3");
        settle(h);
        QCOMPARE(refresh_sends(h, "rt-0"), 2); // once per refresh
        QCOMPARE(h.auth->health(GrantRole::bot).generation, 3u);

        // Ex. 39's second claim: that attempt's token and its superseded record are never sent
        // again (§6 l.231): no later refresh with rt-0, and no validate or revoke carrying at-0.
        Harness lost;
        near_margin(lost);
        lost.http.fail(Endpoint::token, TransportFailure::outcome_unknown);
        settle(lost);
        *lost.clock.utc += 3600000;
        *lost.clock.elapsed += 3600000;
        settle(lost);
        QCOMPARE(refresh_sends(lost, "rt-0"), 1);
        // V1091-3 (PR #960 l.273; §6 l.231-233): from the request right after the actual first
        // exchange on, no form on any endpoint carries rt-0 or at-0, and no header carries at-0.
        const auto after = first_request(lost, Endpoint::token) + 1;
        QVERIFY(after <= lost.http.seen.size());
        QCOMPARE(validations_of(lost, after, "at-0"), 0);
        for (auto i = after; i < lost.http.seen.size(); ++i) {
            QVERIFY(!form_value_is(lost.http.seen[i].form, "rt-0"));
            QVERIFY(!form_value_is(lost.http.seen[i].form, "at-0"));
            for (const auto &[name, value] : lost.http.seen[i].request.headers)
                QVERIFY(credential_token(value) != "at-0");
        }
    }

    // Ex. 44 (§3 l.119-130; V333-32): a held result's re-stage ends stale; the postimage decides.
    void EX44_held_result_stale_data() {
        QTest::addColumn<int>("postimage");
        QTest::newRow("active_02_g5_sent") << 0;
        QTest::newRow("absent_01_g6") << 1;
        QTest::newRow("rejected_03_g6") << 2;
    }
    void EX44_held_result_stale() {
        QFETCH(int, postimage);
        Harness h;
        const auto g5 = with(bot_g1, 2, 0, 5, "at-0", "rt-0");
        near_margin(h, g5);
        refresh_ok(h, "at-2", "rt-2");
        h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back}};
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QVERIFY(h.store.staged.size() >= 2);
        const GrantFields disk[] = {
            g5, {2, 1, 0, 6, "", "", "", "", "", 0, {}}, with(bot_g1, 3, 1, 6, "", "")};
        h.store.values[Slot::bot] = grant_bytes(disk[postimage]);
        const auto k = h.store.staged.size();
        turns_until(h, [&] { return h.store.staged.size() > k; });
        QVERIFY(h.store.staged.size() > k);
        QCOMPARE(h.store.staged.at(k).outcome.result, StageResult::stale);
        settle(h);
        // R333R-1: no revoke before the stale re-stage (the held candidate keeps at-2, §3
        // l.113-115)
        const auto stale_at = nth_stage_event(h, k);
        for (std::size_t i = 0; i < stale_at && i < h.events.size(); ++i)
            QVERIFY(h.events[i] != "http:revoke");
        QVERIFY(revoked_after_clean_load(h, stale_at, "stage", "at-2"));
        const auto health = h.auth->health(GrantRole::bot);
        if (postimage == 0) { // this process sent g5's refresh: `03`{refresh_uncertain} at 6
            QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 3, 3, 6, "", "")));
            QCOMPARE(health.reason, std::optional<ReauthorizationReason>(
                                        ReauthorizationReason::refresh_uncertain));
        } else if (postimage == 1) {
            QCOMPARE(health.state, GrantState::absent);
        } else {
            QCOMPARE(health.reason,
                     std::optional<ReauthorizationReason>(ReauthorizationReason::rejected));
        }
        QVERIFY(refused_with(h.auth->acquire_user_token(GrantRole::bot, chat),
                             Refusal::grant_unavailable));
        QVERIFY(!begin(h, GrantRole::broadcaster).empty()); // admission released
    }

    // I333-EX41-25e: ex. 41 with 25e's held not_sent clear as the held unit (333.34; §4 l.151;
    // §7 l.253).
    void EX41_25e_held_clear_admission() {
        Harness h;
        near_margin(h);
        const auto state = begin(h, GrantRole::broadcaster);
        QVERIFY(!state.empty());
        h.http.fail(Endpoint::token, TransportFailure::not_sent);
        h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back}};
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QVERIFY(h.store.staged.size() >= 2);
        QCOMPARE(h.store.staged.at(1).outcome.result, StageResult::rolled_back);
        const auto requests = h.http.seen.size();
        const auto units = h.store.staged.size();
        const int loads = h.store.loads;
        QVERIFY(refused_with(cb(h, state), Refusal::store_failed));
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context()),
                             Refusal::store_failed));
        QVERIFY(refused_with(
            h.auth->submit_application(binding(), "cid-A", bytes_of("sec-2"), context()),
            Refusal::store_failed));
        QCOMPARE(h.http.seen.size(), requests);
        QCOMPARE(h.store.staged.size(), units);
        QCOMPARE(h.store.loads, loads);
        turns_until(h, [&] { return h.store.values.at(Slot::bot) == grant_bytes(bot_g1); });
        link_ok(h, "u-100", "[\"chat:read\"]");
        auto out = cb(h, state);
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, GrantState::healthy);
    }
};

QTEST_GUILESS_MAIN(TwitchRefresh)
#include "refresh_tests.moc"
