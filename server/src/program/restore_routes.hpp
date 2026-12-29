// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1877: the owner's review and Continue of a restored copy that waits
// (docs/contracts/http-api-restore-v1.md). Only the restricted profile of host.cpp serves them.
#include "auth_json_scan.hpp"
#include "restore_review.hpp"

#include <functional>
#include <span>
#include <string_view>
#include <subathon/server/api_host.hpp>

namespace subathon::server::program::restore_routes {
inline constexpr std::string_view capability = "api.restore-review.v1";
inline constexpr std::string_view review_target = "/api/v1/restore/review";
inline constexpr std::string_view continue_target = "/api/v1/restore/continue";
// The commands of the restricted profile: its one GET, then its two POSTs.
inline constexpr std::uint32_t review_index = 0, continue_index = 1, logout_index = 2;

// The closed body of Continue, checked before the credentials. Keeps nothing of it.
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte> body) noexcept;

class Dispatcher final {
  public:
    // `restart` runs after each Continue that is decided or whose commit is unknown, before the
    // reply exists and also when the client has gone.
    Dispatcher(restore_review::Ports ports, std::function<void()> restart)
        : ports_(std::move(ports)), restart_(std::move(restart)) {}
    // Qt owner, one command. It forwards no unit: restore_review runs its own work, which a queued
    // unit would refuse.
    void execute(api_host::CommandHandle handle, api_host::CommandView view);
    // From the first `restart` on. Until the server stops, no command may change the store then.
    bool ended() const { return ended_; }

  private:
    restore_review::Ports ports_;
    std::function<void()> restart_;
    bool ended_ = false;
    bool lost_ = false; // After an unknown commit nothing more runs on this writer.
};
} // namespace subathon::server::program::restore_routes
