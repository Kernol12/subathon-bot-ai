// SPDX-License-Identifier: GPL-3.0-or-later
#include "provider_status.hpp"
#include "intake.hpp"

namespace subathon::server::program {
// Inert until the tests commit has its recorded run.
provider::Snapshot ProviderConsoles::providers() const { return {}; }
api_negotiation::Reply provider::project(const ServerFileConfiguration &, const Snapshot &) {
    return {};
}
} // namespace subathon::server::program
