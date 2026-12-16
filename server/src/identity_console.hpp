// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): the server-console adapter and its CLI client mode,
// docs/contracts/identity-enrollment-v1.md §8 (C1-C8). #1306 composes the listener into the
// server program and exposes the client mode. Server-private, library
// subathon_identity_enrollment.
#pragma once
#include "identity_enrollment.hpp"

#include <QObject>
#include <QString>
#include <memory>
#include <ostream>
#include <sys/types.h>

namespace subathon::server::identity {

// C7: the exact output lines.
inline constexpr std::string_view request_line = "issue-setup-code\n";
inline constexpr std::string_view busy_line = "busy\n";
inline constexpr std::string_view unavailable_line = "unavailable\n";
inline constexpr std::string_view owner_exists_line = "owner exists\n";

struct ConsoleOptions {
    QString path;         // C1: the socket path, given by composition
    uid_t server_uid = 0; // C2: the server's effective uid (composition passes geteuid())
};

// C1-C7: listens on an owner-only local socket and serves one `issue-setup-code` request per
// connection, one live invocation at a time, on the Qt thread of the host. Refusals before
// admission answer one refusal line; an admitted original that ends without output closes the
// connection with nothing written (IE C09).
class ConsoleAdapter final : public QObject {
  public:
    ConsoleAdapter(auth::AuthHost &, SetupIssuer &, ConsoleOptions);
    ~ConsoleAdapter() override;
    ConsoleAdapter(const ConsoleAdapter &) = delete;
    ConsoleAdapter &operator=(const ConsoleAdapter &) = delete;
    // C1: false when the socket cannot be made owner-only or cannot listen.
    bool listen();
    // Whether an invocation is live (C4).
    bool invocation_live() const noexcept;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// C8: the CLI client mode. Connects to `path`, sends the request line, writes the reply to
// `out` once and answers the exit status: 0 on a setup code, 1 otherwise. It reads no
// password, does no crypto and writes no file. Blocking; runs outside the server's Qt thread.
int run_console_client(const QString &path, std::ostream &out);

} // namespace subathon::server::identity
