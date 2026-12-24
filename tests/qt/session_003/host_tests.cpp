// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-003 (#264) host rows: desktop authorization headers and rejection at execution through
// the real shipping host (case rows D, E), and the bounded-http-foundation correction 23 public
// head (rows G). Row ids follow the #264 case table (plan of author 7fde0820, advisor 264.5).
// Rows D3-D8 and D16 are cut to the follow-up (264.5 Q2); D1, D2, D20 are changed by the #264
// narrowing (#1303 l.15, l.44): the browser cookie path answers 503 `unavailable`.
#include "fixture.hpp"

#include <fcntl.h>

namespace {
using namespace session003;
using Reply = subathon::server::api_negotiation::Reply;

QByteArray bytes_of(const std::string &s) { return QByteArray::fromStdString(s); }

// A public route whose handler returns `reply` (API-004 composed handler; G rows).
host::PublicRoute crafted(std::string target, Reply reply) {
    return {"GET", std::move(target),
            [reply = std::move(reply)](const subathon::server::api_negotiation::Request &) {
                return reply;
            }};
}
const std::vector<subathon::server::api_negotiation::Header> base{
    {"Cache-Control", "no-store"},
    {"Content-Type", "application/json"},
    {"X-Content-Type-Options", "nosniff"}};
std::vector<subathon::server::api_negotiation::Header>
with(std::vector<subathon::server::api_negotiation::Header> lines) {
    auto out = base;
    out.insert(out.end(), lines.begin(), lines.end());
    return out;
}
constexpr auto failure_body = R"({"code":"not_authorized","correlation_id":null})"sv;
// The BF §5 head of a 3-line (no_store, json, nosniff) reply with `extra` lines, close.
std::string head(std::string_view status_line, std::size_t length, std::string_view extra = {}) {
    return std::string(status_line) + "\r\nContent-Length: " + std::to_string(length) +
           "\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: application/json\r\n"
           "X-Content-Type-Options: nosniff\r\n" +
           std::string(extra) + "\r\n";
}
} // namespace

class Session003HostTests : public QObject {
    Q_OBJECT
  private slots:
    // D1 (changed): cookie Z, marker, no Origin: the prepared browser session answers 503
    // unavailable; no supplier call, no handler. Then a desktop Bearer on the same route is served.
    void D1_cookie_path_unavailable() {
        LiveHost live;
        const auto got =
            live.send(request("GET", probe, account_cookie(token_z()) + std::string(marker)));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unavailable));
        QCOMPARE(live.resolves, 0u);
        QCOMPARE(live.handled, 0u);
        QCOMPARE(bytes_of(live.send(request("GET", probe, bearer(token_z()))).bytes),
                 bytes_of(probe_ok));
    }
    // D2 (changed): D1 plus the exact Origin.
    void D2_cookie_origin_unavailable() {
        LiveHost live;
        const auto got = live.send(request("GET", probe,
                                           account_cookie(token_z()) + std::string(marker) +
                                               "Origin: " + std::string(origin) + "\r\n"));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unavailable));
        QCOMPARE(live.resolves, 0u);
        QCOMPARE(live.handled, 0u);
    }
    // D9: account cookie plus any Authorization: 401 + challenge (ST l.537, l.344-345).
    void D9_cookie_and_authorization() {
        LiveHost live;
        const auto got =
            live.send(request("GET", probe, account_cookie(token_z()) + bearer(token_z())));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 0u);
    }
    // D10: `authorization: bEaReR  Z`: desktop digest of Z resolved for installation i, handler
    // served (ST l.538, l.428-431).
    void D10_desktop_bearer_served() {
        LiveHost live;
        const auto got =
            live.send(request("GET", probe, "authorization: bEaReR  " + token_z() + "\r\n"));
        QCOMPARE(bytes_of(got.bytes), bytes_of(probe_ok));
        QCOMPARE(live.resolves, 1u);
        QCOMPARE(live.lookups.at(0).installation_ref, std::string("i"));
        QVERIFY(live.lookups.at(0).digest == digest_z);
        QCOMPARE(live.handled, 1u);
    }
    // D11: two identical Authorization fields: 401 (ST l.539).
    void D11_two_authorization_fields() {
        LiveHost live;
        const auto got = live.send(request("GET", probe, bearer(token_z()) + bearer(token_z())));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 0u);
    }
    // D11: comma-combined values: 401 (ST l.539).
    void D11_comma_combined() {
        LiveHost live;
        const auto got = live.send(request(
            "GET", probe, "Authorization: Bearer " + token_z() + ", Bearer " + token_z() + "\r\n"));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 0u);
    }
    // D12: HTAB between scheme and token: 401 (ST l.540).
    void D12_htab_separator() {
        LiveHost live;
        const auto got =
            live.send(request("GET", probe, "Authorization: Bearer\t" + token_z() + "\r\n"));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 0u);
    }
    // D12: 64 uppercase F: 401 (ST l.540).
    void D12_uppercase_token() {
        LiveHost live;
        const auto got = live.send(request("GET", probe, bearer(std::string(64, 'F'))));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 0u);
    }
    // D13: desktop Bearer plus matching Origin: 403 (ST l.541).
    void D13_bearer_with_origin() {
        LiveHost live;
        const auto got = live.send(
            request("GET", probe, bearer(token_z()) + "Origin: " + std::string(origin) + "\r\n"));
        QCOMPARE(bytes_of(got.bytes), bytes_of(forbidden));
        QCOMPARE(live.resolves, 0u);
    }
    // D14: no credentials, marker 1: 401 + challenge (ST l.542).
    void D14_no_credentials() {
        LiveHost live;
        const auto got = live.send(request("GET", probe, marker));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 0u);
    }
    // D15: an unrelated cookie grants no account access: 401 (ST l.346, l.542).
    void D15_unrelated_cookie() {
        LiveHost live;
        const auto got =
            live.send(request("GET", probe, "Cookie: viewer=1\r\n" + std::string(marker)));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 0u);
    }
    // D17: a field over the trusted field bound plus a malformed credential: 431 first (ST l.544,
    // §3 phase 2 before phase 6). The trusted field bound is 256 bytes in this composition.
    void D17_header_bound_first() {
        Setup setup;
        setup.facts.limits.field_bytes = 256;
        LiveHost live(setup);
        const auto got = live.send(request(
            "GET", probe, "X-Pad: " + std::string(300, 'a') + "\r\nAuthorization: Bearer xyz\r\n"));
        QCOMPARE(bytes_of(got.bytes), bytes_of(header_limit));
        QCOMPARE(live.resolves, 0u);
    }
    // D18: the ingress source cannot prove the admitted edge (no stock edge vector): 503
    // unavailable, no supplier call (ST l.545). Then the same request with the vector is served.
    void D18_unproven_edge() {
        LiveHost live;
        const auto got = live.send(request("GET", probe, bearer(token_z()), false));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unavailable));
        QCOMPARE(live.resolves, 0u);
        QCOMPARE(bytes_of(live.send(request("GET", probe, bearer(token_z()))).bytes),
                 bytes_of(probe_ok));
    }
    // D19: prepared digest Z, the session is revoked before execution: 401 + challenge at
    // execution, no protected effect (ST l.546, l.433-434).
    void D19_revoked_at_execution() {
        LiveHost live;
        live.sessions.state = subathon::server::SessionRecordState::revoked;
        const auto got = live.send(request("GET", probe, bearer(token_z())));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 1u);
        QCOMPARE(live.handled, 0u);
    }
    // D19b: the session expired by the current clock before execution: 401 + challenge, no effect
    // (#264 acceptance "reject expired ... at execution"; ST l.503).
    void D19b_expired_at_execution() {
        LiveHost live;
        live.clock.now = 2000000;
        const auto got = live.send(request("GET", probe, bearer(token_z())));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unauthorized));
        QCOMPARE(live.resolves, 1u);
        QCOMPARE(live.handled, 0u);
    }
    // D20 (changed): a cookie request naming the desktop client in User-Agent keeps the browser
    // rules (purpose from the route only, ST l.102-103, l.368): 503 unavailable.
    void D20_cookie_with_desktop_agent() {
        LiveHost live;
        const auto got = live.send(request("GET", probe,
                                           account_cookie(token_z()) + std::string(marker) +
                                               "User-Agent: subathon-desktop/1\r\n"));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unavailable));
        QCOMPARE(live.resolves, 0u);
        QCOMPARE(live.handled, 0u);
    }
    // E1: a real request on the composed protected route reaches the S4 entry: one typed handoff
    // executed on the Qt owner, the supplier called once with the original digest, and nothing
    // through the host's internal ingress (#264 comment 7245466744; AI l.335-336).
    void E1_reaches_s4_entry() {
        LiveHost live;
        QVERIFY(live.binding != nullptr);
        const auto got = live.send(request("GET", probe, bearer(token_z())));
        QCOMPARE(bytes_of(got.bytes), bytes_of(probe_ok));
        QCOMPARE(live.resolves, 1u);
        QVERIFY(live.lookups.at(0).digest == digest_z);
        QCOMPARE(live.handled, 1u);
        QVERIFY(live.no_internal_dispatch());
    }
    // E2: the pinned policy is no longer current at execution: 503 unavailable, supplier not
    // invoked (ST l.426-427). Control first: the current policy serves.
    void E2_policy_not_current() {
        LiveHost live;
        QCOMPARE(bytes_of(live.send(request("GET", probe, bearer(token_z()))).bytes),
                 bytes_of(probe_ok));
        QCOMPARE(live.resolves, 1u);
        live.owner.producer->live = false;
        const auto got = live.send(request("GET", probe, bearer(token_z())));
        QCOMPARE(bytes_of(got.bytes), bytes_of(unavailable));
        QCOMPARE(live.resolves, 1u);
        QCOMPARE(live.handled, 1u);
    }
    // E3 (characterisation): a cross-origin preflight on the protected route is refused with the
    // fixed 400 and no Access-Control-* header (AI l.341-343; BF l.778-780, l.1116-1118).
    // Control: the composed public route answers its fixed 503 on the same host.
    void E3_preflight_refused() {
        LiveHost live;
        QCOMPARE(bytes_of(live.send(request("GET", public_target, {})).bytes),
                 bytes_of(unavailable));
        const auto got =
            live.send(request("OPTIONS", probe,
                              "Origin: " + std::string(origin) +
                                  "\r\nAccess-Control-Request-Method: GET\r\n"
                                  "Access-Control-Request-Headers: x-subathon-csrf\r\n"));
        QCOMPARE(bytes_of(got.bytes), QByteArray(fixed_400.data(), qsizetype(fixed_400.size())));
        QVERIFY(got.bytes.find("ccess-Control") == std::string::npos);
        QCOMPARE(live.resolves, 0u);
    }
    // E4 (characterisation): OPTIONS on an unknown route: fixed 400, no CORS header.
    void E4_unknown_route_options() {
        LiveHost live;
        QCOMPARE(bytes_of(live.send(request("GET", public_target, {})).bytes),
                 bytes_of(unavailable));
        const auto got =
            live.send(request("OPTIONS", "/unknown", "Origin: " + std::string(origin) + "\r\n"));
        QCOMPARE(bytes_of(got.bytes), QByteArray(fixed_400.data(), qsizetype(fixed_400.size())));
        QVERIFY(got.bytes.find("ccess-Control") == std::string::npos);
    }
    // E5 (characterisation): Z sent in Cookie, Authorization and a query never reaches process
    // output (ST l.120-121, l.300-303). Control: a marker the test writes is captured.
    void E5_token_absent_from_process_output() {
        LiveHost live;
        const auto path = QDir(live.scratch.path()).filePath("captured.log").toStdString();
        const int file = ::open(path.c_str(), O_CREAT | O_RDWR | O_TRUNC | O_CLOEXEC, 0600);
        QVERIFY(file >= 0);
        std::fflush(stdout);
        std::fflush(stderr);
        const int saved_out = ::dup(1), saved_err = ::dup(2);
        QVERIFY(saved_out >= 0 && saved_err >= 0);
        ::dup2(file, 1);
        ::dup2(file, 2);
        std::fputs("session-003-capture-control\n", stderr);
        std::fflush(stderr);
        (void)live.send(request("GET", probe, bearer(token_z())));
        (void)live.send(request("GET", probe, account_cookie(token_z()) + std::string(marker)));
        (void)live.send(request("GET", std::string(probe) + "?session=" + token_z(), {}));
        std::fflush(stdout);
        std::fflush(stderr);
        ::dup2(saved_out, 1);
        ::dup2(saved_err, 2);
        ::close(saved_out);
        ::close(saved_err);
        ::close(file);
        QFile captured(QString::fromStdString(path));
        QVERIFY(captured.open(QIODevice::ReadOnly));
        const auto text = captured.readAll();
        QVERIFY(text.contains("session-003-capture-control"));
        QVERIFY(!text.contains(QByteArray::fromStdString(token_z())));
    }
    // E6 (characterisation): `?session=Z` on the protected route: fixed 400, Z not echoed
    // (ST l.472; BF l.778-780). Control: the public route's fixed 503.
    void E6_query_token_refused() {
        LiveHost live;
        QCOMPARE(bytes_of(live.send(request("GET", public_target, {})).bytes),
                 bytes_of(unavailable));
        const auto got =
            live.send(request("GET", std::string(probe) + "?session=" + token_z(), {}));
        QCOMPARE(bytes_of(got.bytes), QByteArray(fixed_400.data(), qsizetype(fixed_400.size())));
        QVERIFY(got.bytes.find(token_z()) == std::string::npos);
        QCOMPARE(live.resolves, 0u);
    }
    // E7 (#1670): four internal routes, 123 public ones and the protected probe as the last of
    // 128. The host starts only if the foundation's route table and the access policy both
    // take 128 (BF §3, correction 24), and the last route is served.
    void E7_last_of_128_routes_served() {
        Setup setup;
        setup.public_routes.clear();
        for (int i = 4; i < 127; ++i)
            setup.public_routes.push_back({"GET", "/r" + std::to_string(i)});
        QCOMPARE(4 + setup.public_routes.size() + 1, std::size_t(128));
        std::optional<LiveHost> live;
        QVERIFY_THROWS_NO_EXCEPTION(live.emplace(std::move(setup)));
        const auto got = live->send(request("GET", probe, bearer(token_z())));
        QCOMPARE(bytes_of(got.bytes), bytes_of(probe_ok));
        QCOMPARE(live->resolves, 1u);
        QCOMPARE(live->handled, 1u);
        QVERIFY(live->no_internal_dispatch());
    }
    // G1: a 401 with the challenge renders the correction 23 head (BF §5 lines 1-3, 6).
    void G1_challenge_head() {
        Setup setup;
        setup.public_routes = {
            crafted("/public/g", {401, with({{"WWW-Authenticate", "Bearer realm=\"subathon\""}}),
                                  std::string(failure_body)})};
        LiveHost live(setup);
        const auto got = live.send(request("GET", "/public/g", {}));
        QCOMPARE(bytes_of(got.bytes),
                 bytes_of(head("HTTP/1.1 401 Unauthorized", failure_body.size(),
                               "WWW-Authenticate: Bearer realm=\"subathon\"\r\n") +
                          std::string(failure_body)));
    }
    // G2: a 403 with reauthenticate renders the correction 23 head (BF §5 lines 1-3, 7).
    void G2_reauthenticate_head() {
        Setup setup;
        setup.public_routes = {
            crafted("/public/g",
                    {403, with({{"X-Subathon-Reauthenticate", "1"}}), std::string(failure_body)})};
        LiveHost live(setup);
        const auto got = live.send(request("GET", "/public/g", {}));
        QCOMPARE(bytes_of(got.bytes), bytes_of(head("HTTP/1.1 403 Forbidden", failure_body.size(),
                                                    "X-Subathon-Reauthenticate: 1\r\n") +
                                               std::string(failure_body)));
    }
    // G3 (guard): a 401 without the challenge is refused before reservation: the host closes
    // with no byte (BF §5 invalid_size, correction 23). Control: a valid 503 on another route.
    void G3_401_without_challenge() {
        Setup setup;
        setup.public_routes = {
            crafted("/public/g", {401, base, std::string(failure_body)}),
            crafted("/public/c", {503, base, R"({"code":"unavailable","correlation_id":null})"})};
        LiveHost live(setup);
        QCOMPARE(bytes_of(live.send(request("GET", "/public/c", {})).bytes), bytes_of(unavailable));
        const auto got = live.send(request("GET", "/public/g", {}));
        QCOMPARE(bytes_of(got.bytes), QByteArray());
        QVERIFY(got.closed);
    }
    // G4 (guard): the challenge on a 503 is refused: closed, no byte. Control as G3.
    void G4_challenge_on_503() {
        Setup setup;
        setup.public_routes = {
            crafted("/public/g", {503, with({{"WWW-Authenticate", "Bearer realm=\"subathon\""}}),
                                  R"({"code":"unavailable","correlation_id":null})"}),
            crafted("/public/c", {503, base, R"({"code":"unavailable","correlation_id":null})"})};
        LiveHost live(setup);
        QCOMPARE(bytes_of(live.send(request("GET", "/public/c", {})).bytes), bytes_of(unavailable));
        const auto got = live.send(request("GET", "/public/g", {}));
        QCOMPARE(bytes_of(got.bytes), QByteArray());
        QVERIFY(got.closed);
    }
    // G5 (guard): reauthenticate on a 401 (even with the challenge) is refused: closed, no byte.
    void G5_reauthenticate_on_401() {
        Setup setup;
        setup.public_routes = {
            crafted("/public/g", {401,
                                  with({{"WWW-Authenticate", "Bearer realm=\"subathon\""},
                                        {"X-Subathon-Reauthenticate", "1"}}),
                                  std::string(failure_body)}),
            crafted("/public/c", {503, base, R"({"code":"unavailable","correlation_id":null})"})};
        LiveHost live(setup);
        QCOMPARE(bytes_of(live.send(request("GET", "/public/c", {})).bytes), bytes_of(unavailable));
        const auto got = live.send(request("GET", "/public/g", {}));
        QCOMPARE(bytes_of(got.bytes), QByteArray());
        QVERIFY(got.closed);
    }
    // G6 (characterisation): an existing four-line 503 keeps its bytes (BF §5 lines 1-4).
    void G6_existing_reply_unchanged() {
        Setup setup;
        setup.public_routes = {crafted(
            "/public/g", {503, with({{"X-Subathon-Upgrade", "compatible-client-or-server"}}),
                          R"({"code":"unavailable","correlation_id":null})"})};
        LiveHost live(setup);
        const std::string body = R"({"code":"unavailable","correlation_id":null})";
        QCOMPARE(bytes_of(live.send(request("GET", "/public/g", {})).bytes),
                 bytes_of(head("HTTP/1.1 503 Service Unavailable", body.size(),
                               "X-Subathon-Upgrade: compatible-client-or-server\r\n") +
                          body));
    }
    // G7: a maximal 401 head (every line, html, a 512-character correlation, the challenge) is
    // accepted at head + bytes = W and refused at W + 1, with W = E + 128 (BF §5) and E = 1024.
    void G7_largest_401_head_at_w() {
        const std::string correlation = [] {
            std::string out;
            for (int i = 0; i < 256; ++i)
                out += "0a";
            return out;
        }();
        const auto maximal = [&](std::size_t length) {
            return "HTTP/1.1 401 Unauthorized\r\nContent-Length: " + std::to_string(length) +
                   "\r\nConnection: close\r\nCache-Control: no-store\r\n"
                   "Content-Type: text/html; charset=utf-8\r\nX-Content-Type-Options: nosniff\r\n"
                   "X-Subathon-Upgrade: compatible-client-or-server\r\n"
                   "X-Subathon-Correlation-Id: " +
                   correlation + "\r\nWWW-Authenticate: Bearer realm=\"subathon\"\r\n\r\n";
        };
        constexpr std::size_t w = 1024 + 128;
        const std::size_t fit = w - maximal(100).size(); // three-digit length, checked below
        QVERIFY(fit >= 100 && fit <= 999);
        QCOMPARE(maximal(fit).size() + fit, w);
        const std::vector<subathon::server::api_negotiation::Header> lines{
            {"Cache-Control", "no-store"},
            {"Content-Type", "text/html; charset=utf-8"},
            {"X-Content-Type-Options", "nosniff"},
            {"X-Subathon-Upgrade", "compatible-client-or-server"},
            {"X-Subathon-Correlation-Id", correlation},
            {"WWW-Authenticate", "Bearer realm=\"subathon\""}};
        Setup setup;
        setup.response_bytes = 1024;
        setup.public_routes = {crafted("/public/fit", {401, lines, std::string(fit, 'x')}),
                               crafted("/public/over", {401, lines, std::string(fit + 1, 'x')})};
        LiveHost live(setup);
        QCOMPARE(bytes_of(live.send(request("GET", "/public/fit", {})).bytes),
                 bytes_of(maximal(fit) + std::string(fit, 'x')));
        const auto over = live.send(request("GET", "/public/over", {}));
        QCOMPARE(bytes_of(over.bytes), QByteArray());
        QVERIFY(over.closed);
    }
};

QTEST_GUILESS_MAIN(Session003HostTests)
#include "host_tests.moc"
