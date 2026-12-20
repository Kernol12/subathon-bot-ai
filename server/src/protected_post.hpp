// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1463: protected POST routes with a bounded body on the shipping Drogon transport. A POST
// route is a #560 command route (api_host::RouteId::protected_route) whose request carries a
// JSON body: the transport applies reference-http-v1 §4 phases 1-3, then the route's phase-4
// body check on the IO owner before the account guard (http-api-login-v1 l.32-34), then the
// #264 access step on the Qt policy owner, and submits the command with the body to the Host.
// The transport echoes an admitted X-Subathon-Correlation-Id on these routes (RH l.94-99,
// http-api-v1 l.101). Private header.
#include "auth_json_scan.hpp"
#include "protected_commands.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <subathon/server/protected_route.hpp>
#include <vector>

namespace subathon::server::auth_routes {
class AuthBridge;
} // namespace subathon::server::auth_routes

namespace subathon::server::protected_post {

// A route's phase-4 body check over the borrowed body, run on the IO owner before the guard:
// nullopt accepts, a cause refuses (invalid_encoding, invalid_json, invalid_primitive → 400,
// resource_limit → 413). Null: the route's handler checks the body itself.
using BodyCheck = std::optional<auth_body::BodyCause> (*)(std::span<const std::byte>) noexcept;

// One composed protected POST route answered by a Host command.
struct PostRoute {
    std::string target;
    bool require_fresh = false;
    BodyCheck check = nullptr;
};

struct Composition {
    // The #264/#560 composition; its routes and command routes stay as they are.
    protected_commands::Composition base;
    // Command routes after `base.commands`, each `POST` with a body of at most 4096 bytes:
    // `posts[i]` is protected_route::Command::route `base.commands.size() + i`.
    std::vector<PostRoute> posts;
    // Optional: the #1280 AUTH routes after the POST routes (auth_routes.hpp).
    std::shared_ptr<auth_routes::AuthBridge> auth{};
};

// The POST form of the Host's opaque protected_route command input: the access step's command
// and the request body. decode_input accepts exactly the bytes encode_input produces and
// returns nullopt for anything else. Any thread.
struct Input {
    protected_route::Command command;
    std::vector<std::byte> body;
};
std::vector<std::byte> encode_input(const protected_route::Command &,
                                    std::span<const std::byte> body);
std::optional<Input> decode_input(std::span<const std::byte>);

// The shipping transport with synchronous, command and POST routes (and AUTH routes when
// `auth` is set). invalid_options as the #560 and #1280 factories, and for an empty POST target.
api_host::Result<std::unique_ptr<api_host::Transport>>
    make_drogon_transport(api_host::DrogonOptions, api_host::ListenersObserver, Composition);

namespace detail {
// How the transport forms a POST command's Host input (production: encode_input).
using EncodeInput = std::vector<std::byte> (*)(const protected_route::Command &,
                                               std::span<const std::byte>);
// Defined with the transport (api_host_drogon.cpp); make_drogon_transport's second step. Appends
// `posts` as POST command routes after the command routes and before any AUTH routes of
// `transport`, which the #560 or #1280 factory built and which has not started. false: not
// such a transport; nothing changes.
bool add_posts(api_host::Transport &transport, std::vector<PostRoute> posts, EncodeInput encode);
} // namespace detail

} // namespace subathon::server::protected_post
