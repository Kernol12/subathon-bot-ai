// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245) tests commit: declarations only. The adapter never listens and the client
// prints nothing until the code commit implements identity-enrollment-v1.md §8.
#include "identity_console.hpp"

namespace subathon::server::identity {
struct ConsoleAdapter::Impl {};
ConsoleAdapter::ConsoleAdapter(auth::AuthHost &, SetupIssuer &, ConsoleOptions)
    : impl_(std::make_unique<Impl>()) {}
ConsoleAdapter::~ConsoleAdapter() = default;
bool ConsoleAdapter::listen() { return false; }
bool ConsoleAdapter::invocation_live() const noexcept { return false; }
int run_console_client(const QString &, std::ostream &) { return 1; }
} // namespace subathon::server::identity
