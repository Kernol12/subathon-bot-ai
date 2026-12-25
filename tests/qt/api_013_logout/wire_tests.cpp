// SPDX-License-Identifier: GPL-3.0-or-later
// #1463 wire rows: POST /api/v1/logout as a protected POST command route (rows LC01–LC06),
// the transport's POST representation checks (P03–P08), POST route indices and body delivery
// (P01), and two characterisation rows that keep today's GET-only behaviour (O11, P11). Every
// refusal row is one call with exactly one changed input and its positive control (fixture.hpp
// refusal). Expected values from LG, RH, H, BF and api_host.hpp (AH), never from the code.
#include "fixture.hpp"

using namespace api013logout;

namespace {
const std::string origin_line = "Origin: " + std::string(s3::origin) + "\r\n";
const std::string correlation_line = "X-Subathon-Correlation-Id: 0a1b\r\n";
const std::string unsupported =
    s3::failure("HTTP/1.1 415 Unsupported Media Type", "invalid_primitive");
const std::string not_acceptable = s3::failure("HTTP/1.1 406 Not Acceptable", "invalid_primitive");

// RH §4 l.217: method + target + 12 + H + body, H = 2 + sum(name + value + 4) over every field
// the application listener receives: Host, the given fields, Content-Length, Connection and
// the four edge-added fields of s3::request.
std::size_t semantic_size(std::string_view target,
                          const std::vector<std::pair<std::string, std::string>> &fields,
                          std::string_view body) {
    std::vector<std::pair<std::string, std::string>> all{{"Host", "timer.example"}};
    all.insert(all.end(), fields.begin(), fields.end());
    for (const auto &f : std::vector<std::pair<std::string, std::string>>{
             {"Content-Length", std::to_string(body.size())},
             {"Connection", "close"},
             {"Via", "1.1 Caddy"},
             {"X-Forwarded-For", "127.0.0.1"},
             {"X-Forwarded-Host", "timer.example"},
             {"X-Forwarded-Proto", "https"}})
        all.push_back(f);
    std::size_t h = 2;
    for (const auto &[name, value] : all)
        h += name.size() + value.size() + 4;
    return 4 + target.size() + 12 + h + body.size();
}
// The standard logout POST padded by one X-Pad field to a complete semantic size of `size`.
Post sized(std::size_t size) {
    const std::vector<std::pair<std::string, std::string>> base{
        {"Authorization", "Bearer " + s3::token_z()},
        {"Content-Type", "application/json"},
        {"X-Pad", ""}};
    const auto without = semantic_size(logout, base, "{}");
    require(size > without, "FIXTURE: pad length");
    const std::string pad(size - without, 'a');
    require(semantic_size(logout, {base[0], base[1], {"X-Pad", pad}}, "{}") == size,
            "FIXTURE: independent semantic size");
    return Post{}.with_extra("X-Pad: " + pad + "\r\n");
}
} // namespace

class WireTests final : public QObject {
    Q_OBJECT
  private slots:
    // LC01 (LG l.117–120, l.36–40): 200 `{}` with K1 and no correlation header; S is revoked
    // in SQL when the reply is read.
    void lc01_logout_revokes_the_requesting_session() {
        LogoutHost live;
        QCOMPARE(live.state('S'), 0);
        QCOMPARE(bytes_of(live.send(Post{}.text())), bytes_of(logout_ok));
        QCOMPARE(live.state('S'), 1);
    }
    // LC01c (LG l.38–40, RH l.97, H l.101): an admitted correlation is echoed on success.
    void lc01c_success_echoes_the_correlation() {
        LogoutHost live;
        QCOMPARE(bytes_of(live.send(Post{}.with_extra(correlation_line).text())),
                 bytes_of(ok("{}", "0a1b")));
        QCOMPARE(live.state('S'), 1);
    }
    // LC02a–d (LG l.147, l.74–76): missing, malformed, duplicate or mixed credential → 401.
    void lc02a_missing_credential_is_401() {
        LogoutHost live;
        refusal(live, Post{}.with_auth(""), s3::unauthorized);
    }
    void lc02b_malformed_bearer_is_401() {
        LogoutHost live;
        refusal(live, Post{}.with_auth(s3::bearer(std::string(63, '0'))), s3::unauthorized);
    }
    void lc02c_duplicate_authorization_is_401() {
        LogoutHost live;
        refusal(live, Post{}.with_auth(s3::bearer(s3::token_z()) + s3::bearer(s3::token_z())),
                s3::unauthorized);
    }
    void lc02d_mixed_bearer_and_cookie_is_401() {
        LogoutHost live;
        refusal(live,
                Post{}.with_auth(s3::bearer(s3::token_z()) + s3::account_cookie(s3::token_z())),
                s3::unauthorized);
    }
    // LC02e, LC02f (LG l.147): a revoked or expired session → 401; control on U.
    void lc02e_revoked_session_is_401() {
        LogoutHost live({.s = {"S", SessionRecordState::revoked},
                         .sql = {"UPDATE subathon_account_sessions SET state=1 "
                                 "WHERE session_ref=X'53'"}});
        refusal(live, Post{}, s3::unauthorized, token_u, 'U');
    }
    void lc02f_expired_session_is_401() {
        // The clock reads 2000.
        LogoutHost live({.s = {"S", SessionRecordState::active, 1500}, .sql = {}});
        refusal(live, Post{}, s3::unauthorized, token_u, 'U');
    }
    // LC02g (LG l.121–122, l.147): a retry after committed logout fails as non-current; S stays
    // revoked and U active.
    void lc02g_repeated_logout_is_401() {
        LogoutHost live;
        QCOMPARE(bytes_of(live.send(Post{}.text())), bytes_of(logout_ok));
        QCOMPARE(bytes_of(live.send(Post{}.text())), bytes_of(s3::unauthorized));
        QCOMPARE(live.state('S'), 1);
        QCOMPARE(live.state('U'), 0);
    }
    // LC03a, LC03b (LG l.148, l.74–77): Origin or the CSRF marker with Bearer → 403.
    void lc03a_origin_is_403() {
        LogoutHost live;
        refusal(live, Post{}.with_extra(origin_line), s3::forbidden);
    }
    void lc03b_marker_is_403() {
        LogoutHost live;
        refusal(live, Post{}.with_extra(std::string(s3::marker)), s3::forbidden);
    }
    // LC03c (LG l.38–40, l.148): an admitted correlation goes into the failure body.
    void lc03c_failure_echoes_the_correlation() {
        LogoutHost live;
        refusal(live, Post{}.with_extra(origin_line + correlation_line),
                failure("HTTP/1.1 403 Forbidden", "not_authorized", "0a1b"));
    }
    // LC04 (LG l.77, l.146): the guarded browser cookie form is unavailable and deletes nothing
    // (no Set-Cookie: the whole reply is compared).
    void lc04_browser_cookie_logout_is_503() {
        LogoutHost live;
        refusal(live,
                Post{}.with_auth(s3::account_cookie(s3::token_z()) + std::string(s3::marker) +
                                 origin_line),
                s3::unavailable);
    }
    // LC05a (LG l.120, l.149; AH l.280–281): a known failing write (busy BEGIN) → 503 and S
    // stays active; control after release.
    void lc05a_failing_write_is_503() {
        LogoutHost live;
        const auto o = live.others();
        {
            account_sessions_fixture::Observer lock(live.store.path);
            (void)lock.rows("BEGIN IMMEDIATE");
            QCOMPARE(bytes_of(live.send(Post{}.text())), bytes_of(s3::unavailable));
            (void)lock.rows("ROLLBACK");
        }
        QCOMPARE(live.state('S'), 0);
        QCOMPARE(bytes_of(live.others()), bytes_of(o));
        QCOMPARE(bytes_of(live.send(Post{}.text())), bytes_of(logout_ok));
        QCOMPARE(live.state('S'), 1);
    }
    // LC05b (LG l.120, l.145; AH l.279–280): a lost COMMIT acknowledgement is an unknown
    // outcome: no reply bytes after the command ended (bounded wait), and the connection closes
    // within half of the transport's 5 s request limit (http-api-v1 §5). The control on U runs
    // first: the writer fails closed after an unknown outcome (sqlite_writer_work_tests WT09).
    void lc05b_unknown_write_outcome_has_no_reply() {
        LogoutHost live;
        QCOMPARE(bytes_of(live.send(Post{}.with_auth(s3::bearer(token_u)).text())),
                 bytes_of(logout_ok));
        QCOMPARE(live.state('U'), 1);
        success(
            hooks::HostAccess::inject_next_control_ack_loss(
                *live.instance, subathon::server::testing::WorkControlFault::lose_next_commit_ack),
            "FIXTURE: ack loss armed");
        const auto before = live.ended();
        Socket socket(live.http_port);
        socket.write(Post{}.text());
        const bool ended = QTest::qWaitFor([&] { return live.ended() > before; }, wait_ms);
        QCOMPARE(bytes_of(socket.read_unpumped(500)), QByteArray());
        QVERIFY(ended);
        std::string late;
        const bool closed = QTest::qWaitFor([&] { return socket.drain(late); }, 2000);
        QCOMPARE(bytes_of(late), QByteArray());
        QVERIFY2(closed, "no byte, not closed at once");
    }
    // LC06 (LG l.118–119): only the requesting session changes; U and every other table are
    // unchanged, read from state, not from the reply.
    void lc06_other_sessions_and_subathon_unchanged() {
        LogoutHost live;
        const auto u = live.row('U'), o = live.others();
        QCOMPARE(bytes_of(live.send(Post{}.text())), bytes_of(logout_ok));
        QCOMPARE(live.state('S'), 1);
        QCOMPARE(bytes_of(live.row('U')), bytes_of(u));
        QCOMPARE(bytes_of(live.others()), bytes_of(o));
    }
    // O11 (LG l.136, l.185; characterisation): GET on the logout target is the BF fixed 400
    // and close (interim H §1 rule); control: the reference GET is 200.
    void o11_get_on_logout_is_fixed_400() {
        LogoutHost live;
        const auto e =
            s3::round_trip(live.http_port, s3::request("GET", logout, s3::bearer(s3::token_z())));
        QCOMPARE(bytes_of(e.bytes), bytes_of(std::string(s3::fixed_400)));
        QVERIFY(e.closed);
        QCOMPARE(live.state('S'), 0);
        QCOMPARE(bytes_of(live.timer_get()), bytes_of(ok(standard_body)));
    }
    // P01 (issue scope; TL Route order; RH l.82): POST routes follow the GET command routes in
    // Command::route order and the handler gets the exact body.
    void p01_post_routes_deliver_index_and_body() {
        LogoutHost live;
        const std::string a = R"({"a":1})", b = R"({"b":[2,"c"]})";
        QCOMPARE(bytes_of(live.send(Post{}.with_target(probe_a).with_body(a).text())),
                 bytes_of(s3::probe_ok));
        QCOMPARE(bytes_of(live.send(Post{}.with_target(probe_b).with_body(b).text())),
                 bytes_of(s3::probe_ok));
        QCOMPARE(live.parts->probed.size(), std::size_t(2));
        QCOMPARE(live.parts->probed[0].first, std::uint32_t(2));
        QCOMPARE(bytes_of(live.parts->probed[0].second), bytes_of(a));
        QCOMPARE(live.parts->probed[1].first, std::uint32_t(3));
        QCOMPARE(bytes_of(live.parts->probed[1].second), bytes_of(b));
    }
    // P03, P04 (RH l.82–85, LG l.137): missing or other Content-Type → 415.
    void p03_missing_content_type_is_415() {
        LogoutHost live;
        refusal(live, Post{}.with_type(""), unsupported);
    }
    void p04_other_content_type_is_415() {
        LogoutHost live;
        refusal(live, Post{}.with_type("Content-Type: text/plain\r\n"), unsupported);
    }
    // P05 (LG l.135, RH §4 phase 3): a conditional field → 400 invalid_primitive.
    void p05_conditional_is_400() {
        LogoutHost live;
        refusal(live, Post{}.with_extra("If-None-Match: x\r\n"), invalid_primitive);
    }
    // P06 (RH l.94–97): an invalid correlation → 400 with null correlation.
    void p06_invalid_correlation_is_400() {
        LogoutHost live;
        refusal(live, Post{}.with_extra("X-Subathon-Correlation-Id: 0A1B\r\n"), invalid_primitive);
    }
    // P07 (RH l.88–90, LG l.137): an unacceptable Accept → 406.
    void p07_unacceptable_accept_is_406() {
        LogoutHost live;
        refusal(live, Post{}.with_extra("Accept: text/html\r\n"), not_acceptable);
    }
    // P08 (RH l.217, l.256–257): complete semantic request 4097 with body `{}` → 431 before the
    // handler; control: the same request at 4096 → 200.
    void p08_semantic_request_bound_is_431() {
        LogoutHost live;
        const auto before = live.ended();
        QCOMPARE(bytes_of(live.send(sized(4097).text())), bytes_of(s3::header_limit));
        QCOMPARE(live.ended(), before);
        QCOMPARE(live.state('S'), 0);
        QCOMPARE(bytes_of(live.send(sized(4096).text())), bytes_of(logout_ok));
        QCOMPARE(live.state('S'), 1);
    }
    // P11 (RB2 l.189, BF §2 step 5; characterisation): POST to the GET command route is the BF
    // fixed 400 and close; control: the reference GET is 200.
    void p11_post_on_get_route_is_fixed_400() {
        LogoutHost live;
        const auto e = s3::round_trip(live.http_port, Post{}.with_target(timer).text());
        QCOMPARE(bytes_of(e.bytes), bytes_of(std::string(s3::fixed_400)));
        QVERIFY(e.closed);
        QCOMPARE(bytes_of(live.timer_get()), bytes_of(ok(standard_body)));
    }
};

QTEST_GUILESS_MAIN(WireTests)
#include "wire_tests.moc"
