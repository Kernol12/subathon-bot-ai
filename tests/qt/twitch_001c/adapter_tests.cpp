// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001c (#1118): one invocation per adapter row of EXAMPLES.md
// (`server_twitch_001c_adapter <row>`). Expected values come from the header contract
// (twitch_http_adapter.hpp) and the rows, derived by hand: whole HttpResponse values, whole
// TransportFailure values and the whole request bytes the loopback peer received. Synthetic
// values only, built at runtime (333.52); no request leaves 127.0.0.1.
#include "support.hpp"

#include <QCoreApplication>
#include <QSslSocket>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <subathon/server/twitch_eventsub_session.hpp>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace twitch_001c;
using namespace std::chrono_literals;
using Result = std::variant<tw::HttpResponse, tw::TransportFailure>;
using Headers = std::vector<std::pair<std::string, std::string>>;
constexpr auto not_sent = tw::TransportFailure::not_sent;
constexpr auto unknown = tw::TransportFailure::outcome_unknown;

// The synthetic access token <A> and client secret <S>.
std::array<char, 40> a_store, s_store;
std::string A() { return std::string(generated(a_store, 0x1118A)); }
std::string S() { return std::string(generated(s_store, 0x1118B)); }

tw::HttpRequest request(std::string method, std::string url, Headers headers = {},
                        std::string body = {}, std::chrono::milliseconds deadline = 5000ms) {
    tw::HttpRequest out;
    out.method = std::move(method);
    out.url = std::move(url);
    out.headers = std::move(headers);
    out.form_body = std::move(body);
    out.deadline = deadline;
    return out;
}

// The validate request of state contract §1 (GET, Authorization: OAuth <A>), and its exact
// wire form (header contract: request line, Host, caller headers, Accept-Encoding, Connection).
tw::HttpRequest validate(std::chrono::milliseconds deadline = 5000ms) {
    return request("GET", "https://id.twitch.tv/oauth2/validate",
                   {{"Authorization", "OAuth " + A()}}, {}, deadline);
}
QByteArray validate_wire() {
    return bytes("GET /oauth2/validate HTTP/1.1\r\nHost: id.twitch.tv\r\nAuthorization: OAuth " +
                 A() + "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
}

std::string printable(const QByteArray &raw) {
    std::string out;
    for (const char c : raw) {
        if (c == '\r')
            out += "\\r";
        else if (c == '\n')
            out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20)
            out += "\\x" + std::to_string(static_cast<unsigned char>(c));
        else
            out += c;
    }
    return out;
}

void expect(const Result &got, const Result &want, std::string_view what) {
    check(same(got, want),
          std::string(what) + ": got " + describe(got) + ", want " + describe(want));
}

// The peer accepted one connection, completed one handshake and received exactly `wire`.
void expect_one_request(Peer &peer, const QByteArray &wire, std::string_view what) {
    const auto seen = peer.observed();
    const bool ok = seen.accepted == 1 && seen.encrypted == 1 && seen.received.size() == 1 &&
                    seen.received.front() == wire;
    std::string got;
    for (const auto &r : seen.received)
        got += "[" + printable(r) + "]";
    check(ok, std::string(what) + ": peer saw " + std::to_string(seen.accepted) + " connections, " +
                  std::to_string(seen.encrypted) + " handshakes, received " + got + "; want [" +
                  printable(wire) + "]");
}

// The peer accepted no connection at all.
void expect_nothing(Peer &peer, std::string_view what) {
    const auto seen = peer.observed();
    check(seen.accepted == 0, std::string(what) + ": peer accepted " +
                                  std::to_string(seen.accepted) + " connections, want 0");
}

// The peer completed no handshake and received no application byte.
void expect_no_app_bytes(Peer &peer, std::string_view what) {
    const auto seen = peer.observed();
    check(seen.encrypted == 0 && seen.received.empty(), std::string(what) + ": peer completed " +
                                                            std::to_string(seen.encrypted) +
                                                            " handshakes, want 0");
}

// One exchange against a peer that answers `reply` (then `after`); the result must be `want`
// and the peer must have received exactly the validate request.
void validate_against(const QByteArray &reply, After after, const Result &want,
                      std::string_view what, std::size_t max_header = 16384,
                      std::size_t max_body = 65536, std::chrono::milliseconds deadline = 5000ms) {
    Peer peer(answering("id", reply, after));
    auto adapter = adapter_for(peer.port());
    auto req = validate(deadline);
    req.max_header_bytes = max_header;
    req.max_body_bytes = max_body;
    expect(adapter->exchange(req), want, what);
    expect_one_request(peer, validate_wire(), what);
}

std::chrono::milliseconds since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() -
                                                                 start);
}

// --- Kept behaviour -----------------------------------------------------------------------------

void b1() {
    const auto body = "grant_type=client_credentials&client_id=cid-A&client_secret=" + S();
    const auto reply = "{\"access_token\":\"" + A() + "\"}";
    const auto length = std::to_string(reply.size());
    Peer peer(answering(
        "id", bytes("HTTP/1.1 200 OK\r\nContent-Length: " + length + "\r\n\r\n" + reply)));
    auto adapter = adapter_for(peer.port());
    expect(
        adapter->exchange(request("POST", "https://id.twitch.tv/oauth2/token",
                                  {{"Content-Type", "application/x-www-form-urlencoded"}}, body)),
        tw::HttpResponse{200, {{"Content-Length", length}}, reply}, "B1 result");
    expect_one_request(peer,
                       bytes("POST /oauth2/token HTTP/1.1\r\nHost: id.twitch.tv\r\nContent-Type: "
                             "application/x-www-form-urlencoded\r\nContent-Length: " +
                             std::to_string(body.size()) +
                             "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n" + body),
                       "B1 wire");
}

void b2() {
    validate_against(bytes("HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\n\r\n"),
                     After::stay_open, tw::HttpResponse{401, {{"Content-Length", "0"}}, ""}, "B2");
}

void b3() {
    namespace es = subathon::server::twitch_eventsub_session;
    auto req = es::create_request(es::Type::cheer, "1001", "s-1");
    req.headers.emplace_back("Authorization", "Bearer " + A());
    req.headers.emplace_back("Client-Id", "cid-A");
    // #341 header: the body, by hand.
    const std::string body =
        R"({"type":"channel.cheer","version":"1","condition":{"broadcaster_user_id":"1001"},)"
        R"("transport":{"method":"websocket","session_id":"s-1"}})";
    const std::string reply =
        R"({"data":[{"id":"sub-1","status":"enabled","type":"channel.cheer","version":"1"}]})";
    const auto length = std::to_string(reply.size());
    Peer peer(answering("api", bytes("HTTP/1.1 202 Accepted\r\nContent-Type: application/json\r\n"
                                     "Content-Length: " +
                                     length + "\r\n\r\n" + reply)));
    auto adapter = adapter_for(peer.port(), "api.twitch.tv");
    expect(adapter->exchange(req),
           tw::HttpResponse{
               202, {{"Content-Type", "application/json"}, {"Content-Length", length}}, reply},
           "B3 result");
    expect_one_request(
        peer,
        bytes("POST /helix/eventsub/subscriptions HTTP/1.1\r\nHost: api.twitch.tv\r\n"
              "Content-Type: application/json\r\nAuthorization: Bearer " +
              A() + "\r\nClient-Id: cid-A\r\nContent-Length: " + std::to_string(body.size()) +
              "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n" + body),
        "B3 wire");
}

void b4() {
    validate_against(bytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                           "5\r\nhello\r\n6;ext=1\r\n world\r\n1\r\n!\r\n0\r\nX-T: 1\r\n\r\n"),
                     After::stay_open,
                     tw::HttpResponse{200, {{"Transfer-Encoding", "chunked"}}, "hello world!"},
                     "B4");
}

void b5() {
    validate_against(bytes("HTTP/1.1 103 Early Hints\r\nLink: </s.css>; rel=preload\r\n\r\n"
                           "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"),
                     After::stay_open, tw::HttpResponse{200, {{"Content-Length", "2"}}, "ok"},
                     "B5");
}

void b6() {
    // One connection and one request (validate_against): nothing is sent to /other.
    validate_against(
        bytes("HTTP/1.1 302 Found\r\nLocation: https://id.twitch.tv/other\r\nContent-Length: "
              "0\r\n\r\n"),
        After::stay_open,
        tw::HttpResponse{
            302, {{"Location", "https://id.twitch.tv/other"}, {"Content-Length", "0"}}, ""},
        "B6");
}

void b7() {
    const std::vector<std::pair<int, std::string>> statuses{{400, "400 Bad Request"},
                                                            {404, "404 Not Found"},
                                                            {503, "503 Service Unavailable"},
                                                            {599, "599 Custom"}};
    for (const auto &[status, line] : statuses) {
        const auto body = "e" + std::to_string(status);
        validate_against(bytes("HTTP/1.1 " + line + "\r\nContent-Length: 4\r\n\r\n" + body),
                         After::stay_open,
                         tw::HttpResponse{status, {{"Content-Length", "4"}}, body},
                         "B7 " + std::to_string(status));
    }
}

void b8() {
    validate_against(
        bytes(
            "HTTP/1.1 200 OK\r\nX-A: 1\r\nx-a: 2\r\nSet-Cookie: c=1\r\nContent-Length: 0\r\n\r\n"),
        After::stay_open,
        tw::HttpResponse{
            200, {{"X-A", "1"}, {"x-a", "2"}, {"Set-Cookie", "c=1"}, {"Content-Length", "0"}}, ""},
        "B8");
}

void b9() {
    validate_against(bytes("HTTP/1.1 204 No Content\r\n\r\n"), After::stay_open,
                     tw::HttpResponse{204, {}, ""}, "B9 204");
    validate_against(bytes("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n"), After::stay_open,
                     tw::HttpResponse{200, {{"Content-Length", "0"}}, ""}, "B9 200");
}

void b10() {
    Peer peer(answering("id", bytes("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok")));
    auto adapter = adapter_for(peer.port());
    const tw::HttpResponse ok{200, {{"Content-Length", "2"}}, "ok"};
    expect(adapter->exchange(validate()), ok, "B10 first");
    expect(adapter->exchange(validate()), ok, "B10 second");
    const auto seen = peer.observed();
    check(seen.accepted == 2 && seen.encrypted == 2 && seen.received.size() == 2 &&
              seen.received[0] == validate_wire() && seen.received[1] == validate_wire(),
          "B10: two connections, one validate request (with Connection: close) on each");
}

void b11() {
    PeerConfig config;
    config.identity = identity("id");
    config.hold_until = 2; // the first reply waits until the second request has arrived
    config.answer = [](const QByteArray &received) {
        const bool first = received.startsWith("GET /oauth2/validate?n=1 ");
        return Answer{first ? QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nr1")
                            : QByteArray("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nr2")};
    };
    Peer peer(config);
    auto adapter = adapter_for(peer.port());
    Result one, two;
    std::thread second([&] {
        two = adapter->exchange(request("GET", "https://id.twitch.tv/oauth2/validate?n=2"));
    });
    one = adapter->exchange(request("GET", "https://id.twitch.tv/oauth2/validate?n=1"));
    second.join();
    expect(one, tw::HttpResponse{200, {{"Content-Length", "2"}}, "r1"}, "B11 first thread");
    expect(two, tw::HttpResponse{200, {{"Content-Length", "2"}}, "r2"}, "B11 second thread");
    const auto seen = peer.observed();
    check(seen.accepted == 2 && seen.received.size() == 2, "B11: two connections");
}

void b12() {
    // Bounds of 128 header bytes and 64 body bytes. Header bytes, counted by hand:
    // "HTTP/1.1 200 OK\r\n" 17, "Content-Length: 2\r\n" 19, "X-Pad: " P "\r\n" 9 + 81, "\r\n" 2.
    const std::string pad(81, 'p');
    const std::string head = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nX-Pad: " + pad + "\r\n\r\n";
    check(head.size() == 128, "fixture: B12 header section is 128 bytes");
    validate_against(bytes(head + "ok"), After::stay_open,
                     tw::HttpResponse{200, {{"Content-Length", "2"}, {"X-Pad", pad}}, "ok"},
                     "B12 header at bound", 128, 64);
    const std::string body(64, 'b');
    validate_against(bytes("HTTP/1.1 200 OK\r\nContent-Length: 64\r\n\r\n" + body),
                     After::stay_open, tw::HttpResponse{200, {{"Content-Length", "64"}}, body},
                     "B12 body at bound, Content-Length", 128, 64);
    // Chunked: 47 + "40\r\n" 4 + CRLF 2 + "0\r\n" 3 + "\r\n" 2 = 58 header bytes; 64 body bytes.
    validate_against(bytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n40\r\n" + body +
                           "\r\n0\r\n\r\n"),
                     After::stay_open,
                     tw::HttpResponse{200, {{"Transfer-Encoding", "chunked"}}, body},
                     "B12 body at bound, chunked", 128, 64);
}

// --- not_sent ------------------------------------------------------------------------------------

void n1() {
    auto adapter = adapter_for(closed_port());
    expect(adapter->exchange(validate()), not_sent, "N1");
}

void n2() {
    Peer peer(answering("id", bytes("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n")));
    std::vector<tw::detail::LoopbackRoute> routes;
    routes.push_back({"id.twitch.tv", peer.port(), "nowhere.invalid"});
    auto adapter = tw::detail::TwitchHttpLoopback::make(std::move(routes), ca_pem());
    expect(adapter->exchange(validate()), not_sent, "N2");
    expect_nothing(peer, "N2");
}

void handshake_refused(const char *identity_name, std::string_view what) {
    Peer peer(answering(identity_name, bytes("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n")));
    auto adapter = adapter_for(peer.port());
    expect(adapter->exchange(validate()), not_sent, what);
    expect_no_app_bytes(peer, what);
}
void n3() { handshake_refused("rogue", "N3"); }
void n4() { handshake_refused("wrong", "N4"); }

void n5() {
    PeerConfig config;
    config.kind = PeerConfig::Kind::tcp_silent;
    Peer peer(config);
    auto adapter = adapter_for(peer.port());
    const auto start = std::chrono::steady_clock::now();
    expect(adapter->exchange(validate(500ms)), not_sent, "N5");
    const auto took = since(start);
    check(took <= 1500ms,
          "N5 returns within T = 1500 ms, took " + std::to_string(took.count()) + " ms");
    check(peer.observed().accepted == 1, "N5: the peer accepted the TCP connection");
}

// Each request is refused before any connection: not_sent, and the peer saw nothing.
void refused_each(const std::vector<tw::HttpRequest> &requests, std::string_view what) {
    for (std::size_t i = 0; i < requests.size(); ++i) {
        Peer peer(answering("id", bytes("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n")));
        auto adapter = adapter_for(peer.port());
        const auto label = std::string(what) + " case " + std::to_string(i + 1);
        expect(adapter->exchange(requests[i]), not_sent, label);
        expect_nothing(peer, label);
    }
}

void n6() {
    std::vector<tw::HttpRequest> requests;
    for (const char *url :
         {"http://id.twitch.tv/x", "https://other.invalid/x", "https://id.twitch.tv:443/x",
          "https://u@id.twitch.tv/x", "https://id.twitch.tv/x#f", "https://id.twitch.tv"})
        requests.push_back(request("GET", url));
    refused_each(requests, "N6");
}

void n7() {
    const Headers bad{{"Host", "id.twitch.tv"},
                      {"content-length", "0"},
                      {"Transfer-Encoding", "chunked"},
                      {"Connection", "keep-alive"},
                      {"A B", "1"},
                      {"X-V", "a\rb"},
                      {"X-V", "a\nb"},
                      {"X-V", std::string("a\0b", 3)}};
    std::vector<tw::HttpRequest> requests;
    for (const auto &header : bad) {
        auto req = validate();
        req.headers.push_back(header);
        requests.push_back(std::move(req));
    }
    refused_each(requests, "N7");
}

void n8() {
    refused_each({request("PUT", "https://id.twitch.tv/oauth2/revoke"),
                  request("GET", "https://id.twitch.tv/oauth2/validate", {}, "x=1")},
                 "N8");
}

void n9() { refused_each({validate(0ms)}, "N9"); }

// The ALPN extension data (RFC 7301) of a ClientHello record, or empty when it has none.
QByteArray alpn_of(const QByteArray &record) {
    const auto u = [&](qsizetype i) -> qsizetype {
        return i < record.size() ? static_cast<unsigned char>(record[i]) : 0;
    };
    if (record.size() < 9 || u(0) != 0x16 || u(5) != 0x01)
        return {};
    qsizetype p = 9 + 2 + 32;        // record and handshake headers, legacy_version, random
    p += 1 + u(p);                   // legacy_session_id
    p += 2 + (u(p) << 8 | u(p + 1)); // cipher_suites
    p += 1 + u(p);                   // legacy_compression_methods
    const qsizetype end = std::min(record.size(), p + 2 + (u(p) << 8 | u(p + 1)));
    for (p += 2; p + 4 <= end;) {
        const auto type = u(p) << 8 | u(p + 1);
        const auto length = u(p + 2) << 8 | u(p + 3);
        if (type == 0x0010)
            return record.mid(p + 4, length);
        p += 4 + length;
    }
    return {};
}

void n10() {
    PeerConfig config;
    config.kind = PeerConfig::Kind::tcp_client_hello;
    Peer peer(config);
    auto adapter = adapter_for(peer.port());
    expect(adapter->exchange(validate()), not_sent, "N10");
    // 1118.1: exactly one protocol, "http/1.1": list length 9, name length 8, the name.
    const QByteArray want("\x00\x09\x08http/1.1", 11);
    const auto got = alpn_of(peer.observed().client_hello);
    check(got == want, "N10: ALPN offer is exactly http/1.1, got [" + printable(got.toHex()) + "]");
}

// --- outcome_unknown -----------------------------------------------------------------------------

void u1() {
    Peer peer(answering("id", {}));
    auto adapter = adapter_for(peer.port());
    const auto start = std::chrono::steady_clock::now();
    expect(adapter->exchange(validate(500ms)), unknown, "U1");
    const auto took = since(start);
    check(took <= 1500ms,
          "U1 returns within T = 1500 ms, took " + std::to_string(took.count()) + " ms");
    expect_one_request(peer, validate_wire(), "U1");
}

void u2() { validate_against({}, After::reset, unknown, "U2"); }
void u3() { validate_against({}, After::close, unknown, "U3"); }

void u4() {
    // 129 header bytes each (counted as in B12).
    const std::string final_head =
        "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nX-Pad: " + std::string(82, 'p') + "\r\n\r\n";
    check(final_head.size() == 129, "fixture: U4 final header section is 129 bytes");
    validate_against(bytes(final_head + "ok"), After::stay_open, unknown, "U4 final", 128, 64);
    // "HTTP/1.1 103 Early Hints\r\n" 26 + "X-Pad: " Q "\r\n" 9 + 54 + "\r\n" 2, then 38.
    const std::string interim = "HTTP/1.1 103 Early Hints\r\nX-Pad: " + std::string(54, 'q') +
                                "\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";
    check(interim.size() == 129, "fixture: U4 interim header bytes are 129");
    validate_against(bytes(interim), After::stay_open, unknown, "U4 interim", 128, 64);
    // 47 + "2\r\n" 3 + CRLF 2 + "0\r\n" 3 + "X-T: " R "\r\n" 7 + 65 + "\r\n" 2 = 129; body "ok".
    const std::string trailer =
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\nX-T: " +
        std::string(65, 'r') + "\r\n\r\n";
    check(trailer.size() == 129 + 2,
          "fixture: U4 trailer response is 129 header bytes plus 2 body bytes");
    validate_against(bytes(trailer), After::stay_open, unknown, "U4 trailer", 128, 64);
}

void u5() {
    validate_against(bytes("HTTP/1.1 200 OK\r\nContent-Length: 65\r\n\r\n" + std::string(65, 'b')),
                     After::stay_open, unknown, "U5 Content-Length", 128, 64);
    validate_against(bytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n40\r\n" +
                           std::string(64, 'b') + "\r\n1\r\nb\r\n0\r\n\r\n"),
                     After::stay_open, unknown, "U5 chunks", 128, 64);
    validate_against(bytes("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n"), After::stay_open,
                     unknown, "U5 announced length", 128, 64);
}

void u6() {
    validate_against(bytes("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n12345"), After::close,
                     unknown, "U6 Content-Length");
    validate_against(bytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel"),
                     After::close, unknown, "U6 inside a chunk");
    validate_against(bytes("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n"),
                     After::close, unknown, "U6 before the last chunk");
}

void u7() {
    const std::vector<std::pair<std::string, After>> replies{
        {"HTTP/2 200 OK\r\nContent-Length: 0\r\n\r\n", After::stay_open},
        {"HTTP/1.1 99 X\r\nContent-Length: 0\r\n\r\n", After::stay_open},
        {"HTTP/1.1 600 X\r\nContent-Length: 0\r\n\r\n", After::stay_open},
        {"HTTP/1.1 2x0 X\r\nContent-Length: 0\r\n\r\n", After::stay_open},
        {"HTTP/1.1 200 OK\r\nNoColon\r\nContent-Length: 0\r\n\r\n", After::stay_open},
        {"HTTP/1.1 200 OK\r\nX-A: 1\r\n 2\r\nContent-Length: 0\r\n\r\n", After::stay_open},
        {"HTTP/1.1 200 OK\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab", After::stay_open},
        {"HTTP/1.1 200 OK\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n",
         After::stay_open},
        {"HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n0\r\n\r\n", After::stay_open},
        {"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", After::stay_open},
        {"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10000000000000000\r\n",
         After::stay_open},
        {"HTTP/1.1 200 OK\r\n\r\nclose-delimited", After::close}};
    for (std::size_t i = 0; i < replies.size(); ++i)
        validate_against(bytes(replies[i].first), replies[i].second, unknown,
                         "U7 case " + std::to_string(i + 1), 16384, 65536, 2000ms);
}

// --- Environment control
// --------------------------------------------------------------------------

void c1() {
    check(QSslSocket::supportsSsl(), "C1: QSslSocket::supportsSsl()");
    check(QSslSocket::activeBackend() == QStringLiteral("openssl"),
          "C1: active TLS backend is openssl, got " + QSslSocket::activeBackend().toStdString());
}

struct Row {
    std::string_view name;
    void (*run)();
};
const Row rows[] = {
    {"b1-token-post", b1},
    {"b2-validate-get", b2},
    {"b3-helix-create", b3},
    {"b4-chunked-trailer", b4},
    {"b5-interim-dropped", b5},
    {"b6-redirect-returned", b6},
    {"b7-error-statuses", b7},
    {"b8-fields-in-order", b8},
    {"b9-empty-bodies", b9},
    {"b10-consecutive-connections", b10},
    {"b11-concurrent-exchanges", b11},
    {"b12-exact-bounds", b12},
    {"n1-closed-port", n1},
    {"n2-unresolvable-name", n2},
    {"n3-untrusted-ca", n3},
    {"n4-wrong-name", n4},
    {"n5-silent-handshake", n5},
    {"n6-refused-urls", n6},
    {"n7-refused-headers", n7},
    {"n8-refused-methods", n8},
    {"n9-zero-deadline", n9},
    {"n10-alpn-offer", n10},
    {"u1-silent-after-request", u1},
    {"u2-reset-after-request", u2},
    {"u3-close-before-reply", u3},
    {"u4-header-over-bound", u4},
    {"u5-body-over-bound", u5},
    {"u6-early-end", u6},
    {"u7-malformed-replies", u7},
    {"c1-tls-backend", c1},
};
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc != 2) {
        std::cerr << "usage: server_twitch_001c_adapter <row>\n";
        return 2;
    }
    for (const auto &row : rows) {
        if (row.name == argv[1]) {
            // C1: without a TLS backend every row fails visibly, never as a vacuous not_sent.
            check(QSslSocket::supportsSsl(), "TLS backend available (C1)");
            row.run();
            return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    std::cerr << "unknown row " << argv[1] << '\n';
    return 2;
}
