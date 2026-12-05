// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Internal test seam (advisor 333.29, P1): the #270-backed GrantStore classifies each writer
// completion by the normative table "Writer outcomes" of
// docs/contracts/twitch-authorization-state-v1.md §3 (r11). Not a consumer interface.
#include <optional>
#include <subathon/server/sqlite_writer.hpp>
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::twitch::detail {
// The logical result of a unit that completed committed/none.
enum class UnitLogical : std::uint8_t { committed, stale, denied };

struct StoreOutcome {
    StageResult stage{StageResult::writer_terminal};
    // nullopt: a load returns its records.
    std::optional<LoadFailure> load;
    // The service enters store-unavailable until restart.
    bool store_unavailable{true};
};

[[nodiscard]] StoreOutcome classify_completion(const SqliteWorkResult &completion,
                                               UnitLogical logical) noexcept;
// An admission refusal, where the writer runs no completion: C333-ADM and C333-FENCE (busy as
// queue_full; every unnamed value writer_terminal).
[[nodiscard]] StoreOutcome classify_admission_refusal(StorageError refusal) noexcept;
} // namespace subathon::server::twitch::detail
