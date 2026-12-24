// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1573 (http-api-twitch-setup-v1 §2, twitch-authorization-state-v1 §3): the owner check of a
// Twitch management command. Only the current enrolled owner is permitted until #961. Every
// refusal and every unreadable fact is an empty answer. No answer or reference is logged.
#include <QObject>
#include <memory>
#include <subathon/server/session_resolution.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::program {
class ManagementAuthority final : public twitch::AuthorityPort {
  public:
    // Made on the writer's thread. Both arguments outlive this object, and the clock is
    // sampled on that thread only.
    ManagementAuthority(SqliteWriter &writer, CurrentSessionClock &clock);
    // Authorization thread: the same check in one blocking read-only unit of its own.
    std::optional<twitch::ManagementDecision> current(const twitch::SessionBinding &,
                                                      twitch::Operation,
                                                      std::optional<twitch::GrantRole>,
                                                      bool require_fresh) override;
    // Writer thread, inside the store's unit: resolves exactly the binding's session.
    std::optional<twitch::ManagementDecision>
    in_unit(const SqliteWorkSession &, const twitch::SessionBinding &, twitch::Operation,
            std::optional<twitch::GrantRole>, bool require_fresh) override;

  private:
    SqliteWriter &writer_;
    CurrentSessionClock &clock_;
    // Queued calls on it run on the writer's thread, and none once this object is gone.
    std::unique_ptr<QObject> owner_context_ = std::make_unique<QObject>();
};
} // namespace subathon::server::program
