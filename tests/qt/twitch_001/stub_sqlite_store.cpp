// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-001 tests stage only (PR4, C333-ADAPTER): a fail-closed SqliteGrantStore, linked into
// the sqlite-store test target and never into a production target. It admits no writer unit and
// touches no port: stage answers {writer_terminal, no decision} and load answers
// writer_terminal (advisor 333.35). Rows whose expected value is writer_terminal therefore first
// make a committed call through the same adapter. The implementation stage deletes this file.
#include <subathon/server/detail/twitch_sqlite_grant_store.hpp>

namespace subathon::server::twitch {
struct SqliteGrantStore::State {};
SqliteGrantStore::SqliteGrantStore(SqliteWriter &, const CredentialKey &, std::string, std::string,
                                   AuthorityPort &)
    : state_(std::make_unique<State>()) {}
SqliteGrantStore::~SqliteGrantStore() = default;
StageOutcome SqliteGrantStore::stage(std::span<const SlotGuard>, std::span<const SlotWrite>,
                                     const std::optional<UnitAuthority> &) {
    return {StageResult::writer_terminal, std::nullopt};
}
LoadResult SqliteGrantStore::load(std::span<const Slot>) { return LoadFailure::writer_terminal; }
} // namespace subathon::server::twitch
