// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001 tests: shared grant-flow helpers (begin, callback, link scripts, settle, cleanup
// order, refresh) used by the callback, management, refresh and health suites.
#include "fixture.hpp"
#include <algorithm>

namespace twitch_test {
inline const GrantFields broadcaster_u100{1,        2,      0,      1, "cid-A", "u-100",
                                          "caster", "at-0", "rt-0", 0, {}};
inline const GrantFields bot_u200{2, 2, 0, 1, "cid-A", "u-200", "botty", "at-9", "rt-9", 0, {}};

// begin_authorization for `role`; returns the attempt's state ("" when no URL came back).
inline std::string begin(Harness &h, GrantRole role,
                         AuthorizationIntent intent = AuthorizationIntent::link) {
    auto out = h.auth->begin_authorization(binding(), role, intent, context());
    auto *url = std::get_if<std::string>(&out);
    if (!url || url->find('?') == std::string::npos)
        return {};
    return param(decode_params(std::string_view(*url).substr(url->find('?') + 1)), "state")
        .value_or("");
}
inline Outcome<GrantHealth> cb(Harness &h, const std::string &state,
                               const std::string &rest = "code=c-1") {
    return h.auth->complete_callback({rest + "&state=" + state});
}
// Exchange 200 with at-1/rt-1, then validate of at-1 as `user` with `scopes` (a JSON array).
inline void link_ok(Harness &h, const std::string &user, const std::string &scopes = "[]",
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
inline void settle(Harness &h) {
    for (int i = 0; i < 4; ++i)
        h.auth->maintain();
}
// §3 l.139 token cleanup: after the event that handed the service the token (`anchor`, the
// first one at or after event index `from`), a load that includes both grant slots comes
// strictly before a revoke of `token`, whose form carries D5's client_id and token.
inline bool revoked_after_clean_load(const Harness &h, std::size_t from, std::string_view anchor,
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
inline std::optional<std::optional<Bytes>> guard_of(const FakeStore::Staged &unit, Slot slot) {
    for (const auto &[s, bytes] : unit.guards)
        if (s == slot)
            return bytes;
    return std::nullopt;
}
// Stored application, start(), and the broadcaster's registered scope chat:read.
inline void ready(Harness &h) {
    h.stored_application();
    h.auth->start();
    h.auth->register_required_scopes(GrantRole::broadcaster, "c1", ScopeSet{{"chat:read"}});
}
// I333-REFRESH-TOKENS: a form carries `token` iff some decoded value equals it whole (D4 names
// no form fields; values are compared exactly, never as substrings).
inline bool form_value_is(const Params &form, std::string_view token) {
    for (const auto &[name, value] : form)
        if (value == token)
            return true;
    return false;
}
// Refresh helpers (moved from refresh_tests.cpp; PR3b adds the optional slot and role).
// The bot grant used by the refresh rows: `02`@1 with chat:read (D3 validate returns it as stored).
inline const GrantFields bot_g1{2,       2,      0,      1, "cid-A",      "u-200",
                                "botty", "at-0", "rt-0", 0, {"chat:read"}};
inline const ScopeSet chat{{"chat:read"}};
inline GrantFields with(GrantFields g, unsigned state, unsigned reason, std::uint64_t generation,
                        std::string access, std::string refresh) {
    g.state = state, g.reason = reason, g.generation = generation;
    g.access = std::move(access), g.refresh = std::move(refresh);
    if (state != 2 && state != 4)
        g.scopes.clear();
    return g;
}
// A healthy bot whose confirmed expiry is 400 s after start (§1 l.34-35); the clock then moves
// 200 s, inside the 300000 ms margin (§5 l.208) and well short of an hourly validation.
inline void near_margin(Harness &h, const GrantFields &g = bot_g1, Slot slot = Slot::bot) {
    h.start_healthy(slot, g, "400");
    ready(h);
    settle(h);
    *h.clock.utc += 200000;
    *h.clock.elapsed += 200000;
}
// Refresh 200 with a new pair, and a validation of the new access token as the stored grant.
inline void refresh_ok(Harness &h, const std::string &access, const std::string &refresh,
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
inline int refresh_sends(const Harness &h, std::string_view token) {
    int n = 0;
    for (const auto &s : h.http.seen)
        n += s.endpoint == Endpoint::token && form_value_is(s.form, token) &&
             form_value_is(s.form, "cid-A");
    return n;
}
// Runs maintain turns until `done` holds (at most 6 turns; the turn count is not asserted).
inline void turns_until(Harness &h, const std::function<bool()> &done) {
    for (int i = 0; i < 6 && !done(); ++i)
        h.auth->maintain();
}
inline bool ended(const Harness &h, std::uint64_t g, GrantRole role = GrantRole::bot) {
    return std::ranges::find(h.observer.ended_calls, std::pair{role, g}) !=
           h.observer.ended_calls.end();
}
// Validate requests after request index `from` whose credential is exactly `token`.
inline int validations_of(const Harness &h, std::size_t from, std::string_view token) {
    int n = 0;
    for (auto i = from; i < h.http.seen.size(); ++i)
        for (const auto &[name, value] : h.http.seen[i].request.headers)
            n += h.http.seen[i].endpoint == Endpoint::validate && credential_token(value) == token;
    return n;
}
// Index in http.seen of the first request to `e` (seen.size() when none).
inline std::size_t first_request(const Harness &h, Endpoint e) {
    for (std::size_t i = 0; i < h.http.seen.size(); ++i)
        if (h.http.seen[i].endpoint == e)
            return i;
    return h.http.seen.size();
}
inline std::size_t nth_stage_event(const Harness &h, std::size_t k) {
    for (std::size_t i = 0, seen = 0; i < h.events.size(); ++i)
        if (h.events[i] == "stage" && seen++ == k)
            return i;
    return h.events.size();
}
} // namespace twitch_test
