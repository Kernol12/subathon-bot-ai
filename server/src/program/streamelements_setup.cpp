// SPDX-License-Identifier: GPL-3.0-or-later
#include "streamelements_setup.hpp"

#include "public_reply.hpp"
#include <sodium.h>

// Tests stage of #1652: every call answers unavailable.
namespace subathon::server::program::streamelements_setup {
Request::~Request() { sodium_memzero(token.data(), token.size()); }

Checked decode(std::span<const std::byte>, Request &) noexcept {
    return auth_body::BodyCause::invalid_primitive;
}
Checked check(std::span<const std::byte> body) noexcept {
    Request request;
    return decode(body, request);
}
api_negotiation::Reply project(const State &) { return public_reply::failure(503, "unavailable"); }
Outcome enter(bool, const SqliteWorkSession &, const SessionLookupRequest &, CurrentSessionClock &,
              const Ports &, const Request &) {
    return {};
}
} // namespace subathon::server::program::streamelements_setup
