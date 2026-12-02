// SPDX-License-Identifier: GPL-3.0-or-later
// STORAGE-025 tests stage: inert definitions of the private hooks in
// server/src/sqlite_guard_observation.hpp, linked into these test targets only.
// They keep main's behaviour (no observation, no floor). The implementation
// defines both in subathon_sqlite_writer and removes this file.
#include "sqlite_guard_observation.hpp"

namespace subathon::server::detail {
void GuardObservationAccess::observe(Observer) {}
void SqliteFloorAccess::set(std::optional<SqliteVersion>) {}
} // namespace subathon::server::detail
