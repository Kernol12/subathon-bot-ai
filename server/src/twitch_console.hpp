// SPDX-License-Identifier: GPL-3.0-or-later
// #977 MVP Twitch connection by console: the Twitch console and its CLI client mode. This header
// is the contract (rows T1-T9; advisors 977.4, 977.6, owner decision DR). It copies the shape of
// docs/contracts/identity-enrollment-v1.md §8 (C1-C8) and of streamelements_console.hpp in its
// own adapter (977.4 point 7) and calls the console overloads of twitch_authorization.hpp
// (docs/contracts/twitch-authorization-state-v1.md §3 "Console authority", §7). #1306 composes
// the listener and passes the callback address in use, from the server file or the checked
// deployment (#1844). Server-private, library subathon_twitch_console.
//
// T1 Listener: its own QLocalServer at a path given by composition, separate from #245's and
//    #1375's sockets. The socket's folder belongs to the server's user with no group or other
//    access, and the socket is user-only (IE C1 shape).
// T2 Console-operator authority: the peer's SO_PEERCRED uid must equal the server's effective
//    uid, checked per connection before any byte is read; otherwise `unavailable` and close.
//    After T2 the adapter mints one ConsoleOperator for this invocation only
//    (console_operator.hpp); it is the authority of the console overloads (state §3).
// T3 Request: line 1 is exactly one command line below; every line ends in LF and nothing
//    follows the last one. A value is 1..its bound bytes, each 0x21-0x7E.
//    - `twitch-application`, then the client ID and the client secret, each 1-256 bytes
//      (PR #960 §4 bound) -> submit_application(operator, ...).
//    - `twitch-link` alone -> begin_authorization(operator, link, ...) for the broadcaster.
//    - `twitch-complete`, then the redirected URL pasted from the browser's address bar, at most
//      url_limit bytes and holding a `?` (DR Part 1 A). The query is the bytes after the first
//      `?` up to the first `#` or the end; the bytes before it are not interpreted. It goes
//      unchanged to the one-argument complete_callback, which applies its own bounds (state §7).
//    - `twitch-status` alone -> guidance(context) and health(broadcaster).
//    Anything else, among them `twitch-bot-link` and `twitch-sign-in` (#1303 cuts the bot grant,
//    sign-in and linking), is `unavailable` with no call.
// T4 One live invocation, from the T2 check to its end; a second entitled connection is answered
//    `busy`. The request must be complete within Options::request_deadline_ms, our own
//    constant; otherwise `unavailable` with no call. A peer that ends the connection before the
//    request is complete ends the invocation with no call. A call, once made, is not cancelled
//    by a disconnect: its result stands and no reply is written (`twitch-status` reads it back).
// T5 Secrets: the request is read into one guarded buffer that is wiped on every end of the
//    invocation. The client secret is passed only to submit_application, which stores it in the
//    application record as merged (#270). The one-time code inside the pasted URL is held only
//    for the complete_callback call, whose query copy is wiped after it returns (977.6).
// T6 Replies, each line ending in LF; a variable value prints every byte outside 0x21-0x7E as `?`:
//    - `validated` after a submission; `authorize: <url>` after a begin, written once, to this
//      invocation only (977.4 point 2); `linked: <login>` after a completion;
//    - for status: `application: <absent|validated|unreadable|unknown>`,
//      `callback: <configured|unconfigured>`, `broadcaster: <absent|healthy|unverified|uncertain|
//      reauthorization_required>`, then `login: <login>` when the grant has one;
//    - `refused: <name>` for a Twitch refusal, the enumerator's name (twitch_authorization.hpp);
//    - `busy` or `unavailable`.
// T7 Nothing is logged. The client secret and the one-time code never appear in a reply, a Qt
//    message, an audit fact, an error or a file; the authorize URL appears only in T6's reply.
// T8 CLI client mode: sends the command's line 1, then reads the command's values, one line each,
//    from the given input, never from argv or the environment, with terminal echo off while it
//    reads from a terminal (restored after). It refuses locally above a bound without
//    connecting, prints a reply of 1-reply_limit bytes of 0x20-0x7E and LF ending in LF once
//    (anything else as `unavailable`), exits 0 when the reply starts with `validated`,
//    `authorize: `, `linked: ` or `application: ` and 1 otherwise, and writes no file.
// T9 Not here: the bot grant, sign-in and linking, disconnect, every HTTP route and the browser
//    callback route or page, the server file and its decoder (#1417), composition (#1306), the
//    desktop client and live checks (the #977 after-mvp follow-up). Requests to Twitch are only
//    those Authorization sends through its HttpPort.
#pragma once
#include <QObject>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream>
#include <string_view>
#include <subathon/server/connector_lifecycle.hpp>
#include <sys/types.h>

namespace subathon::server::twitch {
class Authorization;
}

namespace subathon::server::twitch_console {

// T3, T6: the command lines and the fixed reply lines.
inline constexpr std::string_view application_line = "twitch-application\n";
inline constexpr std::string_view link_line = "twitch-link\n";
inline constexpr std::string_view complete_line = "twitch-complete\n";
inline constexpr std::string_view status_line = "twitch-status\n";
inline constexpr std::string_view validated_line = "validated\n";
inline constexpr std::string_view busy_line = "busy\n";
inline constexpr std::string_view unavailable_line = "unavailable\n";
// T3: the client ID and secret bound (PR #960 §4); the pasted URL bound, our own constant: the
// 2,048-byte callback URL of #1417, its `?` and the 8,192-byte query of PR #960 §4.
inline constexpr std::size_t credential_limit = 256;
inline constexpr std::size_t url_limit = 2048 + 1 + 8192;
// T4: the default request deadline. T8: the reply bound. Both our own constants.
inline constexpr int default_request_deadline_ms = 10000;
inline constexpr std::size_t reply_limit = 65536;

struct Options {
    QString path;                                          // T1: given by composition
    uid_t server_uid = 0;                                  // T2: composition passes geteuid()
    ConnectorSetupContext context;                         // T3: the callback address in use
    int request_deadline_ms = default_request_deadline_ms; // T4
};

// T1-T7. Construct, use and destroy on the authorization thread, the thread that owns
// `authorization` (twitch_authorization.hpp): each call runs there and blocks that thread's
// event loop until it returns.
class Console final : public QObject {
  public:
    Console(twitch::Authorization &authorization, Options);
    ~Console() override;
    Console(const Console &) = delete;
    Console &operator=(const Console &) = delete;
    // T1: false when the folder is not owner-only or the socket cannot listen.
    bool listen();
    // T4: whether an invocation is live.
    [[nodiscard]] bool invocation_live() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// T8: the command chosen by the CLI's caller.
enum class Command : std::uint8_t { application, link, complete, status };

// T8: reads the command's values from `input_fd`, connects to `path`, writes the reply to `out`
// once and answers the exit status. Blocking; runs outside the server's Qt threads.
int run_client(const QString &path, Command, int input_fd, std::ostream &out);

} // namespace subathon::server::twitch_console
