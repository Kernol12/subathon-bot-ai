// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001c (#1118) test support shared by both suites: row checks, runtime-built synthetic
// values (333.52), the certificates of the CTest setup fixture, and a scripted in-process TLS
// loopback peer on its own thread. The peer keeps every byte it receives or sends in Qt
// containers, which allocate with malloc, so the erasure suite's operator-new scan does not see
// the peer's own copies (and does not need to: they are the remote side).
#include <QByteArray>
#include <QSslCertificate>
#include <QSslKey>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <subathon/server/detail/twitch_http_loopback.hpp>
#include <subathon/server/twitch_http_adapter.hpp>
#include <vector>

namespace twitch_001c {
namespace tw = subathon::server::twitch;

// Counts failed checks of the running row; a row passes when none failed.
extern int failures;
bool check(bool ok, std::string_view what);

// 333.52: a synthetic 40-byte value built at runtime from a fixed seed (never a literal in
// source): letters and digits without `x`, `y` or `#`, in the caller's static storage.
std::string_view generated(std::array<char, 40> &out, std::uint32_t seed);

// A certificate and key written by make_certs.cmake: "id", "api", "wrong" or "rogue".
struct Identity {
    QSslCertificate certificate;
    QSslKey key;
};
Identity identity(const char *name);
// The trusted test CA (PEM), as the adapter's loopback seam takes it.
std::string ca_pem();

// What the peer does after it has received one complete request.
enum class After { stay_open, close, reset };
struct Answer {
    QByteArray bytes; // sent as one write; may be empty
    After after = After::stay_open;
};

struct PeerConfig {
    // tls: a TLS server with `identity`. tcp_silent: accepts TCP and never answers.
    // tcp_client_hello: keeps the first TLS record it receives, then closes the connection.
    enum class Kind { tls, tcp_silent, tcp_client_hello } kind = Kind::tls;
    Identity identity;
    // The answer to a complete request (the bytes received on that connection so far).
    std::function<Answer(const QByteArray &request)> answer;
    // Answers are held until this many complete requests have arrived in total (row B11).
    int hold_until = 1;
};

struct Observed {
    int accepted = 0;                 // TCP connections accepted
    int encrypted = 0;                // TLS handshakes completed
    std::vector<QByteArray> received; // every byte received per encrypted connection, in order
    QByteArray client_hello;          // tcp_client_hello: the first TLS record received
};

// A scripted loopback peer on 127.0.0.1 with its own thread and event loop.
class Peer {
  public:
    explicit Peer(PeerConfig config);
    ~Peer();
    Peer(const Peer &) = delete;
    Peer &operator=(const Peer &) = delete;
    [[nodiscard]] std::uint16_t port() const;
    // Waits 150 ms for late connections, then reads what the peer saw.
    [[nodiscard]] Observed observed();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// A TLS peer for `name` answering every request with `answer` and then doing `after`.
PeerConfig answering(const char *name, QByteArray answer, After after = After::stay_open);
// A loopback port with no listener.
std::uint16_t closed_port();
// The adapter with `host` routed to 127.0.0.1:port, trusting the test CA only.
std::unique_ptr<tw::TwitchHttpAdapter> adapter_for(std::uint16_t port,
                                                   std::string host = "id.twitch.tv");

// Whole-value comparison and printing for failure messages.
bool same(const std::variant<tw::HttpResponse, tw::TransportFailure> &got,
          const std::variant<tw::HttpResponse, tw::TransportFailure> &want);
std::string describe(const std::variant<tw::HttpResponse, tw::TransportFailure> &value);
QByteArray bytes(std::string_view text);

} // namespace twitch_001c
