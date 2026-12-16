// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-WS (#1347): the outbound TLS WebSocket client port and its Qt WebSockets adapter
// (owner decision DG = A: Qt6::WebSockets; advisor decision 1347.1). #341's EventSub session and
// #374's Astro session drive it through #1306, which maps the port's events to their inputs and
// their effects to its commands. Examples: tests/qt/twitch_ws/EXAMPLES.md.
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace subathon::server::websocket_client {

// Our own bounds, not provider facts.
inline constexpr std::int64_t open_deadline_ms = 10000; // Open to Opened, else Failed (1347.1 Q4)
inline constexpr std::int64_t close_deadline_ms = 5000; // our Close to the TCP end, then abort
inline constexpr std::uint64_t max_message_bytes = 1048576; // larger: closed with 1009 (Q2)

// --- Commands (executed on the port's thread) ---
// id: the session's connection id. The port never invents one.
struct Open { // url: a secret (it can carry a reconnect token); never logged
    std::uint64_t id;
    std::string url;
};
struct Send { // one whole text message; text must be valid UTF-8 (the caller's duty)
    std::uint64_t id;
    std::string text;
};
struct Ping { // our RFC 6455 ping with an empty payload; the pong deadline is the session's
    std::uint64_t id;
};
struct Close { // Close frame 1000; afterwards the port reports nothing for this id
    std::uint64_t id;
};
using Command = std::variant<Open, Send, Ping, Close>;

// --- Events (queued to the port's thread; never delivered inside execute) ---
struct Opened {
    std::uint64_t id;
};
struct Text { // one whole text message, its UTF-8 bytes as received
    std::uint64_t id;
    std::string frame;
};
struct Binary { // one whole binary message; the payload is dropped
    std::uint64_t id;
};
struct Pong { // a pong the peer sent
    std::uint64_t id;
};
// What the port saw at the end. close_code: the status of the closing handshake as Qt reports it,
// absent when the connection ended without one (a TCP drop is never reported as 1006).
// http_status and retry_after: always absent with this adapter, because Qt WebSockets does not
// expose the upgrade response (1347.1 Q1). They stay in the port for the sessions' inputs.
struct End {
    std::optional<std::uint16_t> close_code;
    std::optional<std::uint16_t> http_status;
    std::optional<std::string> retry_after;
};
struct Closed { // ended after Opened
    std::uint64_t id;
    End end;
};
struct Failed { // ended before Opened: refused Open, TCP, TLS or upgrade failure, open deadline
    std::uint64_t id;
    End end;
};
using Event = std::variant<Opened, Text, Binary, Pong, Closed, Failed>;

// Rules (each is a row of the examples table):
// - Open: the url is an absolute wss URL with a host, without userinfo or fragment. Any other
//   url, or an id given to an earlier Open, is refused: Failed{id, {}} with no connection attempt.
//   A refused Open leaves an earlier connection with the same id as it is. The upgrade request
//   carries the url's path and query and no extra headers (Q3).
// - TLS: the system trust store, peer verification including the host name (or IP address),
//   Qt's secure protocols, no proxy, never ignoreSslErrors. A TLS failure is Failed.
// - The open deadline: an Open that is not Opened within open_deadline_ms is aborted and Failed.
// - Messages: each whole text message is one Text and each binary message one Binary, whatever
//   its fragmentation (RFC 6455 5.4). A message above max_message_bytes is not delivered: the
//   connection is closed with 1009 and reported as Closed{id, {1009}}. Exactly at the bound is
//   delivered.
// - Server pings are answered by Qt itself with the same payload (RFC 6455 5.5.2-5.5.3) and are
//   not reported. Qt has no public pong call and no ping signal, so a session's own Pong effect
//   maps to nothing and #374's PingFrame input is never produced.
// - Send and Ping act only on an Opened connection; for an id that is unknown, not yet Opened or
//   ended, they do nothing. Close for an unknown or ended id does nothing; before Opened it
//   aborts the attempt. After Close the port reports nothing more for that id; when the peer
//   does not end the TCP connection within close_deadline_ms, the port aborts it.
// - Each accepted Open ends in exactly one Closed or Failed, unless the caller's Close comes
//   first. Opened comes at most once and before any Text, Binary, Pong or Closed for it.
// - The adapter writes no log line. Errors are reported only as End.
class Port {
  public:
    virtual ~Port() = default;
    // Never calls the sink; events follow from the event loop.
    virtual void execute(const Command &command) = 0;
};

// The production adapter. It lives on the thread that creates it, which runs a Qt event loop,
// and calls sink there, one event at a time (Q7). Requires a QCoreApplication. Destroying the
// port aborts every connection and reports nothing.
[[nodiscard]] std::unique_ptr<Port> make_qt_port(std::function<void(Event)> sink);

// Limitations (recorded, not supported capabilities):
// (1) http_status and retry_after are never known (Q1).
// (2) A peer Close frame without a status is reported as close_code 1000: Qt reports 1000 where
//     RFC 6455 7.1.5 says 1005 (Q6).
// (3) Loopback-tested only; the Twitch and Astro endpoints are verified live by #342 and #375.
} // namespace subathon::server::websocket_client
