// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1834: the owner reads the milestones of the next Start and saves one change
// (docs/contracts/http-api-setup-milestones-v1.md). An own dispatcher beside the one of the time
// settings, with the same ports; the composition gives the route numbers.
#include "setup_time.hpp"

namespace subathon::server::program::setup_milestones {
inline constexpr std::string_view capability = "api.setup-milestones.v1";
inline constexpr std::string_view target = "/api/v1/setup/milestones";
inline constexpr std::string_view save_target = "/api/v1/setup/milestones/save";

// The closed body of the save (§3), checked before the credentials. Keeps nothing of it.
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte> body) noexcept;

struct Routes {
    std::uint32_t read, save;
};

class Dispatcher final {
  public:
    Dispatcher(Routes routes, setup_time::Ports ports)
        : routes_(routes), ports_(std::move(ports)) {}
    // Whether `view` is a command of these routes.
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: one writer unit, whose completion finishes with the reply. Only a save
    // writes, and its completion puts it in force first.
    void execute(api_host::CommandHandle handle, api_host::CommandView view);

  private:
    struct Operation;
    // Inside the unit, for the current owner only. A read stages nothing and is never `conflict`.
    RulesSave run(Operation &op, SqliteWorkContext &context, const SqliteWorkSession &session,
                  const std::string &owner) const;
    Routes routes_;
    setup_time::Ports ports_;
};
} // namespace subathon::server::program::setup_milestones
