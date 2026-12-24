// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1573, #1657 (http-api-twitch-setup-v1): the Twitch setup as Qt knows it, and the two calls that
// the routes make on it. Commands run on the authorization thread and report back to Qt.
#include "auth_json_scan.hpp"
#include <array>
#include <functional>
#include <memory>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::program::twitch_setup {
enum class Kind { application, start, complete };
struct Command {
    Kind kind{};
    bool running{};
    std::optional<twitch::Refusal> refusal{};
};
// Twitch's address of a waiting attempt and the session that may see it. Never copied: every
// holder shares this owner, which wipes the text.
struct Address {
    twitch::SessionBinding session;
    // Read just before the attempt began, so that no reader sees the text longer than it lives.
    std::optional<std::uint64_t> started_ms;
    std::string text;
    Address() = default;
    Address(const Address &) = delete;
    Address &operator=(const Address &) = delete;
    ~Address();
};
// The facts that the authorization thread reported last, and the last accepted command.
struct State {
    std::uint64_t revision{};
    twitch::ApplicationState application{twitch::ApplicationState::unknown};
    twitch::GrantState link{};
    std::optional<twitch::ReauthorizationReason> reason{};
    std::optional<std::string> login{};
    std::optional<Command> command{};
    twitch::AttemptState attempt{};
    std::shared_ptr<const Address> address{};
};
// The decoded requests. Fixed storage behind one owner, so no move leaves a copy behind.
struct Application {
    std::uint64_t expected_revision{};
    std::array<unsigned char, 256> client_id{}, client_secret{};
    std::size_t client_id_size{}, client_secret_size{};
    Application() = default;
    Application(const Application &) = delete;
    Application &operator=(const Application &) = delete;
    ~Application(); // wipes both values
};
struct Start {
    std::uint64_t expected_revision{};
    bool replace_account{};
};
struct Complete {
    std::uint64_t expected_revision{};
    std::array<unsigned char, 2048> address{}; // with a `?`
    std::size_t address_size{};
    Complete() = default;
    Complete(const Complete &) = delete;
    Complete &operator=(const Complete &) = delete;
    ~Complete(); // wipes the address
};
using Request = std::variant<Application, Start, Complete>; // in the order of Kind
// The closed bodies of the POSTs (§3). `check` is the transport's check on its IO owner. The Host
// decodes the same body again on Qt into a new Request.
using Checked = std::optional<auth_body::BodyCause>;
Checked decode(std::span<const std::byte> body, Application &out) noexcept;
Checked decode(std::span<const std::byte> body, Start &out) noexcept;
Checked decode(std::span<const std::byte> body, Complete &out) noexcept;
Checked decode(Kind kind, std::span<const std::byte> body, Request &out) noexcept;
template <class T> Checked check(std::span<const std::byte> body) noexcept {
    T request;
    return decode(body, request);
}
enum class Refused { unavailable, conflict };
// Qt only, and never blocking. Without ports, or while they answer unavailable, every route
// replies 503.
struct Ports {
    // `address` only for the session that began the attempt.
    std::function<std::optional<State>(const twitch::SessionBinding &)> read;
    // Accepts the command and answers the new revision, or changes nothing.
    std::function<std::variant<std::uint64_t, Refused>(twitch::SessionBinding,
                                                       std::shared_ptr<Request>)>
        enter;
};
// The 200 body of the state read (§4) with the configured callback address.
api_negotiation::Reply project(const State &, const std::optional<std::string> &callback);
} // namespace subathon::server::program::twitch_setup
