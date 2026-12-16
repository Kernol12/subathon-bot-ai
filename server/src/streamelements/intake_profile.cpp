// SPDX-License-Identifier: GPL-3.0-or-later
// #1078 tests stage: fail-closed stubs of streamelements_intake_profile.hpp. Every member
// answers a value that no row of the case table expects; the code commit replaces them.
#include <subathon/server/streamelements_intake_profile.hpp>

namespace subathon::server::streamelements_intake {

intake::Scope scope(const QByteArray &, const QByteArray &) { return {}; }

History::History(Registration registration) : registration_(std::move(registration)) {}

intake::CutResult History::observe_cut(const intake::CutRequest &) {
    return intake::HistoryFailure::unknown_capability;
}

std::variant<intake::Page, intake::HistoryFailure>
History::fetch_page(const intake::HistoryRequest &) {
    return intake::HistoryFailure::unknown_capability;
}

intake::LiveProgressResult Live::observe_progress(const intake::LiveProgressRequest &) {
    return intake::HistoryFailure::unknown_capability;
}

std::shared_ptr<const intake::StartupProfile> profile(const Registration &registration,
                                                      History &history, Live &live) {
    return std::make_shared<const intake::StartupProfile>(intake::StartupProfile{
        registration.scope, registration.registry_revision, registration.profile_revision,
        registration.cursor_contract, registration.generation, history, live});
}

intake::Item to_item(const streamelements_astro::Attempt &) { return {}; }

} // namespace subathon::server::streamelements_intake
