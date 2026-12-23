// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_trial.hpp"

namespace subathon::server::program::setup {
api_negotiation::Reply trial(const ServerFileConfiguration &, std::uint32_t,
                             const rule_simulator::Limits &) {
    return {};
}
} // namespace subathon::server::program::setup
