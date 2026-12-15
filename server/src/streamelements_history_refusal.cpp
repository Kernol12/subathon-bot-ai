// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-004 (#374): stub for the tests commit; it does not refuse yet.
#include <subathon/server/streamelements_history_refusal.hpp>

namespace subathon::server::streamelements_history {
namespace intake = connector_intake;

intake::CutResult HistoryRefusal::observe_cut(const intake::CutRequest &request) {
    return intake::CutObservation{request, {}, intake::Endpoint::inclusive};
}

std::variant<intake::Page, intake::HistoryFailure>
HistoryRefusal::fetch_page(const intake::HistoryRequest &request) {
    return intake::Page{request, {}, std::nullopt, std::nullopt};
}
} // namespace subathon::server::streamelements_history
