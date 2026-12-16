// SPDX-License-Identifier: GPL-3.0-or-later
// TWITCH-005b (#1348): stubs for the intended red run of the tests commit. Every member fails
// closed; the code commit replaces them.
#include <subathon/server/twitch_intake_profile.hpp>

namespace subathon::server::twitch_intake {

intake::Scope scope(const QByteArray &, const QByteArray &) { return {}; }

History::History(Registration registration) : registration_(std::move(registration)) {}

intake::CutResult History::observe_cut(const intake::CutRequest &) {
    return intake::HistoryFailure::unsupported;
}

std::variant<intake::Page, intake::HistoryFailure>
History::fetch_page(const intake::HistoryRequest &) {
    return intake::HistoryFailure::unsupported;
}

intake::LiveProgressResult Live::observe_progress(const intake::LiveProgressRequest &) {
    return intake::HistoryFailure::unsupported;
}

std::shared_ptr<const intake::StartupProfile> profile(const Registration &, History &, Live &) {
    return nullptr;
}

intake::DisjointnessValidator validator(const Registration &) {
    return [](const intake::Selection &, const intake::Item &) {
        return intake::DisjointnessVerdict::unproved;
    };
}

intake::Item to_item(const twitch_eventsub::Event &) { return {}; }

} // namespace subathon::server::twitch_intake
