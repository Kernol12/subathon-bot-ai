// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1729, #1730, #1760, #1761: the owner reads the rules in force, tries them with a number of Bits,
// also after one change that is not saved, and saves one change
// (docs/contracts/http-api-setup-rules-v1.md). An own dispatcher beside the one of the time
// settings; the composition gives the route numbers.
#include "milestone_read.hpp"
#include "overlay_grants.hpp"
#include "protected_post.hpp"
#include "setup_sections.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <subathon/server/api_host.hpp>

namespace subathon::server::program::setup_rules {
inline constexpr std::string_view capability = "api.setup-rules.v1";
inline constexpr std::string_view target = "/api/v1/setup/rules";
inline constexpr std::string_view try_target = "/api/v1/setup/rules/try";
inline constexpr std::string_view draft_target = "/api/v1/setup/rules/draft";
inline constexpr std::string_view save_target = "/api/v1/setup/rules/save";

// The reply of §2 for the settings in force, or the 503 of §3 for a body over 65,536 bytes.
api_negotiation::Reply reply(const ServerFileConfiguration &file);

struct Routes {
    std::uint32_t read, dry_run, draft, save;
};

struct Ports {
    std::string installation;
    // The settings in force at the moment of the call, never kept beyond it. On Qt.
    std::function<const ServerFileConfiguration *()> configuration;
    // As in setup_time.hpp: puts a committed save in force, and the time of a save.
    std::function<void(const SqliteWorkResult &, std::unique_ptr<const ServerFileConfiguration>)>
        publish;
    overlay::Clock utc;
    std::function<bool()> current; // the pinned policy, on Qt
    // Inside the unit: pin, session and owner, as in setup_time.hpp.
    std::function<milestone::Access(SqliteWorkContext &, const SqliteWorkSession &,
                                    const SessionLookupRequest &, const milestone::Permission &)>
        owner;
    // Reads the closed body of a dry run, the one of the setup trial.
    std::optional<auth_body::BodyCause> (*bits)(std::span<const std::byte>,
                                                std::uint32_t &) noexcept;
};

class Dispatcher final {
  public:
    Dispatcher(Routes routes, Ports ports) : routes_(routes), ports_(std::move(ports)) {}
    // Whether `view` is a command of these routes.
    bool handles(api_host::CommandView view) const;
    // Qt owner, one command: one writer unit, whose completion finishes with the reply. Only a save
    // writes, and its completion puts it in force first. A dry run simulates in the completion,
    // never in the unit. For a draft the unit builds the changed settings, which the command owns
    // from then on.
    void execute(api_host::CommandHandle handle, api_host::CommandView view);

  private:
    struct Operation;
    // Inside the unit, for the current owner only: a draft from step 3 of §6.4 on, or a save.
    milestone::Access change(Operation &op, SqliteWorkContext &context,
                             const SqliteWorkSession &session, const std::string &author,
                             const ServerFileConfiguration &file) const;
    // Steps 4 to 11 of §6.4, for both.
    RulesSave check(Operation &op, const SqliteWorkSession &session, const std::string &author,
                    const ServerFileConfiguration &file) const;
    Routes routes_;
    Ports ports_;
};
} // namespace subathon::server::program::setup_rules
