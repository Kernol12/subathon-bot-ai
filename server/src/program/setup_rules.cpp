// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_rules.hpp"

#include "public_reply.hpp"

namespace subathon::server::program::setup_rules {
api_negotiation::Reply reply(const ServerFileConfiguration &) {
    return public_reply::failure(503, "unavailable");
}
} // namespace subathon::server::program::setup_rules
