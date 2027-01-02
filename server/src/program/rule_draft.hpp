// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1760, #1761: one change of the rules (docs/contracts/http-api-setup-rules-v1.md §§6–7): its
// body, the settings with the change, and the owner's rights for its credit. Nothing here stores
// anything.
#include "auth_json_scan.hpp"

#include <QByteArray>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <subathon/server/server_file_configuration.hpp>
#include <subathon/server/sqlite_writer.hpp>
#include <variant>

namespace subathon::server::program::rule_draft {
enum class Kind { insert, replace, remove, move };

struct Request {
    std::uint32_t bits{0}; // only of a trial
    std::string configuration_ref;
    Kind kind{Kind::remove};
    std::size_t index{0}, to{0};       // `to` only with a move
    std::string definition;            // only with insert and replace, not yet read
    std::int64_t expected_revision{0}; // only of a save
    bool live{false};                  // for the running event
};
// The closed body of §6.1, or of §7.1 for a save. The checks run before the credentials and keep
// nothing. The id of a save is checked and dropped.
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte> body) noexcept;
std::optional<auth_body::BodyCause> check_save_body(std::span<const std::byte> body) noexcept;
std::optional<auth_body::BodyCause> decode(std::span<const std::byte> body, bool saves,
                                           Request &out);

// The first problem of a change (§6.3). It holds no text of the request.
struct Refusal {
    std::string code, place, detail{};
};
struct Candidate {
    ServerFileConfiguration settings;
    std::string version_ref; // empty for a removal
    QByteArray section;      // the exact bytes of the changed `rules` value, for a save
};
// Steps 4 to 10 of §6.4 on the settings in force, with the revision of the saved rules.
std::variant<Candidate, Refusal> build(const ServerFileConfiguration &current,
                                       const Request &request, std::int64_t revision);

// Step 11: the first credit of rules.definitions[index] that `author` may not use or delegate
// now. No refusal: every right is there. False: the rights are not readable. Read only.
// SqliteWorkFailure propagates.
bool check_rights(const SqliteWorkSession &session, const std::string &installation,
                  const std::string &author, const Candidate &candidate, std::size_t index,
                  std::optional<Refusal> &missing);
} // namespace subathon::server::program::rule_draft
