// SPDX-License-Identifier: GPL-3.0-or-later
#include "twitch_setup.hpp"

#include "public_reply.hpp"
#include <sodium.h>

namespace subathon::server::program::twitch_setup {
Application::~Application() {
    sodium_memzero(client_id.data(), client_id.size());
    sodium_memzero(client_secret.data(), client_secret.size());
}

api_negotiation::Reply project(const State &) { return public_reply::failure(503, "unavailable"); }
} // namespace subathon::server::program::twitch_setup
