// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1652 (http-api-streamelements-setup-v1): the owner enters or replaces the StreamElements token
// from a client. The routes are in host.cpp, the stored record and the revision in consoles.cpp.
#include "auth_json_scan.hpp"
#include "milestone_read.hpp"
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <span>

namespace subathon::server::program::streamelements_setup {
inline constexpr std::string_view capability = "api.streamelements-setup.v1";
inline constexpr std::string_view state_target = "/api/v1/providers/streamelements/setup";
inline constexpr std::string_view token_target = "/api/v1/providers/streamelements/token";
inline constexpr std::string_view check_target = "/api/v1/providers/streamelements/token/check";

// The decoded body. Fixed storage behind one owner, so no move leaves a copy of the token behind.
struct Request {
    std::uint64_t expected_revision{};
    std::array<unsigned char, 2048> token{};
    std::size_t token_size{};
    // Only in a save (§6): the channel ID that the owner confirmed. It is no secret.
    std::array<unsigned char, 256> channel{};
    std::size_t channel_size{};
    std::string_view confirmed() const {
        return {reinterpret_cast<const char *>(channel.data()), channel_size};
    }
    Request() = default;
    Request(const Request &) = delete;
    Request &operator=(const Request &) = delete;
    ~Request(); // wipes the token
};
// The closed body of the POST (§2). `check` is the transport's check on its IO owner. The Host
// decodes the same body again on Qt.
using Checked = std::optional<auth_body::BodyCause>;
Checked decode(std::span<const std::byte> body, Request &out) noexcept;
Checked check(std::span<const std::byte> body) noexcept;

// The closed body of a check (§6): a token to begin one, the ID of the one to read or cancel, or a
// token with its confirmed channel and the revision to begin a save.
struct CheckRequest {
    enum class Kind { begin, read, cancel, save } kind{};
    Request entry; // for begin only its token, for save all of it
    std::array<unsigned char, 32> id{};
};
Checked decode(std::span<const std::byte> body, CheckRequest &out) noexcept;
Checked check_request(std::span<const std::byte> body) noexcept;

enum class Token { none, stored, unreadable, unknown };
struct State {
    bool configured{};
    std::uint64_t revision{1};
    Token token{Token::unknown};
};
// The 200 body of the state read (§4).
api_negotiation::Reply project(const State &);

// The last two only for a save after Start.
enum class Entry {
    unavailable,
    sign_in,
    conflict,
    staged,
    first_after_start,
    different_after_start
};
// Qt only. An empty port, or one that answers unavailable, gives 503.
struct Ports {
    std::function<std::optional<State>()> read;
    // Inside the writer unit of the authorized owner: readiness, revision, then the write with
    // its audit row for `account` at `utc_ms`. A staged new channel sets `next`, the settings for
    // Program::publish.
    std::function<Entry(const SqliteWorkSession &, const Request &, const std::string &account,
                        std::int64_t utc_ms, std::unique_ptr<const ServerFileConfiguration> &next)>
        stage;
    // After the acknowledged commit of a staged write, before its reply.
    std::function<void()> stored;
};
// `entry` counts only with `access` permit.
struct Outcome {
    milestone::Access access{};
    Entry entry{};
};
// The checks of one POST in the order of §2, inside its unit. The caller commits.
Outcome enter(bool pinned, const SqliteWorkSession &, const SessionLookupRequest &,
              CurrentSessionClock &, const Ports &, const Request &);
} // namespace subathon::server::program::streamelements_setup
