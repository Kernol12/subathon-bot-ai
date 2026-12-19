// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 PR2c: management against stored grants: credential change (PR #960 ex. 31-33),
// bounds and unreadable slots (ex. 36), a held service unit (ex. 41, substitute row), terminal
// writer outcomes (ex. 43), refusal precedence (E_C5) and a credential change with an unreadable
// grant (C333-UNREAD), and the I4 rows R333I4-2, I333-RETRY (333.50, 333.51) and V333I4-2.
// State §3-§6, §7; PR §4; C333-V11Q.
#include "flows.hpp"
#include <limits>

using namespace twitch_test;

namespace {
// A clean client-credentials probe of the submitted pair (state §4 Probe).
void probe(Harness &h, std::string_view client_id = "\"cid-A\"") {
    h.http.reply(Endpoint::token, 200, json({{"access_token", "\"app-2\""}}));
    h.http.reply(Endpoint::validate, 200,
                 json({{"client_id", client_id},
                       {"login", "null"},
                       {"scopes", "[]"},
                       {"user_id", "null"},
                       {"expires_in", "5011271"}}));
}
Outcome<ApplicationGuidance> change(Harness &h, std::string_view cid, std::string_view secret) {
    return h.auth->submit_application(binding(), cid, bytes_of(secret), context());
}
// Index of the first `name` event at or after `from` (events.size() when none).
std::size_t first(const Harness &h, std::size_t from, std::string_view name) {
    while (from < h.events.size() && h.events[from] != name)
        ++from;
    return from;
}
// Event index of staged unit `k` (each staged unit logs one "stage" event, in order).
std::size_t stage_event(const Harness &h, std::size_t k) {
    std::size_t seen = 0;
    for (std::size_t i = 0; i < h.events.size(); ++i)
        if (h.events[i] == "stage" && seen++ == k)
            return i;
    return h.events.size();
}
// True when some load after event index `after` reads `slot` (load slots are recorded in order).
bool reloads_after(const Harness &h, std::size_t after, Slot slot) {
    std::size_t load = 0;
    for (std::size_t i = 0; i < h.events.size(); ++i) {
        if (h.events[i] != "load")
            continue;
        const auto &read = h.store.load_slots.at(load++);
        if (i > after && std::ranges::find(read, slot) != read.end())
            return true;
    }
    return false;
}
// The V11 rewrite of the loaded bot `04`: `03`{refresh_uncertain} at g + 1, identities kept.
const GrantFields bot_v11{2, 3, 3, 2, "cid-A", "u-200", "botty", "", "", 0, {}};
// The stored loaded `04` (V10-shaped) bot record, and its V11-shaped rewrite targets.
const GrantFields bot_marker{2, 4, 0, 1, "cid-A", "u-200", "botty", "at-9", "rt-9", 0, {}};
// A held service unit: a loaded bot `04` whose first V11 staging (C333-V11Q) is rolled back,
// which state §3 l.113-115 holds and re-stages (ex. 41 substitute for 25e, 333.34 Q2).
void hold_v11(Harness &h) {
    h.store.values[Slot::bot] = grant_bytes(bot_marker);
    h.store.stage_script.push_back({StageResult::rolled_back});
}
bool sent_anywhere(const Harness &h, std::string_view value) {
    for (const auto &s : h.http.seen) {
        if (s.request.form_body.find(value) != std::string::npos ||
            s.request.url.find(value) != std::string::npos)
            return true;
        for (const auto &[name, v] : s.request.headers)
            if (v.find(value) != std::string::npos)
                return true;
    }
    return false;
}
// I333-RETRY (advisor 333.50; §5 l.195, §6 l.228): a stored bot `02`@1 answers 401 at start-up,
// so it is refreshed; that refresh is not_sent and the clear (`02`@1, guarded by the marker)
// commits, leaving the role uncertain. Stops at the end of the clear's turn; `script` is the
// stage script (empty: every unit runs normally).
void cleared_after_not_sent(Harness &h, std::deque<FakeStore::Scripted> script = {}) {
    h.start_healthy(Slot::bot, bot_g1);
    h.http.validate_by_token["at-0"] = HttpResponse{401, {}, "{}"};
    h.http.fail(Endpoint::token, TransportFailure::not_sent);
    h.store.stage_script = std::move(script);
    ready(h);
    turns_until(h, [&] { return refresh_sends(h, "rt-0") >= 1; });
}

} // namespace

class TwitchManagement : public QObject {
    Q_OBJECT
  private slots:
    // Ex. 31 (333.22; V333-34, V333-37; R333-P4): a same-ID secret change with both grants
    // healthy, with the bot `03`{rejected}, and with the bot a loaded `04` (C333-V11Q).
    void EX31_secret_change() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        const auto before = h.store.values;
        const auto from = h.events.size();
        const auto requests = h.http.seen.size();
        probe(h);
        QVERIFY(std::holds_alternative<ApplicationGuidance>(change(h, "cid-A", "sec-2")));
        QCOMPARE(h.http.seen.size() - requests, 2u); // only the probe's two calls (§4 l.177)
        const auto validated = first(h, from, "http:validate"), unit = first(h, from, "stage");
        QVERIFY(unit < h.events.size());
        int ended_between = 0; // §4 l.170: after the probe and before the write
        for (auto i = validated; i < unit; ++i)
            ended_between += h.events[i] == "ended";
        QCOMPARE(ended_between, 2);
        QVERIFY(std::ranges::find(h.observer.ended_calls,
                                  std::pair{GrantRole::broadcaster, std::uint64_t{1}}) !=
                h.observer.ended_calls.end());
        QVERIFY(std::ranges::find(h.observer.ended_calls,
                                  std::pair{GrantRole::bot, std::uint64_t{1}}) !=
                h.observer.ended_calls.end());
        const auto &staged = h.store.staged.back();
        for (auto slot : {Slot::application, Slot::broadcaster, Slot::bot})
            QCOMPARE(guard_of(staged, slot),
                     std::optional<std::optional<Bytes>>(before.at(slot))); // exact bytes
        QCOMPARE(h.store.values.at(Slot::application), application_bytes("cid-A", "sec-2"));
        QVERIFY(same_grant(h.store.values.at(Slot::broadcaster),
                           {1, 3, 2, 2, "cid-A", "u-100", "caster", "", "", 0, {}}));
        QVERIFY(same_grant(h.store.values.at(Slot::bot),
                           {2, 3, 2, 2, "cid-A", "u-200", "botty", "", "", 0, {}}));
        QVERIFY(staged.authority && staged.authority->require_fresh);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).reason,
                 std::optional<ReauthorizationReason>(ReauthorizationReason::application_changed));
        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].operation, Operation::configure_application);
        QVERIFY(!h.audit.facts[0].role);
        QCOMPARE(h.audit.facts[0].outcome, AuditOutcome::application_configured); // R333-P4

        Harness rejected;
        rejected.start_healthy(Slot::broadcaster, broadcaster_u100);
        rejected.store.values[Slot::bot] =
            grant_bytes({2, 3, 1, 2, "cid-A", "u-200", "botty", "", "", 0, {}});
        ready(rejected);
        settle(rejected);
        probe(rejected);
        QVERIFY(std::holds_alternative<ApplicationGuidance>(change(rejected, "cid-A", "sec-2")));
        QVERIFY(same_grant(rejected.store.values.at(Slot::bot),
                           {2, 3, 2, 3, "cid-A", "u-200", "botty", "", "", 0, {}}));

        Harness marker; // C333-V11Q: start() only queues the V11 rewrite; no maintain turn yet
        marker.start_healthy(Slot::broadcaster, broadcaster_u100);
        marker.store.values[Slot::bot] = grant_bytes(bot_marker);
        const auto marker_bytes = marker.store.values.at(Slot::bot);
        ready(marker);
        probe(marker);
        QVERIFY(std::holds_alternative<ApplicationGuidance>(change(marker, "cid-A", "sec-2")));
        QVERIFY(same_grant(marker.store.values.at(Slot::bot),
                           {2, 3, 2, 2, "cid-A", "u-200", "botty", "", "", 0, {}}));
        settle(marker); // the queued V11 staging now fails its guard and reconciles
        std::size_t v11 = marker.store.staged.size();
        for (std::size_t k = 0; k < marker.store.staged.size(); ++k)
            if (marker.store.staged[k].outcome.result == StageResult::stale &&
                guard_of(marker.store.staged[k], Slot::bot) ==
                    std::optional<std::optional<Bytes>>(marker_bytes))
                v11 = k;
        QVERIFY(v11 < marker.store.staged.size());
        // §3 l.119: after stale, reload the affected slot (the bot) (V1087-3)
        QVERIFY(reloads_after(marker, stage_event(marker, v11), Slot::bot));
        QVERIFY(same_grant(marker.store.values.at(Slot::bot),
                           {2, 3, 2, 2, "cid-A", "u-200", "botty", "", "", 0, {}}));
        QCOMPARE(marker.auth->health(GrantRole::bot).reason,
                 std::optional<ReauthorizationReason>(ReauthorizationReason::application_changed));
        QVERIFY(!sent_anywhere(marker, "at-9") && !sent_anywhere(marker, "rt-9")); // never sent
    }

    // Ex. 32 (333.22; V333-27): a new client ID with only the broadcaster linked. V333-39: the
    // stale branch reconciles through §3 (l.108-128), not "§5".
    void EX32_client_id_change() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        ready(h);
        settle(h);
        probe(h, "\"cid-B\"");
        QVERIFY(std::holds_alternative<ApplicationGuidance>(change(h, "cid-B", "sec-2")));
        QCOMPARE(h.store.values.at(Slot::application), application_bytes("cid-B", "sec-2"));
        QVERIFY(same_grant(h.store.values.at(Slot::broadcaster),
                           {1, 3, 2, 2, "cid-A", "u-100", "caster", "", "", 0, {}}));
        QVERIFY(!h.store.values.contains(Slot::bot));
        QCOMPARE(guard_of(h.store.staged.back(), Slot::bot),
                 std::optional<std::optional<Bytes>>(std::in_place, std::nullopt));

        for (auto result : {StageResult::rolled_back, StageResult::stale}) {
            Harness f;
            f.start_healthy(Slot::broadcaster, broadcaster_u100);
            ready(f);
            settle(f);
            const auto before = f.store.values;
            const auto from = f.events.size();
            probe(f, "\"cid-B\"");
            f.store.stage_script.push_back({result});
            QVERIFY(refused_with(change(f, "cid-B", "sec-2"), Refusal::store_failed));
            QCOMPARE(f.store.values, before); // nothing written
            QCOMPARE(f.auth->health(GrantRole::broadcaster).state, GrantState::uncertain);
            QVERIFY(!f.auth->lease_current(GrantRole::broadcaster, 1));
            QVERIFY(std::ranges::find(f.observer.ended_calls,
                                      std::pair{GrantRole::broadcaster, std::uint64_t{1}}) !=
                    f.observer.ended_calls.end()); // ex. 32: "broadcaster ended" (R333C-2)
            QCOMPARE(f.audit.facts.size(), 0u);
            if (result == StageResult::stale) { // §3 l.110, l.119: reload the affected grant
                const auto unit = first(f, from, "stage");
                QVERIFY(reloads_after(f, unit, Slot::broadcaster)); // V1087-3
            }
            const auto marked = f.store.staged.size();
            settle(f); // §3 l.128: an ended, unsent `02` refreshes for g + 1 under cid-A
            QVERIFY(f.store.staged.size() > marked);
            QVERIFY(same_grant(f.store.staged[marked].writes.at(0).second,
                               {1, 4, 0, 1, "cid-A", "u-100", "caster", "at-0", "rt-0", 0, {}}));
            bool refresh_sent = false;
            for (const auto &s : f.http.seen)
                refresh_sent =
                    refresh_sent || (s.endpoint == Endpoint::token &&
                                     s.request.form_body.find("rt-0") != std::string::npos &&
                                     s.request.form_body.find("cid-A") != std::string::npos);
            QVERIFY(refresh_sent);
        }
    }

    // Ex. 33 (§4 l.178): the same pair resubmitted: the probe runs, nothing else.
    void EX33_same_pair() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        ready(h);
        settle(h);
        const auto before = h.store.values;
        const auto ended = h.observer.ended_calls.size();
        probe(h);
        QVERIFY(std::holds_alternative<ApplicationGuidance>(change(h, "cid-A", "sec-1")));
        QCOMPARE(h.http.count(Endpoint::token), 1);
        QCOMPARE(h.store.staged.size(), 0u);
        QCOMPARE(h.store.values, before);
        QCOMPARE(h.audit.facts.size(), 0u);
        QCOMPARE(h.observer.ended_calls.size(), ended);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
    }

    // Ex. 36 (PR §4 bounds; §1; #270, #730): an over-long query, an ignored extra field, and an
    // unreadable slot (C333-1: only the target role's uncertain state is asserted).
    void EX36_bounds_fields_unreadable() {
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        // PR §4: only the query total (8193 > 8192) is over a bound. Every parameter stays clearly
        // under the 4096-byte parameter bound whether a parameter is measured as its value or as
        // `name=value` (a = 4065, b = 4064; R333C-1, R333C-7).
        QCOMPARE(state.size(), 43u); // C333-STATE; the sizes below depend on it
        std::string query = "code=c-1&state=" + state + "&a=" + std::string(4065, 'a') + "&b=";
        const auto rest = 8193 - query.size();
        QVERIFY(rest + 2 <= 4094); // `b=` plus its value, with margin
        QCOMPARE(rest, std::size_t{4064});
        query.append(rest, 'b');
        QCOMPARE(query.size(), 8193u);
        const int loads = h.store.loads;
        QVERIFY(refused_with(h.auth->complete_callback({query}), Refusal::resource_limit));
        QCOMPARE(h.http.seen.size(), 0u);
        QCOMPARE(h.store.loads, loads); // no store activity either (V1087-4)
        QCOMPARE(h.store.staged.size(), 0u);
        QVERIFY(refused_with(cb(h, state, "error=e"), Refusal::authorization_not_completed));

        Harness extra;
        ready(extra);
        extra.http.reply(Endpoint::token, 200,
                         json({{"access_token", "\"at-1\""}, {"refresh_token", "\"rt-1\""}}));
        extra.http.reply(Endpoint::validate, 200,
                         json({{"client_id", "\"cid-A\""},
                               {"login", "\"caster\""},
                               {"scopes", "[\"chat:read\"]"},
                               {"user_id", "\"u-100\""},
                               {"expires_in", "5011271"},
                               {"unknown_field", "\"x\""}}));
        auto linked = cb(extra, begin(extra, GrantRole::broadcaster));
        auto *healthy = std::get_if<GrantHealth>(&linked);
        QVERIFY(healthy);
        QCOMPARE(healthy->state, GrantState::healthy); // V1087-4

        Harness bad;
        bad.store.values[Slot::broadcaster] = grant_bytes(broadcaster_u100);
        bad.store.unreadable.insert(Slot::broadcaster);
        const auto preserved = bad.store.values.at(Slot::broadcaster);
        ready(bad);
        settle(bad);
        QCOMPARE(bad.auth->health(GrantRole::broadcaster).state, GrantState::uncertain);
        QVERIFY(refused_with(bad.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                           AuthorizationIntent::replace_account,
                                                           context()),
                             Refusal::credential_unreadable));
        settle(bad);
        QCOMPARE(bad.store.values.at(Slot::broadcaster), preserved);
        QCOMPARE(bad.http.count(Endpoint::revoke), 0);
    }

    // Ex. 41 (V333-28, V333-34), with the held V11 rewrite as its held service unit (333.34 Q2;
    // 25e itself is I333-EX41-25e in PR3). §4 l.151; §7 l.253.
    void EX41_held_unit_admission() {
        Harness h;
        h.stored_application();
        hold_v11(h);
        h.auth->start();
        const auto state = begin(h, GrantRole::broadcaster); // the V11 rewrite is only queued
        QVERIFY(!state.empty());
        h.auth->maintain(); // first staging: rolled back, so the unit is held
        QCOMPARE(h.store.staged.size(), 1u);
        const auto &held = h.store.staged[0]; // the V11 write (§5 l.194; C333-V11Q) (V1087-1)
        QCOMPARE(held.outcome.result, StageResult::rolled_back);
        QCOMPARE(guard_of(held, Slot::bot),
                 std::optional<std::optional<Bytes>>(grant_bytes(bot_marker)));
        QCOMPARE(held.writes.size(), 1u);
        QCOMPARE(held.writes[0].first, Slot::bot);
        QVERIFY(same_grant(held.writes[0].second, bot_v11));
        const auto requests = h.http.seen.size();
        const int loads = h.store.loads;
        QVERIFY(refused_with(cb(h, state), Refusal::store_failed));
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context()),
                             Refusal::store_failed));
        probe(h);
        QVERIFY(refused_with(
            h.auth->submit_application(binding(), "cid-A", bytes_of("sec-2"), context()),
            Refusal::store_failed));
        QCOMPARE(h.http.seen.size(), requests); // zero exchange, zero probe
        QCOMPARE(h.store.staged.size(), 1u);    // zero writes
        QCOMPARE(h.store.loads, loads);         // zero store reads (V1087-1)
        h.http.replies.clear();
        settle(h); // the re-staged V11 rewrite commits and releases admission
        QVERIFY(same_grant(h.store.values.at(Slot::bot), bot_v11)); // committed V11 postimage
        link_ok(h, "u-100");
        auto out = cb(h, state); // within the TTL, the same (unconsumed) attempt
        auto *g = std::get_if<GrantHealth>(&out);
        QVERIFY(g);
        QCOMPARE(g->state, GrantState::healthy);
    }

    // Ex. 43 (333.23, 333.24): terminal writer outcomes for a link unit and a cleanup load.
    void EX43_terminal_outcomes_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("committed_work_exception") << 0;
        QTest::newRow("rolled_back_work_exception") << 1;
        QTest::newRow("cleanup_load_protocol_error") << 2;
        QTest::newRow("shutting_down") << 3;
    }
    void EX43_terminal_outcomes() {
        QFETCH(int, variant);
        Harness h;
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        if (variant == 2) { // a refused link; its cleanup load ends writer_terminal
            link_ok(h, "u-100", "[\"bits:read\"]");
            h.store.load_hook = [&]() -> std::optional<LoadFailure> {
                if (std::ranges::find(h.events, std::string("http:validate")) != h.events.end())
                    return LoadFailure::writer_terminal;
                return std::nullopt;
            };
            QVERIFY(refused_with(cb(h, state), Refusal::scope_mismatch));
        } else {
            link_ok(h, "u-100", "[\"chat:read\"]");
            h.store.stage_script.push_back({StageResult::writer_terminal, variant == 0});
            QVERIFY(refused_with(cb(h, state), Refusal::store_failed));
        }
        settle(h);
        QVERIFY(!h.auth->guidance(context()).store_available);
        QCOMPARE(h.audit.facts.size(), 0u);
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
        h.store.load_hook = nullptr;
        if (variant == 0) // the landed `02` at g1 (§7 l.267-271; V1087-2)
            QVERIFY(same_grant(
                h.store.values.at(Slot::broadcaster),
                {1, 2, 0, 1, "cid-A", "u-100", "caster", "at-1", "rt-1", 0, {"chat:read"}}));
        const auto requests = h.http.seen.size();
        h.make().start();
        settle(h);
        if (variant ==
            0) { // §3 l.136-137, §5 l.194: the landed `02`@1 is validated, never replayed
            QCOMPARE(h.http.count(Endpoint::token), 1);
            bool validated = false;
            for (auto i = requests; i < h.http.seen.size(); ++i)
                for (const auto &[name, value] : h.http.seen[i].request.headers)
                    validated = validated || (h.http.seen[i].endpoint == Endpoint::validate &&
                                              credential_token(value) == "at-1"); // V1087-5
            QVERIFY(validated); // restart validates the landed record's access token
        } else {
            QVERIFY(!h.store.values.contains(Slot::broadcaster));
            QCOMPARE(h.http.seen.size(), requests);
        }
    }

    // E_C5 (C333-5; PR §4 precedence): with a held unit and no qualifying decision, management
    // calls refuse denied (precedence before store_failed), with no I/O.
    void E_C5_denied_before_store_failed() {
        Harness h;
        h.stored_application();
        hold_v11(h);
        h.auth->start();
        h.auth->maintain();
        QCOMPARE(h.store.staged.size(), 1u);
        const auto &held = h.store.staged[0]; // the held V11 write, as in EX41 (V1087-1, V1087-6)
        QCOMPARE(held.outcome.result, StageResult::rolled_back);
        QCOMPARE(guard_of(held, Slot::bot),
                 std::optional<std::optional<Bytes>>(grant_bytes(bot_marker)));
        QCOMPARE(held.writes.size(), 1u);
        QCOMPARE(held.writes[0].first, Slot::bot);
        QVERIFY(same_grant(held.writes[0].second, bot_v11));
        h.authority.sessions["S1"].rights.clear();
        const auto requests = h.http.seen.size();
        const int loads = h.store.loads;
        probe(h);
        QVERIFY(refused_with(change(h, "cid-A", "sec-2"), Refusal::denied));
        QVERIFY(refused_with(h.auth->begin_authorization(binding(), GrantRole::broadcaster,
                                                         AuthorizationIntent::link, context()),
                             Refusal::denied));
        QVERIFY(refused_with(h.auth->disconnect(binding(), GrantRole::bot), Refusal::denied));
        QCOMPARE(h.http.seen.size(), requests);
        QCOMPARE(h.store.loads, loads);
        QCOMPARE(h.store.staged.size(), 1u);
    }

    // I333-C333-1-C2-AFTER-CONTRACT under C333-UNREAD (1), (3) (advisor 333.39): the bot record is
    // readable by #270 but refused by TWA1 decoding (one trailing byte), so it is unreadable. A
    // credential change (sec-2) refuses credential_unreadable before the probe: no provider
    // request and no unit. §4 step 1's ended() comes after the probe, so the healthy broadcaster
    // is not ended. The bot stays uncertain (C333-AEAD as corrected), its record is preserved, and
    // the store stays available.
    void UNR03_credential_change_unreadable_grant() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        auto corrupt = grant_bytes(bot_u200);
        corrupt.push_back(0x00);
        h.store.values[Slot::bot] = corrupt;
        ready(h);
        settle(h);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        const auto before = h.store.values;
        const auto requests = h.http.seen.size(), staged = h.store.staged.size();
        const auto ended_before = h.observer.ended_calls.size();
        probe(h);
        QVERIFY(refused_with(change(h, "cid-A", "sec-2"), Refusal::credential_unreadable));
        QVERIFY(h.auth->guidance(context()).store_available); // one slot, not the store (333.36)
        QCOMPARE(h.http.seen.size(), requests);
        QCOMPARE(h.store.staged.size(), staged);
        QCOMPARE(h.observer.ended_calls.size(), ended_before);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        QCOMPARE(h.store.values, before);
        QCOMPARE(h.audit.facts.size(), 0u);
        QCOMPARE(h.http.count(Endpoint::revoke), 0);
    }

    // R333I4-2 (state §3 l.119-121, §2 l.50-55): a broadcaster disconnect unit ends `stale`, and
    // the reconcile reload of the broadcaster slot is load_failed once. That leaves the broadcaster
    // uncertain and retries; the bot, healthy and outside the unit, is not affected: no ended(bot),
    // no bot refresh, still healthy. The retry reads the broadcaster's postimage `03`{rejected}@2.
    void RC01_reconcile_failure_spares_other_role() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h);
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).state, GrantState::healthy);
        bool once = true;
        h.store.on_unit_entry = [&] {
            if (std::exchange(once, false))
                h.store.values[Slot::broadcaster] =
                    grant_bytes({1, 3, 1, 2, "cid-A", "u-100", "caster", "", "", 0, {}});
        };
        const auto units = h.store.staged.size();
        bool failed = false;
        h.store.load_hook = [&]() -> std::optional<LoadFailure> {
            if (h.store.staged.size() == units || std::exchange(failed, true))
                return std::nullopt;
            return LoadFailure::load_failed; // the first load after the unit only
        };
        QVERIFY(refused_with(h.auth->disconnect(binding(), GrantRole::broadcaster),
                             Refusal::store_failed));
        h.store.on_unit_entry = nullptr;
        QCOMPARE(h.store.staged.back().outcome.result, StageResult::stale);
        QVERIFY(failed);
        settle(h); // the retry
        QVERIFY(std::ranges::find(h.observer.ended_calls,
                                  std::pair{GrantRole::bot, std::uint64_t{1}}) ==
                h.observer.ended_calls.end());
        QVERIFY(!sent_anywhere(h, "rt-9"));
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::broadcaster).reason,
                 std::optional<ReauthorizationReason>(ReauthorizationReason::rejected));
    }

    // I333-RETRY row 1: the next maintain sends the same token once; 200 + valid → healthy g + 1.
    void RT01_not_sent_clear_retried() {
        Harness h;
        cleared_after_not_sent(h);
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        QCOMPARE(h.store.values.at(Slot::bot), grant_bytes(bot_g1)); // the clear committed
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
        refresh_ok(h, "at-2", "rt-2");
        h.auth->maintain();
        QCOMPARE(refresh_sends(h, "rt-0"), 2); // the same token, exactly once more
        turns_until(h, [&] { return h.auth->health(GrantRole::bot).generation == 2; });
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::healthy);
        QCOMPARE(h.auth->health(GrantRole::bot).generation, 2u);
        QCOMPARE(refresh_sends(h, "rt-0"), 2);
    }

    // I333-RETRY row 2: every retry is not_sent again (unscripted): one send per turn, none in
    // the turn whose clear committed.
    void RT02_repeated_not_sent_one_send_per_turn() {
        Harness h;
        cleared_after_not_sent(h);
        QCOMPARE(refresh_sends(h, "rt-0"), 1); // none in the clear's own turn
        for (int sends = 2; sends <= 4; ++sends) {
            h.auth->maintain();
            QCOMPARE(refresh_sends(h, "rt-0"), sends);
        }
        QCOMPARE(h.auth->health(GrantRole::bot).state, GrantState::uncertain);
    }

    // I333-RETRY row 3: the clear ends rolled_back (held) twice; nothing is sent until it commits,
    // and nothing in the turn it commits; the retry follows on the next turn.
    void RT03_held_clear_no_send() {
        Harness h;
        cleared_after_not_sent(h, {{StageResult::committed, true},
                                   {StageResult::rolled_back},
                                   {StageResult::rolled_back}});
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        h.auth->maintain(); // the held clear is re-staged: rolled_back again
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        h.auth->maintain(); // the clear commits
        QCOMPARE(h.store.values.at(Slot::bot), grant_bytes(bot_g1));
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        h.auth->maintain(); // the retry
        QCOMPARE(refresh_sends(h, "rt-0"), 2);
    }

    // 333.50 condition 4, 333.51 (state §3 store-unavailable: "No provider request is sent"): the
    // clear ends writer_terminal with its write landed, or writer_unavailable. Store-unavailable
    // wins: no retry is queued or sent, whatever landed on disk.
    void RT04_terminal_clear_no_retry_data() {
        QTest::addColumn<int>("result");
        QTest::addColumn<bool>("lands");
        QTest::newRow("writer_terminal_landed") << int(StageResult::writer_terminal) << true;
        QTest::newRow("writer_unavailable") << int(StageResult::writer_unavailable) << false;
    }
    void RT04_terminal_clear_no_retry() {
        QFETCH(int, result);
        QFETCH(bool, lands);
        Harness h;
        cleared_after_not_sent(
            h, {{StageResult::committed, true}, {static_cast<StageResult>(result), lands}});
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        QVERIFY(!h.auth->guidance(context()).store_available);
        if (lands)
            QCOMPARE(h.store.values.at(Slot::bot), grant_bytes(bot_g1)); // the clear landed
        settle(h);
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
    }

    // 333.51: the clear commits, so the retry is queued; then a load ends writer_terminal (a
    // callback's admission load) before the retry's turn. Store-unavailable wins: no send.
    void RT05_store_unavailable_from_load_no_retry() {
        Harness h;
        cleared_after_not_sent(h);
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
        const auto state = begin(h, GrantRole::broadcaster);
        QVERIFY(!state.empty());
        h.store.load_hook = [] { return std::optional(LoadFailure::writer_terminal); };
        QVERIFY(refused_with(cb(h, state), Refusal::store_failed));
        QVERIFY(!h.auth->guidance(context()).store_available);
        settle(h);
        QCOMPARE(refresh_sends(h, "rt-0"), 1);
    }

    // V333I4-2 (state §6 l.226, PR #960 ex. 22; §3 l.113-115, l.139): a start-up 401 refreshes the
    // bot; the refresh returns a pair whose access token is at-0 again, and its validation fails
    // (401), so `03`{refresh_uncertain} at g + 1 is written, then the new token is cleaned up. The
    // `03` unit is held once (rolled_back) and commits on the next turn. The cleanup follows the
    // commit: after it, no record holds at-0, and at-0 is revoked exactly once, after the commit.
    void RT06_held_rejection_then_cleanup() {
        Harness h;
        h.start_healthy(Slot::bot, bot_g1);
        h.http.validate_by_token["at-0"] = HttpResponse{401, {}, "{}"};
        h.http.reply(Endpoint::token, 200,
                     json({{"access_token", "\"at-0\""}, {"refresh_token", "\"rt-2\""}}));
        h.store.stage_script = {{StageResult::committed, true}, {StageResult::rolled_back}};
        ready(h);
        turns_until(h, [&] { return h.store.staged.size() >= 2; });
        QCOMPARE(h.store.staged.at(1).outcome.result, StageResult::rolled_back); // held
        settle(h);
        QVERIFY(same_grant(h.store.values.at(Slot::bot), with(bot_g1, 3, 3, 2, "", "")));
        std::size_t committed = h.store.staged.size();
        for (std::size_t k = 0; k < h.store.staged.size(); ++k)
            if (h.store.staged[k].outcome.result == StageResult::committed &&
                !h.store.staged[k].writes.empty() &&
                same_grant(h.store.staged[k].writes[0].second, with(bot_g1, 3, 3, 2, "", "")))
                committed = k;
        QVERIFY(committed < h.store.staged.size());
        int revokes = 0;
        for (const auto &s : h.http.seen)
            revokes += s.endpoint == Endpoint::revoke &&
                       param(s.form, "token") == std::optional<std::string>("at-0");
        QCOMPARE(revokes, 1);
        const auto revoke_event =
            std::size_t(std::ranges::find(h.events, std::string("http:revoke")) - h.events.begin());
        QVERIFY(nth_stage_event(h, committed) < revoke_event);
    }

    // #963 C2 (twitch-management-audit-v1.md §4 table; 963.4 point 1): each of the four
    // management mutations reaches the store through stage_management with exactly the table's
    // context, never through stage(); the one fact follows the committed unit.
    // AUD01 (X1, A1): first setup: UnitAuthority{S1, configure_application, none, fresh}, no
    // intent.
    void AUD01_setup_uses_stage_management() {
        Harness h;
        h.auth->start();
        probe(h);
        QVERIFY(std::holds_alternative<ApplicationGuidance>(change(h, "cid-A", "sec-1")));
        QCOMPARE(h.store.management_calls, 1);
        QCOMPARE(h.store.stage_calls, 0);
        QCOMPARE(h.store.staged.size(), 1u);
        QVERIFY(session_unit(h.store.staged[0], Operation::configure_application, std::nullopt,
                             true, std::nullopt));
        QCOMPARE(h.store.values.at(Slot::application), application_bytes("cid-A", "sec-1"));
        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].decision_ref, std::string("unit-1"));
    }
    // AUD02 (X2, A4): a credential change that rewrites both grants is one management unit.
    void AUD02_change_uses_stage_management() {
        Harness h;
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h);
        const auto stages = h.store.stage_calls;
        probe(h);
        QVERIFY(std::holds_alternative<ApplicationGuidance>(change(h, "cid-A", "sec-2")));
        QCOMPARE(h.store.management_calls, 1);
        QCOMPARE(h.store.stage_calls, stages);
        QVERIFY(session_unit(h.store.staged.back(), Operation::configure_application, std::nullopt,
                             true, std::nullopt));
        QCOMPARE(h.store.staged.back().writes.size(), 3u);
        QCOMPARE(h.audit.facts.size(), 1u);
    }
    // AUD03 (X5, X6, A7, A8): a callback stages link_grant with the recorded binding, the role,
    // no freshness and the recorded intent.
    void AUD03_link_uses_stage_management_data() {
        QTest::addColumn<int>("role");
        QTest::addColumn<int>("intent");
        QTest::newRow("link_broadcaster") << 1 << 0;
        QTest::newRow("link_bot") << 2 << 0;
        QTest::newRow("replace_broadcaster") << 1 << 1;
    }
    void AUD03_link_uses_stage_management() {
        QFETCH(int, role);
        QFETCH(int, intent);
        const auto r = static_cast<GrantRole>(role);
        const auto i = static_cast<AuthorizationIntent>(intent);
        Harness h;
        ready(h);
        settle(h);
        const auto stages = h.store.stage_calls;
        const auto state = begin(h, r, i);
        QVERIFY(!state.empty());
        QCOMPARE(h.store.management_calls, 0); // begin stages nothing
        if (r == GrantRole::bot)
            link_ok(h, "u-200", "[]", "botty");
        else
            link_ok(h, "u-100", "[\"chat:read\"]");
        QVERIFY(std::holds_alternative<GrantHealth>(cb(h, state)));
        QCOMPARE(h.store.management_calls, 1);
        QCOMPARE(h.store.stage_calls, stages);
        QVERIFY(session_unit(h.store.staged.back(), Operation::link_grant, r, false, i));
        QCOMPARE(h.audit.facts.size(), 1u);
        QCOMPARE(h.audit.facts[0].outcome,
                 intent == 1 ? AuditOutcome::grant_replaced : AuditOutcome::grant_linked);
    }
    // AUD04 (X8, A11): disconnect stages disconnect_grant with S1, the role, no freshness and no
    // intent, and that unit precedes the revoke request.
    void AUD04_disconnect_uses_stage_management() {
        Harness h;
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h);
        const auto stages = h.store.stage_calls;
        h.http.reply(Endpoint::revoke, 200, "");
        QVERIFY(std::holds_alternative<DisconnectReport>(
            h.auth->disconnect(binding(), GrantRole::bot)));
        QCOMPARE(h.store.management_calls, 1);
        QCOMPARE(h.store.stage_calls, stages);
        QVERIFY(session_unit(h.store.staged.back(), Operation::disconnect_grant, GrantRole::bot,
                             false, std::nullopt));
        const auto revoke_event =
            std::size_t(std::ranges::find(h.events, std::string("http:revoke")) - h.events.begin());
        QVERIFY(revoke_event < h.events.size());
        QVERIFY(nth_stage_event(h, h.store.staged.size() - 1) < revoke_event);
        QCOMPARE(h.audit.facts.size(), 1u);
    }
    // AUD05 (X3, X4, X10; A2, A5, A13), control: a resubmitted pair and pre-check refusals stage
    // no unit of either kind.
    void AUD05_zero_paths_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("identical_pair") << 0;
        QTest::newRow("setup_precheck_denied") << 1;
        QTest::newRow("disconnect_precheck_denied") << 2;
    }
    void AUD05_zero_paths() {
        QFETCH(int, variant);
        Harness h;
        h.start_healthy(Slot::bot, bot_u200);
        ready(h);
        settle(h);
        const auto stages = h.store.stage_calls;
        if (variant > 0)
            h.authority.sessions["S1"].rights.clear();
        if (variant < 2) {
            probe(h);
            (void)change(h, "cid-A", "sec-1");
        } else {
            QVERIFY(refused_with(h.auth->disconnect(binding(), GrantRole::bot), Refusal::denied));
            QCOMPARE(h.http.count(Endpoint::revoke), 0);
        }
        QCOMPARE(h.store.management_calls, 0);
        QCOMPARE(h.store.stage_calls, stages);
        QVERIFY(h.audit.facts.empty());
    }
    // AUD06 (X7, A9): a link denied in the unit after the exchange: one management unit, denied,
    // no fact.
    void AUD06_in_unit_denial() {
        Harness h;
        ready(h);
        settle(h);
        const auto stages = h.store.stage_calls;
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        h.store.on_unit_entry = [&h] { h.authority.sessions["S1"].rights.clear(); };
        QVERIFY(refused_with(cb(h, state), Refusal::denied));
        QCOMPARE(h.store.management_calls, 1);
        QCOMPARE(h.store.stage_calls, stages);
        QCOMPARE(h.store.staged.back().outcome.result, StageResult::denied);
        QVERIFY(h.audit.facts.empty());
    }
    // AUD07 (X18, A17), control: service units (start-up, refresh) stay on stage().
    void AUD07_service_units_stay_on_stage() {
        Harness h;
        near_margin(h);
        refresh_ok(h, "at-1", "rt-1");
        turns_until(h, [&] { return refresh_sends(h, "rt-0") >= 1; });
        settle(h);
        QVERIFY(h.store.stage_calls >= 1);
        QCOMPARE(h.store.management_calls, 0);
        QVERIFY(h.audit.facts.empty());
    }
    // AUD08 (X13, M6; 963.4 accepted choice "default GrantStore → not_started"): over a store that
    // keeps GrantStore's default stage_management, setup is store_failed with no write and no
    // fact, and a later refresh unit still commits.
    void AUD08_default_store_fails_closed() {
        Harness h;
        h.store.default_management = true;
        near_margin(h);
        const auto stored = h.store.values.at(Slot::application);
        probe(h);
        QVERIFY(refused_with(change(h, "cid-A", "sec-2"), Refusal::store_failed));
        QCOMPARE(h.store.management_calls, 1);
        QCOMPARE(h.store.values.at(Slot::application), stored);
        QVERIFY(h.audit.facts.empty());
        refresh_ok(h, "at-1", "rt-1");
        turns_until(h, [&] { return refresh_sends(h, "rt-0") >= 1; });
        settle(h);
        const auto bot = parse_grant(h.store.values.at(Slot::bot));
        QVERIFY(bot && bot->access == "at-1" && bot->refresh == "rt-1");
    }
    // AUD09 (B1-B9; drivability "FS (refused before unit)"), control: management refused before
    // any unit stages neither kind of unit and records no fact. The refusal kinds themselves are
    // pinned by the existing setup, callback, management and health rows.
    void AUD09_refused_before_unit_data() {
        QTest::addColumn<int>("variant");
        QTest::newRow("B1_empty_client_id") << 0;
        QTest::newRow("B1_client_id_257") << 1;
        QTest::newRow("B1_callback_missing") << 2;
        QTest::newRow("B2_begin_application_missing") << 3;
        QTest::newRow("B3_store_unavailable") << 4;
        QTest::newRow("B4_probe_token_400") << 5;
        QTest::newRow("B5_probe_other_client") << 6;
        QTest::newRow("B6_callback_over_bound") << 7;
        QTest::newRow("B7_unknown_state") << 8;
        QTest::newRow("B8_bot_is_broadcaster") << 9;
        QTest::newRow("B9_generation_at_maximum") << 10;
    }
    void AUD09_refused_before_unit() {
        QFETCH(int, variant);
        Harness h;
        if (variant == 4)
            h.store.load_hook = [] { return std::optional(LoadFailure::writer_unavailable); };
        if (variant == 9)
            h.start_healthy(Slot::broadcaster, broadcaster_u100);
        if (variant == 10) {
            auto g = broadcaster_u100;
            g.generation = std::numeric_limits<std::uint64_t>::max();
            h.start_healthy(Slot::broadcaster, g);
        }
        if (variant >= 7)
            ready(h);
        else
            h.auth->start();
        settle(h);
        const auto stages = h.store.stage_calls;
        bool refused = false;
        switch (variant) {
        case 0:
            probe(h);
            refused = std::holds_alternative<Refusal>(change(h, "", "sec-1"));
            break;
        case 1:
            probe(h);
            refused = std::holds_alternative<Refusal>(change(h, std::string(257, 'a'), "sec-1"));
            break;
        case 2:
            probe(h);
            refused = std::holds_alternative<Refusal>(
                h.auth->submit_application(binding(), "cid-A", bytes_of("sec-1"), context(false)));
            break;
        case 3:
            refused = std::holds_alternative<Refusal>(h.auth->begin_authorization(
                binding(), GrantRole::broadcaster, AuthorizationIntent::link, context()));
            break;
        case 4:
        case 6:
            probe(h, variant == 6 ? "\"cid-Z\"" : "\"cid-A\"");
            refused = std::holds_alternative<Refusal>(change(h, "cid-A", "sec-1"));
            break;
        case 5:
            h.http.reply(Endpoint::token, 400, "{}");
            refused = std::holds_alternative<Refusal>(change(h, "cid-A", "sec-1"));
            break;
        case 7: {
            const auto state = begin(h, GrantRole::broadcaster);
            refused =
                std::holds_alternative<Refusal>(cb(h, state, "code=" + std::string(8200, 'c')));
            break;
        }
        case 8:
            (void)begin(h, GrantRole::broadcaster);
            refused = std::holds_alternative<Refusal>(cb(h, "synthetic-unknown-state"));
            break;
        case 9: {
            const auto state = begin(h, GrantRole::bot);
            link_ok(h, "u-100", "[]");
            refused = std::holds_alternative<Refusal>(cb(h, state));
            break;
        }
        default: {
            const auto state =
                begin(h, GrantRole::broadcaster, AuthorizationIntent::replace_account);
            link_ok(h, "u-100", "[\"chat:read\"]");
            refused = std::holds_alternative<Refusal>(cb(h, state));
            break;
        }
        }
        QVERIFY(refused);
        QCOMPARE(h.store.management_calls, 0);
        QCOMPARE(h.store.stage_calls, stages);
        QVERIFY(h.audit.facts.empty());
    }
};

QTEST_GUILESS_MAIN(TwitchManagement)
#include "management_tests.moc"
