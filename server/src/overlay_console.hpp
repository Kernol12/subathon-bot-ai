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

// The one text of a link: these parts in order. Shared with the HTTP reply (#1649).
std::array<std::string_view, 3> link_parts(std::string_view origin, Projection,
                                           std::string_view token);
// Whether links may carry this origin. An empty one is refused.
bool valid_origin(std::string_view);

inline constexpr auto socket_name = "overlay.sock";
int run_client(const QString &, Projection);
} // namespace subathon::server::overlay
