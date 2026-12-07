// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001b (#965) T2: slice-1 identity (App l.13-16, l.90-107; 965.2 C4; A16 and A18's T2
// cells, T965Q2-1): PR #960 examples 2, 8, 9, 31 and 34 under the #965 constructor equal the
// slice-1 constructor's run with the app-token slot missing. Intentional red against stub.cpp
// until the implementation. Case table: the T2 README.
#include "app_fixture.hpp"

using namespace twitch_test;

namespace {
const GrantFields bot_rejected{2, 3, 1, 2, "cid-A", "u-200", "botty", "", "", 0, {}};
const GrantFields bot_marker{2, 4, 0, 1, "cid-A", "u-200", "botty", "at-9", "rt-9", 0, {}};
const GrantFields absent_bot{2, 1, 0, 2, "", "", "", "", "", 0, {}};
const char *const cells[] = {"ex2_scopes_empty",
                             "ex2_scopes_duplicate",
                             "ex8",
                             "ex9_bot_is_broadcaster",
                             "ex9_bot_u200",
                             "ex31_both_healthy",
                             "ex31_bot_rejected",
                             "ex31_bot_marker",
                             "ex34_revoke_200",
                             "ex34_revoke_400",
                             "ex34_revoke_404",
                             "ex34_outcome_unknown",
                             "ex34_bot_03",
                             "ex34_restart_absent"};

std::string hex(const Bytes &b) {
    return QByteArray(reinterpret_cast<const char *>(b.data()), qsizetype(b.size()))
        .toHex()
        .toStdString();
}
std::string shown(const GrantHealth &g) {
    auto s = "health " + std::to_string(int(g.role)) + " " + std::to_string(int(g.state)) + " " +
             std::to_string(g.reason ? int(*g.reason) : 0) + " " + g.user_id.value_or("-") + " " +
             g.login.value_or("-") + " " + std::to_string(g.generation);
    for (const auto &v : g.granted.values)
        s += " +" + v;
    for (const auto &v : g.missing.values)
        s += " -" + v;
    return s;
}
std::string shown(const ApplicationGuidance &g) {
    return "guidance " + std::to_string(int(g.state)) + " " + g.client_id.value_or("-") + " " +
           g.callback_url.value_or("-") + " " + std::to_string(g.store_available);
}
std::string shown(const DisconnectReport &r) {
    return shown(r.health) + " revoke " + std::to_string(int(r.access_token)) + " " +
           std::to_string(int(r.refresh_token));
}
template <class T> std::string shown(const Outcome<T> &out) {
    if (const auto *refusal = std::get_if<Refusal>(&out))
        return "refusal " + std::to_string(int(*refusal));
    return shown(std::get<T>(out));
}
// One cell of PR #960 example 2, 8, 9, 31 or 34 (the slice-1 suites' fixtures), then settle().
void run_example(Harness &h, int cell, std::vector<std::string> &out) {
    const auto probe = [&h](std::string_view scopes) {
        h.http.reply(Endpoint::token, 200, json({{"access_token", "\"app-1\""}}));
        h.http.reply(Endpoint::validate, 200,
                     json({{"client_id", "\"cid-A\""},
                           {"login", "null"},
                           {"scopes", scopes},
                           {"user_id", "null"},
                           {"expires_in", "5011271"}}));
    };
    if (cell <= 1) { // ex. 2: first setup
        h.auth->start();
        probe(cell ? "[\"x\",\"x\"]" : "[]");
        out.push_back(
            shown(h.auth->submit_application(binding(), "cid-A", bytes_of("sec-1"), context())));
    } else if (cell == 2) { // ex. 8: link the broadcaster
        ready(h);
        const auto state = begin(h, GrantRole::broadcaster);
        link_ok(h, "u-100", "[\"chat:read\"]");
        out.push_back(shown(cb(h, state)));
    } else if (cell <= 4) { // ex. 9: the bot validates u-100 (cleanup revoke), or u-200
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        ready(h);
        settle(h);
        const auto state = begin(h, GrantRole::bot);
        link_ok(h, cell == 3 ? "u-100" : "u-200", "[]", cell == 3 ? "caster" : "botty");
        out.push_back(shown(cb(h, state)));
    } else if (cell <= 7) { // ex. 31: secret change; the bot healthy, `03`{rejected} or `04`
        h.start_healthy(Slot::broadcaster, broadcaster_u100);
        if (cell == 5)
            h.start_healthy(Slot::bot, bot_u200);
        else
            h.store.values[Slot::bot] = grant_bytes(cell == 6 ? bot_rejected : bot_marker);
        ready(h);
        if (cell != 7) // the marker's V11 rewrite stays queued (C333-V11Q)
            settle(h);
        probe("[]");
        out.push_back(
            shown(h.auth->submit_application(binding(), "cid-A", bytes_of("sec-2"), context())));
    } else if (cell <= 12) { // ex. 34: disconnect the bot
        if (cell == 12)
            h.store.values[Slot::bot] = grant_bytes(bot_rejected);
        else
            h.start_healthy(Slot::bot, bot_g1);
        ready(h);
        settle(h);
        if (cell == 11)
            h.http.fail(Endpoint::revoke, TransportFailure::outcome_unknown);
        else
            h.http.reply(Endpoint::revoke, cell == 8 ? 200 : cell == 9 ? 400 : 404, "");
        out.push_back(shown(h.auth->disconnect(binding(), GrantRole::bot)));
    } else { // ex. 34: the restart after a stop between the commit and the revoke
        h.stored_application();
        h.store.values[Slot::bot] = grant_bytes(absent_bot);
        h.auth->start();
    }
    settle(h);
}
// Everything ex. 2-34 can observe: requests, units (guards, writes, authority, result), grant
// events, audit, health, reports, guidance, loads and the ordered event log.
void trace(const Harness &h, std::vector<std::string> &out) {
    for (const auto &s : h.http.seen) {
        auto line = "http " + s.request.method + " " + s.request.url + " " + s.request.form_body;
        for (const auto &[name, value] : s.request.headers)
            line += " " + name + "=" + value;
        out.push_back(line);
    }
    for (const auto &u : h.store.staged) {
        auto line = "unit " + std::to_string(int(u.outcome.result));
        for (const auto &[slot, bytes] : u.guards)
            line += " guard " + std::to_string(int(slot)) + " " + (bytes ? hex(*bytes) : "-");
        for (const auto &[slot, bytes] : u.writes)
            line += " write " + std::to_string(int(slot)) + " " + hex(bytes);
        if (const auto &a = u.authority)
            line += " authority " + a->binding.session_ref + " " +
                    std::to_string(int(a->operation)) + " " +
                    std::to_string(a->role ? int(*a->role) : 0) + " " +
                    std::to_string(a->require_fresh);
        out.push_back(line);
    }
    for (const auto &[role, g] : h.observer.ended_calls)
        out.push_back("ended " + std::to_string(int(role)) + " " + std::to_string(g));
    for (const auto &f : h.audit.facts)
        out.push_back("audit " + std::to_string(int(f.operation)) + " " + f.principal_ref + " " +
                      f.decision_ref + " " + std::to_string(f.role ? int(*f.role) : 0) + " " +
                      std::to_string(int(f.outcome)));
    for (auto role : {GrantRole::broadcaster, GrantRole::bot}) {
        const auto r = h.auth->report(role);
        out.push_back(shown(h.auth->health(role)) + " report " +
                      std::to_string(int(r.installation)) + " " +
                      std::to_string(int(r.account_consent)));
    }
    out.push_back(shown(h.auth->guidance(context())));
    for (std::size_t k = 0; k < h.store.load_slots.size(); ++k) {
        std::string line = "load";
        for (auto slot : load_set(h, k))
            line += " " + std::to_string(int(slot));
        out.push_back(line);
    }
    std::string events = "events";
    for (const auto &e : h.events)
        events += " " + e;
    out.push_back(events);
}
} // namespace

class TwitchAppIdentity : public QObject {
    Q_OBJECT
  private slots:
    // A16 and A18 (App l.13-16, l.90-107; 965.2 C4; T965Q2-1): each cell of PR #960 ex. 2, 8,
    // 9, 31 and 34 with the app-token slot missing and no consumer (A18), unreadable without a
    // consumer, and unreadable with C (A16) gives exactly the trace of the slice-1 constructor's
    // run with the slot missing (header l.348-349; the ten twitch-001 suites pin that run to the
    // state contract); the start() load reads the app-token slot; with C the app token is
    // uncertain and sends nothing (the requests are identical).
    void A16_A18_slice1_identity_data() {
        QTest::addColumn<int>("cell");
        QTest::addColumn<int>("variant"); // 0 A18 missing; 1 A16 unreadable; 2 A16 unreadable, C
        for (int cell = 0; cell < int(std::size(cells)); ++cell)
            for (int variant = 0; variant < 3; ++variant)
                QTest::addRow("%s_%s", cells[cell],
                              variant == 0   ? "A18_missing"
                              : variant == 1 ? "A16_unreadable"
                                             : "A16_unreadable_C")
                    << cell << variant;
    }
    void A16_A18_slice1_identity() {
        QFETCH(int, cell);
        QFETCH(int, variant);
        std::vector<std::string> expected, actual;
        Harness base;
        run_example(base, cell, expected);
        trace(base, expected);
        AppHarness h(variant == 2);
        if (variant)
            h.store.unreadable.insert(Slot::app_token);
        run_example(h, cell, actual);
        QVERIFY(load_set(h, 0) == start_slots);
        if (variant == 2)
            QCOMPARE(h.auth->app_token_state(), AppTokenState::uncertain);
        trace(h, actual);
        QCOMPARE(actual.size(), expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i)
            QCOMPARE(QString::fromStdString(actual[i]), QString::fromStdString(expected[i]));
    }
};

QTEST_GUILESS_MAIN(TwitchAppIdentity)
#include "identity_tests.moc"
