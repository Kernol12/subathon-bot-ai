// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-WS (#1347) test support: row checks, the certificates of the CTest setup fixture, a
// client that records the port's events, and the one shared in-process loopback peer. The peer
// runs in the test's own event loop (the port never blocks). It answers the upgrade itself
// (RFC 6455 4.2.2), decodes the client's masked frames and writes well-formed unmasked frames
// (1347.1 Q9: no malformed frame or malformed HTTP).
#include <QByteArray>
#include <QObject>
#include <QSslCertificate>
#include <QSslKey>
#include <QTcpSocket>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <subathon/server/detail/websocket_client_loopback.hpp>
#include <subathon/server/websocket_client.hpp>
#include <vector>

namespace twitch_ws {
namespace ws = subathon::server::websocket_client;

// Counts failed checks of the running row; a row passes when none failed.
extern int failures;
bool check(bool ok, std::string_view what);

// Runs the event loop until done() or ms elapsed; returns done().
bool wait_until(const std::function<bool()> &done, int ms = 5000);
// Runs the event loop for ms.
void settle(int ms);

// --- The port under test

// Records every event with the checks every row shares: none inside execute, all on the port's
// thread (EXAMPLES.md fixture paragraph). `production` selects make_qt_port, else the loopback
// seam trusting the test CA.
class Client {
  public:
    explicit Client(bool production = false);
    ~Client();
    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;
    void execute(const ws::Command &command);
    std::vector<ws::Event> events;
    [[nodiscard]] std::vector<ws::Event> events_for(std::uint64_t id) const;

  private:
    std::unique_ptr<ws::Port> port_;
    bool executing_ = false;
    int inside_ = 0;
    int foreign_ = 0;
};

// Whole-value event comparison and printing.
bool same(const ws::Event &a, const ws::Event &b);
std::string describe(const std::vector<ws::Event> &events);
void expect(const std::vector<ws::Event> &got, const std::vector<ws::Event> &want,
            std::string_view what);
ws::End absent();
ws::End code(std::uint16_t close_code);

// --- The loopback peer

// One frame the peer decoded from the client.
struct Frame {
    int opcode = 0;
    bool fin = false;
    bool masked = false;
    QByteArray payload;
};

struct Connection {
    QTcpSocket *socket = nullptr; // a QSslSocket except for Kind::tcp_silent
    QByteArray received;          // every decrypted byte, in order
    QByteArray target;            // the upgrade request target
    bool upgraded = false;        // the 101 answer was written
    std::vector<Frame> frames;    // client frames after the upgrade, in order
    qsizetype parsed = 0;         // offset of the next undecoded frame in `received`
    bool close_sent = false;      // the peer has sent a Close frame
    bool ended = false;           // the TCP connection ended
};

class Peer {
  public:
    // websocket: TLS, answers the upgrade with 101, answers Close and ping (EXAMPLES.md).
    // http_answer: TLS, answers the upgrade request with `answer`, then closes TCP if `close`.
    // tcp_silent: plain TCP, accepts and never answers.
    enum class Kind { websocket, http_answer, tcp_silent };
    explicit Peer(Kind kind = Kind::websocket, const char *identity = "peer",
                  QByteArray answer = {}, bool close = false);
    ~Peer();
    Peer(const Peer &) = delete;
    Peer &operator=(const Peer &) = delete;

    [[nodiscard]] std::uint16_t port() const { return port_; }
    [[nodiscard]] std::string url(std::string_view path) const; // wss://127.0.0.1:P<path>
    [[nodiscard]] int accepted() const { return accepted_; }    // TCP connections
    [[nodiscard]] std::size_t count() const { return connections_.size(); } // after TLS
    Connection &at(std::size_t index) { return *connections_.at(index); }
    // The connection whose upgrade target is `target`, or nullptr.
    Connection *find(std::string_view target);
    void send(Connection &connection, const QByteArray &frame_bytes);
    void abort(Connection &connection); // ends TCP without a Close frame

  private:
    void adopt(QTcpSocket *socket);
    void read(Connection &connection);
    std::vector<std::unique_ptr<Connection>> connections_;
    QObject context_; // owns the server and every socket; destroyed first
    Kind kind_;
    QByteArray answer_;
    bool close_ = false;
    std::uint16_t port_ = 0;
    int accepted_ = 0;
};

// A server frame (unmasked, RFC 6455 5.2), and a Close payload (status, reason).
QByteArray frame(int opcode, const QByteArray &payload, bool fin = true);
QByteArray close_payload(std::uint16_t status, const QByteArray &reason = {});
// Waits until the client reported Opened{id} and the peer has the connection for `path`.
Connection &opened(Peer &peer, Client &client, std::uint64_t id, std::string_view path);
// A loopback port with no listener.
std::uint16_t closed_port();

} // namespace twitch_ws
