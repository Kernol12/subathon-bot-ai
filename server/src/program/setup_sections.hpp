// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1682, sqlite-setup-sections-v1.md §4: the saved setup sections on the caller's active session.
#include <subathon/server/sqlite_writer.hpp>

#include <QByteArray>
#include <cstdint>
#include <optional>
#include <string>

namespace subathon::server::program {

struct SavedTimer {
    std::int64_t revision{0}; // 0: the timer was never saved, and the document is empty
    QByteArray document;      // the exact stored UTF-8 bytes, not yet decoded
};

// The newest saved timer of the bound installation. nullopt: the store is not served, because it
// is not exactly v35, belongs to another installation, names an unknown section or holds a
// damaged newest row. Older rows are never read. Read only. SqliteWorkFailure propagates.
[[nodiscard]] std::optional<SavedTimer> read_saved_timer(const SqliteWorkSession &session,
                                                         const std::string &installation);

} // namespace subathon::server::program
