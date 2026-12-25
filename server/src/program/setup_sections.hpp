// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1682, sqlite-setup-sections-v1.md §4: the saved setup sections on the caller's active session.
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_writer.hpp>

#include <QByteArray>
#include <cstdint>
#include <memory>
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

// The revision of the newest saved timer if it is the one in force in `current`, 0 if the timer was
// never saved. nullopt: as above, or another timer is in force. Read only.
[[nodiscard]] std::optional<std::int64_t> revision_in_force(const SqliteWorkSession &session,
                                                            const std::string &installation,
                                                            const ServerFileConfiguration &current);

// #1678, http-api-setup-time-v1.md §§3–4: a save by an owner that the caller has checked.
struct TimerChange {
    ServerFileTimer timer; // its timer_ref is not read, because the server's own is stored
    std::int64_t expected_revision{0};
    std::string account_ref;
    std::optional<std::int64_t> utc_ms; // absent: there is no current time
};
enum class TimerSave { unavailable, conflict, staged };

// Steps 3 to 5 of the contract, then one row with revision expected_revision + 1. Only with
// `staged` it sets `next`, the settings with that timer, for Program::publish in the completion of
// this unit. Otherwise it wrote nothing. SqliteWorkFailure propagates.
[[nodiscard]] TimerSave save_timer(const SqliteWorkSession &session,
                                   const std::string &installation,
                                   const ServerFileConfiguration &current,
                                   const TimerChange &change,
                                   std::unique_ptr<const ServerFileConfiguration> &next);

} // namespace subathon::server::program
