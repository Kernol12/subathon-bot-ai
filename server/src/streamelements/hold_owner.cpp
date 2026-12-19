// SPDX-License-Identifier: GPL-3.0-or-later
// #1392 tests-first stub. Refuse every operation without dispatching work.
#include <subathon/server/streamelements_hold_owner.hpp>

namespace subathon::server::streamelements_intake {

ItemCapture bind_capture(DeliveryContext, ItemCapture) { return {}; }

DeliveryOutcome project(HoldCall, connector_intake::IntakeOutcome) {
    return {{StorageError::feature_not_implemented}, std::nullopt};
}

DeliveryAdmission deliver(connector_intake::IntakeOwner &, DeliveryContext, std::string_view,
                          std::uint64_t, const streamelements_astro::AcknowledgedRoute &,
                          streamelements_astro::CoverageJournal &, DeliveryCompletion) {
    return StorageError::feature_not_implemented;
}

} // namespace subathon::server::streamelements_intake
