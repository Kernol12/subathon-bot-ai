// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// TWITCH-001 (#333) clarification C333-ADAPTER (advisors 333.35, 333.36): the #270-backed
// GrantStore of docs/contracts/twitch-authorization-state-v1.md §3 (units, loads, authority,
// writer outcomes) and docs/contracts/twitch-authorization-clarifications-v1.md (C333-STAGE,
// C333-WB, C333-ADM, C333-ORDER, C333-AEAD, C333-PUT). The host composes it with Authorization;
// it is not a consumer interface. #963 (corrections C1-C3) adds stage_management and the durable
// audit relation of docs/contracts/twitch-management-audit-v1.md.
#include <memory>
#include <string>
#include <subathon/server/credential_storage.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::twitch {
// Slot scopes: {installation_ref, twitch, connector_ref, InstallationSubject, slot} with the
// records contract's slot names. Construct and destroy on the writer's owner thread. stage()
// and load() are called on the authorization thread (any thread but that owner): each marshals
// one unit to the owner, admits it with enqueue_work and blocks until its completion while the
// owner's event loop runs. A call on the owner thread admits no unit and returns
// writer_terminal. If the queued call or the unit's completion is destroyed without running, or
// either throws, the blocked call returns writer_terminal (loads: writer_terminal) instead of
// waiting forever. While the owner's event loop is not running and the queued call still exists,
// the blocked call keeps waiting, so the host must keep that loop running until every blocked
// call has returned (shutdown order: G-2 composition). An unnamed slot or an empty write value
// is refused before any unit with writer_terminal (loads: writer_terminal); being a caller
// error, this takes precedence over the in-unit stale and denied results. The writer, key and
// authority port outlive this object.
class SqliteGrantStore final : public GrantStore {
  public:
    SqliteGrantStore(SqliteWriter &writer, const CredentialKey &key, std::string installation_ref,
                     std::string connector_ref, AuthorityPort &authority);
    ~SqliteGrantStore() override;
    SqliteGrantStore(const SqliteGrantStore &) = delete;
    SqliteGrantStore &operator=(const SqliteGrantStore &) = delete;

    StageOutcome stage(std::span<const SlotGuard> guards, std::span<const SlotWrite> writes,
                       const std::optional<UnitAuthority> &authority) override;
    LoadResult load(std::span<const Slot> slots) override;
    // #963 C2, C3 (management-audit §4, §5): stage()'s unit for a management context. It checks
    // the audit head first, derives the row from the context and the in-unit decision, and
    // inserts it after the writes, before the commit, scoped by this adapter's installation_ref
    // and connector_ref. A context or scope reference out of shape is refused before any unit
    // with writer_terminal, as an unnamed slot is.
    StageOutcome stage_management(std::span<const SlotGuard> guards,
                                  std::span<const SlotWrite> writes,
                                  const ManagementContext &context) override;

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace subathon::server::twitch
