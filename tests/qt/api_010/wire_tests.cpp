// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560) N rows over loopback (wire_fixture.hpp). Characterisation rows (P01, P03, P07,
// W02, W03, W04, W07, C4, B2) pin what the shipped #264 access step or host already does and
// carry a positive control in the same run; the other rows are new behaviour. Expected bytes
// come from reference-http-v1 (RH), the 560.2/560.4/560.7 rulings and the SESSION-003 literals
// (session-transport-v1, bounded-http-foundation correction 23).
#include "wire_fixture.hpp"

using namespace api010;
using namespace api010::wire;

namespace {
QByteArray bytes_of(const std::string &s) { return QByteArray::fromStdString(s); }
// The status line only, for the characterisation rows whose body the contracts leave open.
QByteArray status_line(const std::string &s) { return bytes_of(s.substr(0, s.find("\r\n"))); }
const std::string bearer_z = s3::bearer(s3::token_z());
} // namespace

class WireTests final : public QObject {
    Q_OBJECT
  private slots:
    // P01 (RH l.331 H05; characterisation): an anonymous GET → 401 + challenge with no resolve.
    // Control: a Bearer GET on the same host reaches the resolver.
    void p01_anonymous_is_401() {
        WireHost live;
        QCOMPARE(bytes_of(live.send(s3::request("GET", timer, {}))), bytes_of(s3::unauthorized));
        QCOMPARE(live.resolves, 0u);
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
    }
    // P03 (RH l.337 H11; characterisation): the ingress policy is no longer current → 503, no
    // resolve. Control: before the change the same GET reaches the resolver.
    void p03_policy_not_current_is_503() {
        WireHost live;
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
        live.owner.producer->live = false;
        QCOMPARE(bytes_of(live.get()), bytes_of(s3::unavailable));
        QCOMPARE(live.resolves, 1u);
    }
    // P06 wire (RH l.221; 560.2 Q8; errata E3: no cap below 65): 64 reference GETs are in flight
    // while the Qt owner is not run; the 65th is answered 503 at once.
    void p06_65th_in_flight_is_503() {
        WireHost live;
        std::vector<std::unique_ptr<Socket>> held;
        for (int i = 0; i < 64; ++i) {
            held.push_back(std::make_unique<Socket>(live.http_port));
            held.back()->write(s3::request("GET", timer, bearer_z));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300)); // IO only, Qt not run
        Socket last(live.http_port);
        last.write(s3::request("GET", timer, bearer_z));
        QCOMPARE(bytes_of(last.read_unpumped(3000)), bytes_of(s3::unavailable));
    }
    // P07 (session_egress.hpp l.34–37; 560.2 Q4; characterisation): a browser cookie with the
    // marker and the exact Origin → 503 (#264 cut), no resolve. Control: a Bearer GET resolves.
    void p07_browser_cookie_is_503() {
        WireHost live;
        const auto got =
            live.send(s3::request("GET", timer,
                                  s3::account_cookie(s3::token_z()) + std::string(s3::marker) +
                                      "Origin: " + std::string(s3::origin) + "\r\n"));
        QCOMPARE(bytes_of(got), bytes_of(s3::unavailable));
        QCOMPARE(live.resolves, 0u);
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
    }
    // W01 (RH l.94–105, BF l.1040–1054): the success head is exactly status, framing, close, the
    // three RH §1 headers and, when given, the echoed correlation; nothing else.
    void w01_success_head() {
        WireHost live;
        QCOMPARE(bytes_of(live.get()), bytes_of(ok(standard_body)));
        QCOMPARE(bytes_of(live.get("X-Subathon-Correlation-Id: 0a\r\n")),
                 bytes_of(ok(standard_body, "0a")));
    }
    // W02 (BF l.1087–1097; characterisation): the 401 head with the marker and no credential.
    // Control: a Bearer GET resolves.
    void w02_401_head() {
        WireHost live;
        QCOMPARE(bytes_of(live.send(s3::request("GET", timer, s3::marker))),
                 bytes_of(s3::unauthorized));
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
    }
    // W03 (RH l.334 H08; characterisation): a cookie without the marker, and a Bearer with an
    // Origin → 403 before any session lookup. Control: a Bearer GET resolves.
    void w03_cookie_without_marker_or_bearer_with_origin_is_403() {
        WireHost live;
        QCOMPARE(bytes_of(live.send(s3::request("GET", timer, s3::account_cookie(s3::token_z())))),
                 bytes_of(s3::forbidden));
        QCOMPARE(bytes_of(live.send(s3::request(
                     "GET", timer, bearer_z + "Origin: " + std::string(s3::origin) + "\r\n"))),
                 bytes_of(s3::forbidden));
        QCOMPARE(live.resolves, 0u);
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
    }
    // W04 (RH l.335 H09; characterisation): two Authorization fields, and Authorization with the
    // account cookie → 401 before Origin, token or lookup. Control: a Bearer GET resolves.
    void w04_duplicate_or_mixed_credentials_are_401() {
        WireHost live;
        QCOMPARE(bytes_of(live.send(s3::request("GET", timer, bearer_z + bearer_z))),
                 bytes_of(s3::unauthorized));
        QCOMPARE(bytes_of(live.send(s3::request("GET", timer,
                                                bearer_z + s3::account_cookie(s3::token_z()) +
                                                    std::string(s3::marker)))),
                 bytes_of(s3::unauthorized));
        QCOMPARE(live.resolves, 0u);
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
    }
    // W07 (RH l.352 H26; 560.4; characterisation): a GET with a body → 400, no resolve. Control:
    // a Bearer GET resolves.
    void w07_get_with_body_is_400() {
        WireHost live;
        auto text = s3::request("GET", timer, bearer_z + "Content-Length: 2\r\n");
        text += "{}";
        QCOMPARE(status_line(live.send(text)), QByteArray("HTTP/1.1 400 Bad Request"));
        QCOMPARE(live.resolves, 0u);
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
    }
    // W09 (RH l.327 H01): the public negotiate POST answers N01's reply through the public head.
    void w09_negotiate_over_the_wire() {
        WireHost live;
        const std::string body =
            R"({"supported_versions":["future.v9","reference.v1"],"required_capabilities":[]})";
        auto text = s3::request("POST", negotiate,
                                "Content-Type: application/json\r\nContent-Length: " +
                                    std::to_string(body.size()) + "\r\n");
        text += body;
        QCOMPARE(bytes_of(live.send(text)),
                 bytes_of(ok(R"({"selected_version":"reference.v1",)"
                             R"("capabilities":["reference.timer-snapshot.v1"]})")));
    }
    // W10 (560.2 Q6): the composed GET with the timer capability off → 503 unavailable after
    // access, and no writer unit runs.
    void w10_capability_off_is_503() {
        WireHost live({false});
        const auto units = live.log->count(K::unit_entered);
        QCOMPARE(bytes_of(live.get()), bytes_of(s3::unavailable));
        QCOMPARE(live.resolves, 1u);
        QCOMPARE(live.log->count(K::unit_entered), units);
    }
    // C1 (560.4; RH l.352): conditional and range fields on the GET → 400 invalid_primitive.
    void c1_conditional_and_range_fields_are_400() {
        WireHost live;
        for (const auto *line :
             {"If-None-Match: \"a\"\r\n", "If-Modified-Since: Thu, 01 Jan 1970 00:00:01 GMT\r\n",
              "Range: bytes=0-1\r\n"})
            QCOMPARE(bytes_of(live.get(line)), bytes_of(invalid_primitive));
        QCOMPARE(live.resolves, 0u);
    }
    // C2 (560.4; RH l.352 H26): Content-Type on the GET → 400 invalid_primitive.
    void c2_content_type_on_get_is_400() {
        WireHost live;
        QCOMPARE(bytes_of(live.get("Content-Type: application/json\r\n")),
                 bytes_of(invalid_primitive));
        QCOMPARE(live.resolves, 0u);
    }
    // C3 (560.4; RH l.94–97 H25): a malformed or duplicate correlation with no credential → 400
    // invalid_primitive with null correlation, before authentication.
    void c3_bad_correlation_is_400() {
        WireHost live;
        for (const auto *lines :
             {"X-Subathon-Correlation-Id: 0A\r\n", "X-Subathon-Correlation-Id: 0\r\n",
              "X-Subathon-Correlation-Id: 0a\r\nX-Subathon-Correlation-Id: 0a\r\n"})
            QCOMPARE(bytes_of(live.send(s3::request("GET", timer, lines))),
                     bytes_of(invalid_primitive));
        QCOMPARE(live.resolves, 0u);
    }
    // C4 (560.4; characterisation): Content-Encoding on the GET → 400 before the handoff; any
    // other status is a STOP. Control: a Bearer GET resolves.
    void c4_content_encoding_is_400() {
        WireHost live;
        QCOMPARE(status_line(live.get("Content-Encoding: gzip\r\n")),
                 QByteArray("HTTP/1.1 400 Bad Request"));
        QCOMPARE(live.resolves, 0u);
        (void)live.get();
        QCOMPARE(live.resolves, 1u);
    }
    // B2 (560.7; characterisation): a raw internal command with route byte 4 on the native
    // WebSocket path is closed without admission. Control in the same run: route byte 1
    // (installation) is admitted.
    void b2_route_byte_4_is_closed_without_admission() {
        WireHost live;
        const auto admitted = live.log->count(K::command_admitted);
        {
            Socket control(live.native_port);
            control.write(ws_upgrade());
            std::string head;
            require(QTest::qWaitFor(
                        [&] {
                            return (void)control.drain(head),
                                   head.find("\r\n\r\n") != std::string::npos;
                        },
                        wait_ms),
                    "FIXTURE: upgrade answered");
            require(head.rfind("HTTP/1.1 101 ", 0) == 0,
                    ("FIXTURE: actual upgrade, got " + head.substr(0, head.find("\r\n"))).c_str());
            control.write(ws_frame(1));
            QVERIFY(QTest::qWaitFor(
                [&] { return live.log->count(K::command_admitted) == admitted + 1; }, wait_ms));
        }
        Socket raw(live.native_port);
        raw.write(ws_upgrade());
        std::string head;
        require(
            QTest::qWaitFor(
                [&] { return (void)raw.drain(head), head.find("\r\n\r\n") != std::string::npos; },
                wait_ms),
            "FIXTURE: upgrade answered");
        require(head.rfind("HTTP/1.1 101 ", 0) == 0,
                ("FIXTURE: actual upgrade, got " + head.substr(0, head.find("\r\n"))).c_str());
        const auto before = live.log->count(K::command_admitted);
        raw.write(ws_frame(4));
        std::string rest;
        QVERIFY(QTest::qWaitFor([&] { return raw.drain(rest); }, wait_ms));
        QCOMPARE(live.log->count(K::command_admitted), before);
    }
};

QTEST_GUILESS_MAIN(WireTests)
#include "wire_tests.moc"
