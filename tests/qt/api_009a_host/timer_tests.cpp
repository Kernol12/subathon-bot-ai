// SPDX-License-Identifier: GPL-3.0-or-later
// #1468 (API-009a-3) wire rows D06e/f, D08, D09a/c, D10, D11 and D12 (PR case table; plan §4
// with errata E1 and 1468.2): the timer family over HTTP/1.1 on loopback to the composed
// program. Expected bytes come from BF §5, http-api-v1 (H) §3/§4/§4.1/§6, session-transport-v1
// (ST) §2 and TL (http-api-timer-lifecycle-v1). One process per row. D09's 413 row is a
// restricted test file of its own; D09's 405 half went to #1455 (1468.2 Q5).
#include "adjustment_http_cases.hpp"

using namespace api009a3host;
namespace {
std::string negotiate(std::string_view required) {
    const std::string body = R"({"supported_versions":["api.v1"],"required_capabilities":[)" +
                             std::string(required) + "]}";
    return post("/api/v1/negotiate", body, false);
}
// H §6 registry order with the timer family enabled (1468.2 Q3).
constexpr auto four =
    R"({"selected_version":"api.v1","capabilities":["api.milestone-progress.v1",)"
    R"("api.timer-lifecycle.v1","api.owner-setup.v1",)"
    R"("api.login.v1","api.setup-status.v1","api.setup-trial.v1",)"
    R"("api.provider-status.v1","api.overlay-links.v1","api.twitch-setup.v1","api.streamelements-setup.v1","api.contribution-review.v1","api.setup-time.v1","api.setup-rules.v1","api.milestone-details.v1","api.setup-milestones.v1","api.backup-status.v1","api.backup-settings.v1","api.backup-now.v1","api.timer-adjustment.v1","api.credited-support.v1","api.timer-debt.v1"]})"sv;
const std::string invalid_primitive = failure("HTTP/1.1 400 Bad Request", "invalid_primitive");
const std::string not_acceptable = failure("HTTP/1.1 406 Not Acceptable", "invalid_primitive");

// One refused credential form on all three routes: `expected` each time, no state effect.
void refused_on_family(TimerStack &r, std::string_view lines, const std::string &expected) {
    const auto before = r.snapshot();
    for (const auto &text : TimerStack::family(lines))
        QCOMPARE(bytes_of(r.exchange(text)), bytes_of(expected));
    QCOMPARE(r.through_writer("SELECT 1"), std::optional<qint64>(1));
    QVERIFY(r.snapshot() == before);
    QCOMPARE(r.count("subathon_app_head"), qint64(0));
}
} // namespace

class Api009a3TimerTests : public QObject {
    Q_OBJECT
  private slots:
    // D06e (TL G3; H §6): with edge facts the timer family is advertised, in registry order.
    void D06e_edge_advertises_timer_family() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QCOMPARE(bytes_of(r.exchange(negotiate(""))), bytes_of(ok_reply(four)));
        const std::vector<std::string> expected{
            "api.milestone-progress.v1",  "api.timer-lifecycle.v1",
            "api.owner-setup.v1",         "api.login.v1",
            "api.setup-status.v1",        "api.setup-trial.v1",
            "api.provider-status.v1",     "api.overlay-links.v1",
            "api.twitch-setup.v1",        "api.streamelements-setup.v1",
            "api.contribution-review.v1", "api.setup-time.v1",
            "api.setup-rules.v1",         "api.milestone-details.v1",
            "api.setup-milestones.v1",    "api.backup-status.v1",
            "api.backup-settings.v1",     "api.backup-now.v1",
            "api.timer-adjustment.v1",    "api.credited-support.v1",
            "api.timer-debt.v1"};
        QCOMPARE(r.serving->advertised(), expected);
    }
    // D06f (H §3): requiring the timer family with edge facts selects api.v1 (200, not 422).
    void D06f_required_timer_family_200() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QCOMPARE(bytes_of(r.exchange(negotiate(R"("api.timer-lifecycle.v1")"))),
                 bytes_of(ok_reply(four)));
    }
    // D08a (TL L01, §1): the owner's GET on a Ready store: 200 L01 with the H §4 headers.
    void D08a_get_ready_l01() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        QCOMPARE(bytes_of(r.exchange(TimerStack::get(r.auth()))), bytes_of(ok_reply(l01)));
    }
    // D08b (TL S01, L02; RH l.94-99): POST start at (0, 1000) with a correlation: 200 started
    // with the correlation echoed; then GET L02.
    void D08b_start_then_l02() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        r.now = {0, 1000};
        QCOMPARE(bytes_of(r.exchange(TimerStack::post_json(
                     start_path, start_body, r.auth() + "X-Subathon-Correlation-Id: 0a1b\r\n"))),
                 bytes_of(ok_reply(R"({"disposition":"started"})", "0a1b")));
        QCOMPARE(bytes_of(r.exchange(TimerStack::get(r.auth()))), bytes_of(ok_reply(l02)));
    }
    // D08c (TL P01, L04): after Start, POST manual-pause true at (2000, 3000): 200 applied;
    // then GET L04.
    void D08c_pause_then_l04() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        r.now = {0, 1000};
        QCOMPARE(bytes_of(r.exchange(TimerStack::post_json(start_path, start_body, r.auth()))),
                 bytes_of(ok_reply(R"({"disposition":"started"})")));
        r.now = {2000, 3000};
        QCOMPARE(bytes_of(r.exchange(TimerStack::post_json(pause_path, pause_body, r.auth()))),
                 bytes_of(ok_reply(R"({"disposition":"applied"})")));
        QCOMPARE(bytes_of(r.exchange(TimerStack::get(r.auth()))), bytes_of(ok_reply(l04)));
    }
    // D09a (TL S06, P06, §5): an `expected_revision` member is outside the closed body: 400
    // invalid_primitive on both POST routes; nothing written; GET still L01.
    void D09a_extra_member_400() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        const auto before = r.snapshot();
        QCOMPARE(bytes_of(r.exchange(TimerStack::post_json(
                     start_path, R"({"operation_id":"01","expected_revision":"1"})", r.auth()))),
                 bytes_of(invalid_primitive));
        QCOMPARE(bytes_of(r.exchange(TimerStack::post_json(
                     pause_path, R"({"operation_id":"02","paused":true,"expected_revision":"1"})",
                     r.auth()))),
                 bytes_of(invalid_primitive));
        QCOMPARE(r.through_writer("SELECT 1"), std::optional<qint64>(1));
        QVERIFY(r.snapshot() == before);
        QCOMPARE(bytes_of(r.exchange(TimerStack::get(r.auth()))), bytes_of(ok_reply(l01)));
    }
    // D09c (H §4; TL §5 phases 1-3): a POST whose Accept excludes JSON is 406; nothing written.
    void D09c_unacceptable_accept_406() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        QCOMPARE(bytes_of(r.exchange(TimerStack::post_json(start_path, start_body,
                                                           r.auth() + "Accept: text/html\r\n"))),
                 bytes_of(not_acceptable));
        QCOMPARE(r.count("subathon_app_head"), qint64(0));
        QCOMPARE(bytes_of(r.exchange(TimerStack::get(r.auth()))), bytes_of(ok_reply(l01)));
    }
    // D10a-e (H §4.1 l.139; TL §5, P09): missing, mixed, expired, revoked and queued-revoked
    // credentials: 401 with the Bearer challenge on all three routes; no state, no write.
    void D10a_missing_credential_401() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        refused_on_family(r, "", unauthorized);
    }
    void D10b_mixed_credentials_401() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        refused_on_family(r, r.auth() + account_cookie(r.token), unauthorized);
    }
    void D10c_expired_session_401() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1,expires_utc_ms=2");
        refused_on_family(r, r.auth(), unauthorized);
    }
    void D10d_revoked_session_401() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        r.exec("UPDATE subathon_account_sessions SET state=1"); // SessionRecordState::revoked
        refused_on_family(r, r.auth(), unauthorized);
    }
    // D10e: the revocation is a writer work queued before the requests (the command work
    // resolves the session again after it, ST l.447-452).
    void D10e_queued_revocation_401() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        QCOMPARE(r.program->enqueue(
                     [](SqliteWorkContext context) -> QVariant {
                         auto s = context.begin();
                         (void)s.execute({"UPDATE subathon_account_sessions SET state=1", {}});
                         s.commit();
                         return 1;
                     },
                     [](SqliteWorkResult) {}),
                 StorageError::none);
        refused_on_family(r, r.auth(), unauthorized);
    }
    // D11a (ST §2 l.347-348; H §4.1 l.140): a desktop bearer with Origin is 403 on all three.
    void D11a_bearer_with_origin_403() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        refused_on_family(r, r.auth() + origin_line, forbidden);
    }
    // D11b (ST §2 l.351-352): the account cookie without the browser marker is 403, before any
    // session lookup.
    void D11b_cookie_without_marker_403() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        refused_on_family(r, account_cookie(r.token) + origin_line, forbidden);
    }
    // D11c (H §4.1 l.143; #264/#1463 LC04): the marked browser cookie with the matching Origin
    // is the unavailable browser form: 503 with no Set-Cookie (the whole reply is compared).
    void D11c_marked_cookie_503() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        refused_on_family(r, account_cookie(r.token) + std::string(marker) + origin_line,
                          unavailable);
    }
    // D11d (TL §1 freshness false, 1297.1 D5): a bearer authenticated long ago and not expired
    // reads the state: 200 L01.
    void D11d_old_authentication_no_freshness() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        r.exec("UPDATE subathon_account_sessions SET lifetime_started_utc_ms=1,"
               "authenticated_utc_ms=1");
        QCOMPARE(bytes_of(r.exchange(TimerStack::get(r.auth()))), bytes_of(ok_reply(l01)));
    }
    // D12a (TL §1, §5; H §4.1 l.144): the owner's timer USE removed by the graph's owner (a
    // trusted work on the program's writer): 403 on all three routes, nothing written.
    void D12a_grant_removed_403() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        QCOMPARE(r.through_writer("SELECT 1"), std::optional<qint64>(1));
        auto cleared = std::make_shared<std::optional<bool>>();
        QCOMPARE(r.program->enqueue(
                     [](SqliteWorkContext context) -> QVariant {
                         auto s = context.begin();
                         const auto trust = combined_permission_graph_trust();
                         SqlitePermissionGraphUnit graph(s, "I", trust);
                         auto read = graph.load();
                         const auto *g = std::get_if<StoredPermissionGraph>(&read);
                         if (!g)
                             return {};
                         auto use = g->use;
                         for (auto &account : use.accounts)
                             account.individual_entries.clear();
                         for (auto &role : use.roles)
                             role.entries.clear();
                         if (graph.replace_use(g->revision, use) != PermissionGraphWrite::staged)
                             return {};
                         s.commit();
                         return 1;
                     },
                     [cleared](SqliteWorkResult w) {
                         *cleared = w.transaction == TransactionOutcome::committed && w.value;
                     }),
                 StorageError::none);
        QVERIFY(QTest::qWaitFor([cleared] { return cleared->has_value(); }, 10000));
        QVERIFY(**cleared);
        refused_on_family(r, r.auth(), forbidden);
    }
    // D12b (TL G1; combined_permissions.hpp: an unsynchronized graph is catalog_unavailable):
    // the owner's grant was refused (head not pristine, B02b's setup), so the catalog never
    // synchronized: 503 on all three routes.
    void D12b_catalog_unsynchronized_503() {
        TimerStack r;
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.enroll());
        r.exec("UPDATE subathon_permission_head SET revision=X'0000000000000002'");
        const auto e = r.login();
        QCOMPARE(status_line(e), std::string("HTTP/1.1 200 OK"));
        r.token = payload(e).substr(18, 64);
        refused_on_family(r, r.auth(), unavailable);
    }
    // D12c (TL l.34-35 "disabled after negotiation", P08; 1468.2 Q4): a pending pair at
    // startup: the program serves and advertises the family, and all three routes are 503.
    void D12c_pending_pair_routes_503() {
        assembly::AssemblyRig r;
        pending_store(r.db);
        r.launch_scripted(r.deployment(true));
        QCOMPARE(r.startup->status, Status::ready);
        QVERIFY(r.owner());
        const std::vector<std::string> expected{
            "api.milestone-progress.v1",  "api.timer-lifecycle.v1",
            "api.owner-setup.v1",         "api.login.v1",
            "api.setup-status.v1",        "api.setup-trial.v1",
            "api.provider-status.v1",     "api.overlay-links.v1",
            "api.twitch-setup.v1",        "api.streamelements-setup.v1",
            "api.contribution-review.v1", "api.setup-time.v1",
            "api.setup-rules.v1",         "api.milestone-details.v1",
            "api.setup-milestones.v1",    "api.backup-status.v1",
            "api.backup-settings.v1",     "api.backup-now.v1",
            "api.timer-adjustment.v1",    "api.credited-support.v1",
            "api.timer-debt.v1"};
        QCOMPARE(r.serving->advertised(), expected);
        const auto before = r.snapshot();
        for (const auto &text : TimerStack::family(r.auth()))
            QCOMPARE(bytes_of(r.exchange(text)), bytes_of(unavailable));
        // The correction family (http-api-timer-commands-v1), complete and malformed: the session
        // and the right come first, then the clock, and the shape of a command last (1588.14).
        using namespace assembly::correction;
        const auto adjust = [&](const std::string &lines, const std::string &expected) {
            for (const auto *ms : {"1", "+1"})
                QCOMPARE(bytes_of(r.exchange(
                             Client::sending(Ask{ms, std::string(66, '0')}.body(), lines))),
                         bytes_of(expected));
        };
        QCOMPARE(bytes_of(r.exchange(Client::asking(r.auth()))), bytes_of(unavailable));
        adjust(r.auth(), unavailable);
        QCOMPARE(bytes_of(r.exchange(Client::asking(""))), bytes_of(unauthorized));
        adjust("", unauthorized);
        QCOMPARE(r.through_writer("SELECT 1"), std::optional<qint64>(1));
        QVERIFY(r.snapshot() == before);
        Client{r}.grant({});
        const auto without = r.snapshot();
        adjust(r.auth(), forbidden);
        QVERIFY(r.snapshot() == without);
    }
};
QTEST_GUILESS_MAIN(Api009a3TimerTests)
#include "timer_tests.moc"
