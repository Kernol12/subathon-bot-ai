// SPDX-License-Identifier: GPL-3.0-or-later
// #832 T1 tests stage only (advisor 832.57, 832.61): fail-closed definitions of the C3
// declarations that 2bf5263b leaves undefined, linked only into the opt-in
// server_announcement_service_t1 target and never into a production target. Nothing here
// implements specified behaviour: Cancel and Resume reply `unavailable` at once without using
// the port, a read is Unavailable, a preview is `unavailable`, and recovery, the fenced owner
// operations and the recovered-Hold restart do nothing. The implementation stage deletes this
// file (precedent: tests/qt/twitch_001/stub.cpp, removed by implementation commit 3d54db91).
#include "event_announcement_service.hpp"

namespace subathon::server::event_announcement_owner {

void Producer::restart(std::string_view, std::span<const RetainedAnnouncement>,
                       std::optional<std::string>) {}

ManagementPreview AnnouncementManagement::preview_cancel(std::string_view,
                                                         CancelStuckEventAnnouncement,
                                                         CheckedManagementTurn) const {
    return {CheckedManagementOutcome::unavailable, std::nullopt};
}

ManagementPreview AnnouncementManagement::preview_resume(std::string_view,
                                                         ResumeEventAnnouncementQueue,
                                                         CheckedManagementTurn) const {
    return {CheckedManagementOutcome::unavailable, std::nullopt};
}

AnnouncementService::AnnouncementService(Producer &, AnnouncementManagement &, AnnouncementStore &,
                                         RetainedArrivals &) {}

void AnnouncementService::cancel(std::string, std::string, CancelStuckEventAnnouncement,
                                 std::function<DurableManagementTurn()>,
                                 std::function<void(DurableManagementResult)> reply) {
    reply({DurableManagementOutcome::unavailable, std::nullopt});
}

void AnnouncementService::resume(std::string, std::string, ResumeEventAnnouncementQueue,
                                 std::function<DurableManagementTurn()>,
                                 std::function<void(DurableManagementResult)> reply) {
    reply({DurableManagementOutcome::unavailable, std::nullopt});
}

ObservedAnnouncementManagement AnnouncementService::read(CommandAuthority) const {
    return {{}, EventAnnouncementUnavailable{}};
}

void AnnouncementService::recover(std::string) {}
void AnnouncementService::admit(std::span<const Admission>) {}
void AnnouncementService::advance_and_capture(OwnerTurn) {}
void AnnouncementService::restart(std::string_view, std::span<const RetainedAnnouncement>) {}
void AnnouncementService::resolve(const EventAnnouncementAction &, RecoveryDisposition) {}

} // namespace subathon::server::event_announcement_owner
