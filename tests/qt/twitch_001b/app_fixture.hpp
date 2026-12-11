// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001b (#965) tests: the app-token harness, an independent kind `02` builder and the
// records vectors V2 and V14 (docs/contracts/twitch-authorization-records-v1.md "Vectors"),
// over the TWITCH-001 fakes. Contract: twitch-authorization-app-token-sign-in-v1.md at e8c0f24d
// ("App"). Synthetic values only.
#include "../twitch_001/flows.hpp"

namespace twitch_test {
// SHA-256 of V1 (`cid-A`, `sec-1`) and of V1′ (`cid-A`, `sec-2`), as the records vectors state.
inline const char *const d1_hex =
    "ad1d80ed593179f97f7b42cf67ee501b99fb363294995b8a09b75af0b4c43239";
inline const char *const d1p_hex =
    "b850168a36fef40567e7fd0b19c45ac43962fee1dff82e8448770970703d1fb2";
inline const char *const v2_hex =
    "54574101 02 0000000000000001 "
    "ad1d80ed593179f97f7b42cf67ee501b99fb363294995b8a09b75af0b4c43239 "
    "0005 6170702d31 000001a200380100";
inline const char *const v14_hex =
    "54574101 02 0000000000000002 "
    "b850168a36fef40567e7fd0b19c45ac43962fee1dff82e8448770970703d1fb2 "
    "0005 6170702d32 000001a200380100";
inline constexpr std::uint64_t t0 = 1795000000000; // FakeClock's initial UTC
inline constexpr std::uint64_t v2_expiry = 1795300000000;
inline const Bytes v1 = application_bytes("cid-A", "sec-1");
using Guards = std::vector<std::pair<Slot, std::optional<Bytes>>>;
using Gens = std::vector<std::uint64_t>;

// Kind `02` from the layout table: generation, 32-byte digest, access_token s16, expiry.
inline Bytes app_bytes(std::uint64_t generation, std::string_view digest_hex,
                       std::string_view token, std::uint64_t expires = v2_expiry) {
    Twa1 b;
    b.u8(0x02).u64(generation);
    const auto digest = from_hex(digest_hex);
    b.out.insert(b.out.end(), digest.begin(), digest.end());
    return b.s16(token).u64(expires).out;
}
// A D3 validate body of an app token (App §1: the stored client, null identity, a scopes
// array), with one field's raw JSON replaced, or left out when `raw` is empty (L6).
inline std::string body_with(std::string_view field, std::string_view raw) {
    const std::pair<std::string_view, std::string_view> base[] = {{"client_id", "\"cid-A\""},
                                                                  {"user_id", "null"},
                                                                  {"login", "null"},
                                                                  {"scopes", "[]"},
                                                                  {"expires_in", "5011271"}};
    std::string out = "{";
    for (const auto &[key, value] : base)
        if (const auto v = key == field ? raw : value; !v.empty())
            out += (out.size() > 1 ? ",\"" : "\"") + std::string(key) + "\":" + std::string(v);
    return out + "}";
}
inline std::string app_body(std::string_view expires_in = "5011271") {
    return body_with("expires_in", expires_in);
}

struct AppObserver final : AppTokenObserver {
    std::vector<std::uint64_t> ended_calls;
    void ended(std::uint64_t generation) override { ended_calls.push_back(generation); }
};

// The TWITCH-001 harness over the #965 constructor; `consumer` registers one app-token consumer.
struct AppHarness : Harness {
    AppObserver app;
    explicit AppHarness(bool consumer = true) {
        auth.reset();
        auth =
            std::make_unique<Authorization>(http, clock, states, store, authority, observer, audit,
                                            app, SignInAvailability::unavailable_until_live_check);
        if (consumer)
            auth->register_app_token_consumer("c-app");
    }
    // A stored `02` and the validate reply for its token (keyed by the whole credential).
    void stored_app(std::uint64_t g, std::string_view token,
                    std::string_view expires_in = "5011271", std::string_view digest = d1_hex) {
        store.values[Slot::app_token] = app_bytes(g, digest, token);
        http.validate_by_token[std::string(token)] = HttpResponse{200, {}, app_body(expires_in)};
    }
    // Client credentials 200 with `token`, then `valid` for it (App §3 steps 1-2).
    void renewal_ok(const std::string &token, std::string_view expires_in = "5011271") {
        http.reply(Endpoint::token, 200, json({{"access_token", "\"" + token + "\""}}));
        http.validate_by_token[token] = HttpResponse{200, {}, app_body(expires_in)};
    }
    // The staged units that write the app-token slot, in order.
    std::vector<const FakeStore::Staged *> app_units() const {
        std::vector<const FakeStore::Staged *> out;
        for (const auto &unit : store.staged)
            for (const auto &[slot, bytes] : unit.writes)
                if (slot == Slot::app_token)
                    out.push_back(&unit);
        return out;
    }
    bool leases(std::uint64_t g, std::string_view token) {
        auto out = auth->acquire_app_token();
        const auto *lease = std::get_if<AppTokenLease>(&out);
        return lease && lease->generation == g && text_of(lease->access_token.bytes()) == token;
    }
};

// V1 + V2 (g 1, `app-1`), validated on the first turn with `expires_in`; with 400 the confirmed
// expiry is t0 + 400 s, and 200 s later the 300000 ms margin is due (App l.84).
inline void healthy_g1(AppHarness &h, std::string_view expires_in = "5011271") {
    h.stored_application();
    h.stored_app(1, "app-1", expires_in);
    h.auth->start();
    h.auth->maintain();
}
inline void margin_due(AppHarness &h) {
    *h.clock.utc += 200000;
    *h.clock.elapsed += 200000;
}
// The slot set of load `k`, sorted (the set, not the order, is the contract's).
inline std::vector<Slot> load_set(const Harness &h, std::size_t k) {
    auto out = h.store.load_slots.at(k);
    std::ranges::sort(out);
    return out;
}
inline const std::vector<Slot> start_slots{Slot::application, Slot::broadcaster, Slot::bot,
                                           Slot::app_token};
// Guards of a unit as {slot, bytes or missing}, sorted by slot.
inline Guards guards_of(const FakeStore::Staged &u) {
    auto out = u.guards;
    std::ranges::sort(out, {}, &Guards::value_type::first);
    return out;
}
// Validate requests whose credential is exactly `token` / client-credentials requests whose form
// carries both whole values.
inline int validations(const Harness &h, std::string_view token) {
    return validations_of(h, 0, token);
}
inline int client_credentials(const Harness &h, std::string_view id, std::string_view secret) {
    int n = 0;
    for (const auto &s : h.http.seen)
        n += s.endpoint == Endpoint::token && s.request.method == "POST" &&
             form_value_is(s.form, id) && form_value_is(s.form, secret);
    return n;
}
} // namespace twitch_test
