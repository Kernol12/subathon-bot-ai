// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1682 and #1774, sqlite-setup-sections-v1.md §4: the saved setup sections `timer` and `rules` on
// the caller's active session.
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_writer.hpp>

#include <QByteArray>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace subathon::server::program {

struct SavedSection {
    std::int64_t revision{0}; // 0: the section was never saved, and the document is empty
    QByteArray document;      // the exact stored UTF-8 bytes, not yet decoded
};
struct SavedSections {
    SavedSection timer, rules;
};

// The newest saved sections of the bound installation. nullopt: the store is not served, because
// it is not exactly v35, belongs to another installation, names an unknown section or holds a
// damaged newest row. Older rows are never read. Read only. SqliteWorkFailure propagates.
[[nodiscard]] std::optional<SavedSections> read_saved_sections(const SqliteWorkSession &session,
                                                               const std::string &installation);

// The revisions of the newest saved sections if they are the ones in force in `current`, each 0 if
// it was never saved. nullopt: as above, or another section is in force. Read only.
struct SavedRevisions {
    std::int64_t timer{0}, rules{0};
};
[[nodiscard]] std::optional<SavedRevisions>
revisions_in_force(const SqliteWorkSession &session, const std::string &installation,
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
