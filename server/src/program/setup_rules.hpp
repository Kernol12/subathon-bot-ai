// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1729: the owner reads the rules in force (docs/contracts/http-api-setup-rules-v1.md).
#include <string_view>
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/server_file_configuration.hpp>

namespace subathon::server::program::setup_rules {
inline constexpr std::string_view capability = "api.setup-rules.v1";
inline constexpr std::string_view target = "/api/v1/setup/rules";

// The reply of §2 for the settings in force, or the 503 of §3 for a body over 65,536 bytes.
api_negotiation::Reply reply(const ServerFileConfiguration &file);
} // namespace subathon::server::program::setup_rules
