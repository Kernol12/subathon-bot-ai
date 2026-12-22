// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "overlay_grants.hpp"
#include <sys/types.h>

namespace subathon::server::overlay {
// One owner-thread listener. Destruction invalidates every pending sink.
// Empty origin refuses issuance. The issuer delivers only after settlement.
class Console final {
  public:
    using Issue = std::function<void(Projection, Deliver)>;
    Console(QString, uid_t, std::string, Issue);
    ~Console();
    bool listen();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

inline constexpr auto socket_name = "overlay.sock";
int run_client(const QString &, Projection);
} // namespace subathon::server::overlay
