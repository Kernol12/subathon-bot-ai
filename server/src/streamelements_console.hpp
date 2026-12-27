// SPDX-License-Identifier: GPL-3.0-or-later
// #1375 SE MVP setup: the StreamElements JWT console and its CLI client mode. This header is
// the contract (rows S1-S9; advisor 1375.2). It copies the shape of
// docs/contracts/identity-enrollment-v1.md §8 (C1-C8) in its own adapter and stores through
// docs/contracts/server-credential-storage-v1.md (CS). #1306 composes the listener and binds
// the generation sink. Server-private, library subathon_streamelements_console.
//
// S1 Listener: its own QLocalServer at a path given by composition, separate from #245's
//    socket. The socket's folder belongs to the server's user with no group or other access,
//    and the socket is user-only (IE C1 shape).
// S2 Console-operator authority: the peer's SO_PEERCRED uid must equal the server's effective
//    uid, checked per connection before any byte is read; otherwise `unavailable` and close.
//    After S2 the adapter mints one ConsoleOperator for this invocation only
//    (console_operator.hpp); the slot write takes it as a required parameter.
// S3 Request: line 1 exactly `streamelements-jwt`; line 2 the JWT, 1-65,536 bytes (CS l.35,
//    1375.2 Q4), each byte visible ASCII 0x21-0x7E (Q7); each line ends in LF and nothing
//    follows the JWT line. Anything else is `unavailable` with nothing stored. The JWT goes
//    into one guarded buffer that is wiped on every end of the invocation.
// S4 One live invocation, from the S2 check to its end; a second entitled connection is
//    answered `busy`. The request must be complete within Options::request_deadline_ms, our
//    own constant; otherwise `unavailable`. A peer that ends the connection before the request
//    is complete ends the invocation with nothing stored and nothing written: a read EOF
//    closes Qt's local socket, so no reply can be written (advisor 1375.4).
// S5 Write: one writer work: stage_streamelements_jwt(...) on the scope of
//    streamelements_credential_scope(installation_ref), then Options::audit stages the row of
//    this entry (#1688), then COMMIT. With no key handle or no audit port the answer is
//    `unavailable` and no work runs. If the row cannot be staged, nothing is stored. The port
//    also refuses as soon as a channel is saved (#1817, http-api-streamelements-setup-v1 §2).
// S6 Only after an acknowledged COMMIT and normal work completion is the generation sink called
//    once and then `stored` written. A refusal (among them a prior record that does not
//    authenticate, which stays stored: CS l.27-30), a rollback, a writer error or an unknown
//    outcome is `unavailable` with no sink call. Once the work is admitted, a disconnect does
//    not cancel it: the commit stands and the sink is called, with nothing written (IE C06).
// S7 Output: exactly one line, `stored`, `busy` or `unavailable`. Nothing is logged. The JWT
//    never appears in a reply, a log message, an error or a file.
// S8 CLI client mode: reads one line from the given input, never from argv or the
//    environment, with terminal echo off while it reads from a terminal (restored after). It
//    refuses locally above the bound without connecting, sends the request, prints the reply
//    once, exits 0 on `stored` and 1 otherwise, and writes no file.
// S9 Not here: validation against StreamElements (`validated` only after an acknowledged
//    subscription, 374.2 Q5), removal (#730), the management UI (#978), OAuth, the server file
//    and the channel id (#1417). Nothing here sends a request to StreamElements.
#pragma once
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <subathon/server/console_operator.hpp>
#include <subathon/server/credential_storage.hpp>
#include <sys/types.h>

namespace subathon::server {
class SqliteWriter;
}

namespace subathon::server::streamelements_console {

// S3, S7: the request head and the reply lines.
inline constexpr std::string_view request_line = "streamelements-jwt\n";
inline constexpr std::string_view stored_line = "stored\n";
inline constexpr std::string_view busy_line = "busy\n";
inline constexpr std::string_view unavailable_line = "unavailable\n";
// S3: the JWT bound (CS l.35). S4: the default request deadline, our own constant.
inline constexpr std::size_t jwt_limit = 65536;
inline constexpr int default_request_deadline_ms = 10000;
// S5: the opaque refs of the slot (CS l.23, l.33), declared here for StreamElements.
inline constexpr std::string_view connector_ref = "streamelements";
inline constexpr std::string_view slot_ref = "astro-jwt";

// S5: {installation_ref, StreamElements (tag 05), connector_ref, installation subject,
// slot_ref}. The scope borrows installation_ref. #1306 loads the JWT with the same scope.
[[nodiscard]] CredentialScope streamelements_credential_scope(std::string_view installation_ref);

// S5: stages `jwt` into that scope inside the caller's writer work; the caller commits. Only a
// console invocation that passed S2 holds the ConsoleOperator this requires.
[[nodiscard]] CredentialPutResult stage_streamelements_jwt(const ConsoleOperator &,
                                                           const CredentialRepository &,
                                                           std::string_view installation_ref,
                                                           std::span<const unsigned char> jwt);

// S6: called once per acknowledged write, on the console's thread. #1306 binds it to #374's
// Start with a new credential generation (streamelements_astro_session.hpp).
using GenerationSink = std::function<void()>;

struct Options {
    QString path;                                          // S1: given by composition
    uid_t server_uid = 0;                                  // S2: composition passes geteuid()
    std::string installation_ref;                          // S5
    const CredentialKey *key = nullptr;                    // S5: borrowed; null means no key handle
    int request_deadline_ms = default_request_deadline_ms; // S4
    // S5: stages the audit row inside the work, after the JWT. It throws when it cannot.
    std::function<void(const SqliteWorkSession &, bool replaced)> audit = {};
};

// S1-S7. Construct, use and destroy on the writer's owner thread.
class Console final : public QObject {
  public:
    Console(SqliteWriter &, Options, GenerationSink);
    ~Console() override;
    Console(const Console &) = delete;
    Console &operator=(const Console &) = delete;
    // S1: false when the folder is not owner-only or the socket cannot listen.
    bool listen();
    // S4: whether an invocation is live.
    [[nodiscard]] bool invocation_live() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// S8: reads the JWT line from `input_fd`, connects to `path`, writes the reply to `out` once
// and answers the exit status. Blocking; runs outside the server's Qt thread.
int run_client(const QString &path, int input_fd, std::ostream &out);

} // namespace subathon::server::streamelements_console
