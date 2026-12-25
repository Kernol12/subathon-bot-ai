// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/rule_simulator.hpp>
#include <subathon/server/server_file_configuration.hpp>

namespace subathon::server::program::setup {
// One root and one turn. The file permits only fixed deltas, so no children are generated.
inline constexpr rule_simulator::Limits trial_limits{
    1, 8 * 1024 * 1024, 65536, {{UINT32_MAX, UINT32_MAX}, 1, 1, 8 * 1024 * 1024}, {}, {}};

api_negotiation::Reply trial(const ServerFileConfiguration &, std::uint32_t bits,
                             const rule_simulator::Limits & = trial_limits);

// The same run with the decision and the effects of each rule (http-api-setup-rules-v1.md §5).
api_negotiation::Reply try_rules(const ServerFileConfiguration &, std::uint32_t bits,
                                 const rule_simulator::Limits & = trial_limits);
} // namespace subathon::server::program::setup
