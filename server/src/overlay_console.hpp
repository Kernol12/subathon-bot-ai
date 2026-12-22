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
    Console(QString, uid_t, std::string, Issue) {}
    bool listen() { return false; }
};
} // namespace subathon::server::overlay
