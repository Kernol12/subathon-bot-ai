// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-WS (#1347): one invocation per row of EXAMPLES.md (`server_twitch_ws_client <row>`).
// Expected values come from RFC 6455, the header contract (websocket_client.hpp), the #1347 scope
// lines and advisor decision 1347.1, derived by hand: whole event lists and the frames the
// loopback peer decoded. Synthetic values only; no connection leaves 127.0.0.1.
#include "support.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSslSocket>
#include <QString>
#include <cstdlib>
#include <iostream>
#include <mutex>

namespace {
using namespace twitch_ws;

QByteArray bytes(std::string_view text) {
    return QByteArray(text.data(), static_cast<qsizetype>(text.size()));
}
std::string text_of(const QByteArray &raw) { return raw.toStdString(); }

// The peer decoded exactly `want` (opcode, FIN, masked, payload) from the client.
void expect_frames(const Connection &c, const std::vector<Frame> &want, std::string_view what) {
    bool ok = c.frames.size() == want.size();
    for (std::size_t i = 0; ok && i < want.size(); ++i)
        ok = c.frames[i].opcode == want[i].opcode && c.frames[i].fin == want[i].fin &&
             c.frames[i].masked == want[i].masked && c.frames[i].payload == want[i].payload;
    std::string got;
    for (const auto &f : c.frames)
        got += " (op " + std::to_string(f.opcode) + ", " + std::to_string(f.payload.size()) +
               " bytes)";
    check(ok, std::string(what) + ": peer decoded" + (got.empty() ? " nothing" : got));
}
Frame client_frame(int opcode, QByteArray payload) { return {opcode, true, true, payload}; }

// Waits until `client` has `n` events for `id`.
bool wait_events(const Client &client, std::uint64_t id, std::size_t n, int ms = 5000) {
    return wait_until([&] { return client.events_for(id).size() >= n; }, ms);
}

// --- Kept behaviour

void b1() {
    Peer peer;
    Client client;
    client.execute(ws::Open{1, peer.url("/ws?x=1")});
    check(client.events.empty(), "B1: no event before execute returned");
    wait_events(client, 1, 1);
    settle(200);
    expect(client.events, {ws::Opened{1}}, "B1");
    check(peer.count() == 1 && peer.at(0).target == "/ws?x=1",
          "B1: one upgrade with request target /ws?x=1");
}

void b2() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b2");
    // "Grüße €😀" as UTF-8 bytes, spelled out (split so no hex escape runs on).
    const std::string greeting = "Gr\xC3\xBC\xC3\x9F"
                                 "e \xE2\x82\xAC\xF0\x9F\x98\x80";
    peer.send(c, frame(0x1, bytes(R"({"a":1})")));
    peer.send(c, frame(0x1, bytes(greeting)));
    wait_events(client, 1, 3);
    settle(200);
    expect(client.events, {ws::Opened{1}, ws::Text{1, R"({"a":1})"}, ws::Text{1, greeting}}, "B2");
}

void b3() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b3");
    QByteArray message;
    for (int i = 0; i < 300; ++i)
        message.append(static_cast<char>('a' + i % 26));
    peer.send(c, frame(0x1, message.left(100), false) + frame(0x0, message.mid(100, 100), false) +
                     frame(0x0, message.mid(200), true));
    wait_events(client, 1, 2);
    settle(200);
    expect(client.events, {ws::Opened{1}, ws::Text{1, text_of(message)}}, "B3");
}

void b4() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b4");
    client.execute(ws::Send{1, R"({"type":"subscribe"})"});
    wait_until([&] { return !c.frames.empty(); });
    settle(300);
    expect_frames(c, {client_frame(0x1, R"({"type":"subscribe"})")},
                  "B4: one masked FIN text frame with exactly the bytes");
    expect(client.events, {ws::Opened{1}}, "B4 events");
}

void b5() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b5");
    peer.send(c, frame(0x2, QByteArray("\x01\x02\x03\x04\x05", 5)) + frame(0x1, "t"));
    wait_events(client, 1, 3);
    settle(200);
    expect(client.events, {ws::Opened{1}, ws::Binary{1}, ws::Text{1, "t"}}, "B5");
}

void b6() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b6");
    QElapsedTimer timer;
    timer.start();
    peer.send(c, frame(0x9, "srv-1"));
    const bool answered = wait_until([&] { return !c.frames.empty(); }, 1000);
    check(answered && timer.elapsed() <= 1000, "B6: pong within 1000 ms");
    settle(300);
    expect_frames(c, {client_frame(0xA, "srv-1")}, "B6: one pong with payload srv-1");
    expect(client.events, {ws::Opened{1}}, "B6: nothing reported after Opened");
}

void b7() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b7");
    client.execute(ws::Ping{1});
    wait_events(client, 1, 2);
    settle(200);
    expect_frames(c, {client_frame(0x9, {})}, "B7: one ping with an empty payload");
    expect(client.events, {ws::Opened{1}, ws::Pong{1}}, "B7");
}

void b8() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b8");
    peer.send(c, frame(0x8, close_payload(4000, "bye")));
    wait_events(client, 1, 2);
    settle(200);
    expect(client.events, {ws::Opened{1}, ws::Closed{1, code(4000)}}, "B8");
    check(c.frames.size() == 1 && c.frames[0].opcode == 0x8, "B8: the client answered with Close");
}

void b9() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b9");
    peer.abort(c);
    wait_events(client, 1, 2);
    settle(200);
    expect(client.events, {ws::Opened{1}, ws::Closed{1, absent()}}, "B9");
}

void b10() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/b10");
    client.execute(ws::Close{1});
    wait_until([&] { return c.ended; });
    settle(1000);
    expect_frames(c, {client_frame(0x8, QByteArray("\x03\xE8", 2))},
                  "B10: one Close frame 1000 without reason");
    expect(client.events, {ws::Opened{1}}, "B10: nothing after Close");
}

void b11() {
    Peer peer;
    Client client;
    auto &c1 = opened(peer, client, 1, "/c1");
    auto &c2 = opened(peer, client, 2, "/c2");
    peer.send(c1, frame(0x1, "a"));
    peer.send(c2, frame(0x1, "b"));
    wait_until([&] { return client.events.size() >= 4; });
    client.execute(ws::Close{1});
    wait_until([&] { return c1.ended; });
    client.execute(ws::Send{2, "c"});
    wait_until([&] { return !c2.frames.empty(); });
    settle(300);
    expect(client.events_for(1), {ws::Opened{1}, ws::Text{1, "a"}}, "B11 id 1");
    expect(client.events_for(2), {ws::Opened{2}, ws::Text{2, "b"}}, "B11 id 2");
    expect_frames(c2, {client_frame(0x1, "c")}, "B11: c on /c2");
}

void b12() {
    Peer peer;
    Client client;
    auto &one = opened(peer, client, 1, "/one");
    auto &two = opened(peer, client, 2, "/two");
    const QByteArray at_bound(1048576, 'x');
    const QByteArray over(1048577, 'x');
    peer.send(one, frame(0x1, at_bound));
    peer.send(two, frame(0x1, over));
    wait_until([&] { return client.events_for(1).size() >= 2 && client.events_for(2).size() >= 2; },
               10000);
    settle(300);
    expect(client.events_for(1), {ws::Opened{1}, ws::Text{1, text_of(at_bound)}}, "B12 at bound");
    expect(client.events_for(2), {ws::Opened{2}, ws::Closed{2, code(1009)}}, "B12 over bound");
}

// --- Failures before Opened

void f1() {
    Client client;
    client.execute(ws::Open{1, "wss://127.0.0.1:" + std::to_string(closed_port()) + "/f1"});
    wait_events(client, 1, 1);
    settle(200);
    expect(client.events, {ws::Failed{1, absent()}}, "F1");
}

// The peer presents `identity`; the port fails before any upgrade byte.
void tls_refused(const char *identity, bool production, std::string_view row) {
    Peer peer(Peer::Kind::websocket, identity);
    Client client(production);
    client.execute(ws::Open{1, peer.url("/f")});
    wait_events(client, 1, 1);
    settle(300);
    expect(client.events, {ws::Failed{1, absent()}}, row);
    check(peer.accepted() == 1, std::string(row) + ": the peer accepted the TCP connection");
    check(peer.count() == 0, std::string(row) + ": no upgrade bytes");
}
void f2() { tls_refused("rogue", false, "F2"); }
void f3() { tls_refused("wrong", false, "F3"); }
void f4() { tls_refused("peer", true, "F4"); }

void upgrade_refused(const QByteArray &answer, bool close, std::string_view row) {
    Peer peer(Peer::Kind::http_answer, "peer", answer, close);
    Client client;
    client.execute(ws::Open{1, peer.url("/r")});
    wait_events(client, 1, 1);
    settle(300);
    expect(client.events, {ws::Failed{1, absent()}}, row);
    check(peer.count() == 1 && peer.at(0).target == "/r",
          std::string(row) + ": the peer received the upgrade request");
}
void r1() {
    upgrade_refused("HTTP/1.1 429 Too Many Requests\r\nRetry-After: 7\r\nContent-Length: 0\r\n\r\n",
                    false, "R1");
}
void r2() {
    upgrade_refused("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
                    true, "R2");
}

void r3() {
    Peer peer(Peer::Kind::tcp_silent);
    Client client;
    QElapsedTimer timer;
    timer.start();
    client.execute(ws::Open{1, peer.url("/r3")});
    wait_events(client, 1, 1, static_cast<int>(ws::open_deadline_ms) + 2000);
    const auto elapsed = timer.elapsed();
    check(elapsed >= ws::open_deadline_ms && elapsed <= ws::open_deadline_ms + 1000,
          "R3: Failed at the open deadline, after " + std::to_string(elapsed) + " ms");
    expect(client.events, {ws::Failed{1, absent()}}, "R3");
    check(peer.accepted() == 1, "R3: the peer accepted the TCP connection");
    check(wait_until([&] { return peer.count() == 1 && peer.at(0).ended; }, 1000),
          "R3: the peer's connection is closed");
}

// --- Refusals, secrets and environment

void n1() {
    Peer peer;
    Client client;
    const auto p = std::to_string(peer.port());
    const std::vector<std::string> urls = {"ws://127.0.0.1:" + p + "/",
                                           "https://127.0.0.1:" + p + "/",
                                           "wss://u@127.0.0.1:" + p + "/",
                                           "wss://127.0.0.1:" + p + "/#f",
                                           "",
                                           "not a url"};
    for (std::size_t i = 0; i < urls.size(); ++i)
        client.execute(ws::Open{i + 1, urls[i]});
    client.execute(ws::Open{1, "wss://127.0.0.1:" + p + "/"});
    check(client.events.empty(), "N1: no event before execute returned");
    wait_until([&] { return client.events.size() >= 7; });
    settle(300);
    expect(client.events,
           {ws::Failed{1, absent()}, ws::Failed{2, absent()}, ws::Failed{3, absent()},
            ws::Failed{4, absent()}, ws::Failed{5, absent()}, ws::Failed{6, absent()},
            ws::Failed{1, absent()}},
           "N1");
    check(peer.accepted() == 0, "N1: the peer accepted no connection");
}

void n2() {
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/n2");
    peer.send(c, frame(0x8, close_payload(4000)));
    wait_events(client, 1, 2);
    wait_until([&] { return c.ended; });
    for (const std::uint64_t id : {1u, 9u}) {
        client.execute(ws::Send{id, "x"});
        client.execute(ws::Ping{id});
        client.execute(ws::Close{id});
    }
    settle(1000);
    expect(client.events, {ws::Opened{1}, ws::Closed{1, code(4000)}}, "N2");
    check(peer.accepted() == 1, "N2: the peer accepted one connection");
    check(c.frames.size() == 1 && c.frames[0].opcode == 0x8,
          "N2: the peer received nothing but the Close answer");
}

std::mutex captured_lock;
std::vector<QString> captured;
void capture(QtMsgType, const QMessageLogContext &, const QString &message) {
    const std::lock_guard lock(captured_lock);
    captured.push_back(message);
}

void l1() {
    const std::string secret = "/l1-secret-path?reconnect_token=synthetic-reconnect-token";
    qInstallMessageHandler(capture);
    {
        Peer rogue(Peer::Kind::websocket, "rogue");
        Peer refusing(
            Peer::Kind::http_answer, "peer",
            "HTTP/1.1 429 Too Many Requests\r\nRetry-After: 7\r\nContent-Length: 0\r\n\r\n");
        Peer closing;
        Client client;
        client.execute(ws::Open{1, "wss://127.0.0.1:" + std::to_string(closed_port()) + secret});
        client.execute(ws::Open{2, rogue.url(secret)});
        client.execute(ws::Open{3, refusing.url(secret)});
        auto &c = opened(closing, client, 4, secret);
        closing.send(c, frame(0x8, close_payload(4000, "bye")));
        wait_until([&] { return client.events.size() >= 5; });
        settle(300);
        expect(client.events_for(1), {ws::Failed{1, absent()}}, "L1 F1 flow");
        expect(client.events_for(2), {ws::Failed{2, absent()}}, "L1 F2 flow");
        expect(client.events_for(3), {ws::Failed{3, absent()}}, "L1 R1 flow");
        expect(client.events_for(4), {ws::Opened{4}, ws::Closed{4, code(4000)}}, "L1 B8 flow");
    }
    qInstallMessageHandler(nullptr);
    const std::lock_guard lock(captured_lock);
    for (const auto &message : captured)
        check(!message.contains(QStringLiteral("synthetic-reconnect-token")) &&
                  !message.contains(QStringLiteral("reconnect_token")) &&
                  !message.contains(QStringLiteral("l1-secret-path")),
              "L1: a captured message carries the URL: " + message.toStdString());
    std::cout << "L1: " << captured.size() << " message(s) captured\n";
}

void c1() {
    check(QSslSocket::supportsSsl(), "C1: QSslSocket::supportsSsl()");
    check(QSslSocket::activeBackend() == QStringLiteral("openssl"),
          "C1: active TLS backend is openssl, got " + QSslSocket::activeBackend().toStdString());
    Peer peer;
    Client client;
    auto &c = opened(peer, client, 1, "/c1");
    const auto *tls = qobject_cast<QSslSocket *>(c.socket);
    const auto protocol = tls ? tls->sessionProtocol() : QSsl::UnknownProtocol;
    check(protocol == QSsl::TlsV1_2 || protocol == QSsl::TlsV1_3,
          "C1: negotiated TLS 1.2 or TLS 1.3");
    expect(client.events, {ws::Opened{1}}, "C1");
}

struct Row {
    std::string_view name;
    void (*run)();
};
const Row rows[] = {
    {"b1-open", b1},
    {"b2-text-in", b2},
    {"b3-fragmented", b3},
    {"b4-send", b4},
    {"b5-binary-in", b5},
    {"b6-server-ping", b6},
    {"b7-our-ping", b7},
    {"b8-peer-close-code", b8},
    {"b9-tcp-drop", b9},
    {"b10-local-close", b10},
    {"b11-two-connections", b11},
    {"b12-size-bound", b12},
    {"f1-refused", f1},
    {"f2-untrusted-ca", f2},
    {"f3-wrong-name", f3},
    {"f4-production-trust", f4},
    {"r1-upgrade-429", r1},
    {"r2-upgrade-502", r2},
    {"r3-silent-handshake", r3},
    {"n1-refused-urls", n1},
    {"n2-unknown-ids", n2},
    {"l1-url-secret", l1},
    {"c1-tls-backend", c1},
};
} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc != 2) {
        std::cerr << "usage: server_twitch_ws_client <row>\n";
        return 2;
    }
    for (const auto &row : rows) {
        if (row.name == argv[1]) {
            // C1: without a TLS backend every row fails visibly, never as a vacuous Failed.
            check(QSslSocket::supportsSsl(), "TLS backend available (C1)");
            row.run();
            return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        }
    }
    std::cerr << "unknown row " << argv[1] << '\n';
    return 2;
}
