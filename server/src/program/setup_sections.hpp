// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1682, #1774, #1761, #1834 and #1817, sqlite-setup-sections-v1.md §4: the saved setup sections
// `timer`, `rules`, `milestones` and `streamelements` on the caller's active session.
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_writer.hpp>

#include <QByteArray>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace subathon::server::program {

struct SavedSection {
    std::int64_t revision{0}; // 0: the section was never saved, and the document is empty
    QByteArray document;      // the exact stored UTF-8 bytes, not yet decoded
};
struct SavedSections {
    SavedSection timer, rules, milestones, streamelements;
};

// The newest saved sections of the bound installation. nullopt: the store is not served, because
// it is not exactly v35 or v36, belongs to another installation, names an unknown section or holds
// a damaged newest row. Older rows are never read. Read only. SqliteWorkFailure propagates.
[[nodiscard]] std::optional<SavedSections> read_saved_sections(const SqliteWorkSession &session,
                                                               const std::string &installation);

// The revisions of the newest saved sections if they are the ones in force in `current`, each 0 if
// it was never saved. nullopt: as above, or another section is in force. Read only.
struct SavedRevisions {
    std::int64_t timer{0}, rules{0}, milestones{0}, streamelements{0};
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

// #1761, http-api-setup-rules-v1.md §7, and #1834, http-api-setup-milestones-v1.md §3: one change
// of the rules or of the milestones by an owner that the caller has checked.
struct RulesChange {
    std::string configuration_ref; // of the settings that the owner saw
    std::int64_t expected_revision{0};
    std::string account_ref;
    std::optional<std::int64_t> utc_ms; // absent: there is no current time
};
// The complete new `rules` or `milestones` value and the settings in force that hold exactly these
// bytes.
struct RulesCandidate {
    std::unique_ptr<const ServerFileConfiguration> settings;
    QByteArray document;
};
enum class RulesSave { unavailable, conflict, refused, staged };
// Checks the change for revision expected_revision + 1. Only with `staged` it sets the candidate.
using RulesCheck = std::function<RulesSave(RulesCandidate &)>;

// The state that a trial and a save of a change need, before any check of the change itself (§6.4,
// step 3): a result other than nullopt refuses it. `revision` is that of the saved section.
[[nodiscard]] std::optional<RulesSave> refused_base(const SqliteWorkSession &session,
                                                    const ServerFileConfiguration &current,
                                                    const std::string &configuration_ref,
                                                    std::int64_t expected_revision,
                                                    std::int64_t revision);

// Steps 3 to 6 of the contract. `check` runs once, inside this call and only if the change starts
// from the settings in force. Any result of it other than `staged` is returned and nothing is
// written. `next` as in save_timer. SqliteWorkFailure propagates.
[[nodiscard]] RulesSave save_rules(const SqliteWorkSession &session,
                                   const std::string &installation,
                                   const ServerFileConfiguration &current,
                                   const RulesChange &change, const RulesCheck &check,
                                   std::unique_ptr<const ServerFileConfiguration> &next);
// The same for the milestones (#1834).
[[nodiscard]] RulesSave save_milestones(const SqliteWorkSession &session,
                                        const std::string &installation,
                                        const ServerFileConfiguration &current,
                                        const RulesChange &change, const RulesCheck &check,
                                        std::unique_ptr<const ServerFileConfiguration> &next);

// #1817, http-api-streamelements-setup-v1 §6: the next row that puts a confirmed channel in force,
// and the settings with it. Without settings the newest row, `revision`, has this channel already.
struct ChannelRow {
    std::int64_t revision{0};
    QByteArray document;
    std::unique_ptr<const ServerFileConfiguration> settings;
};
// Only reads. `saved` is the present revision. nullopt: no revision is left or the settings are too
// large.
[[nodiscard]] std::optional<ChannelRow> next_channel(const ServerFileConfiguration &current,
                                                     std::int64_t saved, std::string_view channel);
// Before the first Start only. Writes the row of next_channel for a checked owner.
void append_channel(const SqliteWorkSession &session, const std::string &installation,
                    const ChannelRow &row, const std::string &account_ref, std::int64_t utc_ms);

} // namespace subathon::server::program
