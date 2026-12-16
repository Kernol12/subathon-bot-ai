// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only inert stub for the intended red run. The implementation stage
// deletes this file and links the production definition instead.
#include "payment_contract_api.hpp"

namespace subathon::server::streamelements_astro {
SupportCapture capture_support(const Attempt &, SourceAuthority, std::string_view) { return {}; }
core::SettlementAdmission settlement_admission(const Attempt &,
                                               const std::optional<SettlementSetting> &) {
    return {};
}
} // namespace subathon::server::streamelements_astro
