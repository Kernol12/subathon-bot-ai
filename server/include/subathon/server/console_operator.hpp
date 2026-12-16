// SPDX-License-Identifier: GPL-3.0-or-later
// The typed console-operator authority (#1375; advisor 1375.2 Q1). One value stands for one
// console invocation whose peer passed the IE C2 entitlement: its SO_PEERCRED uid equals the
// server's effective uid (docs/contracts/identity-enrollment-v1.md §8). Operations that a
// console may perform take it as a required parameter.
#pragma once

namespace subathon::server {

// Each console adapter specializes this template in its own source file, after its C2 uid
// check; nothing else constructs a ConsoleOperator.
template <class Adapter> struct ConsoleOperatorMint;

// Minted by a console adapter for one invocation and ended with it. It is move-only and is
// never built from an account, a client flag or a request payload.
class ConsoleOperator final {
  public:
    ConsoleOperator(ConsoleOperator &&) noexcept = default;
    ConsoleOperator &operator=(ConsoleOperator &&) noexcept = default;
    ConsoleOperator(const ConsoleOperator &) = delete;
    ConsoleOperator &operator=(const ConsoleOperator &) = delete;
    ~ConsoleOperator() = default;

  private:
    ConsoleOperator() = default;
    template <class Adapter> friend struct ConsoleOperatorMint;
};

} // namespace subathon::server
