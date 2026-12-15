// SPDX-License-Identifier: GPL-3.0-or-later
// STREAMELEMENTS-004 (#374): import and catch-up are cut for the MVP (#1303); every call refuses
// with temporarily_unavailable, shown as `unavailable` (374.2 Q6). Nothing is fetched.
#include <subathon/server/streamelements_history_refusal.hpp>

namespace subathon::server::streamelements_history {
namespace intake = connector_intake;

intake::CutResult HistoryRefusal::observe_cut(const intake::CutRequest &) {
    return intake::HistoryFailure::temporarily_unavailable;
}

std::variant<intake::Page, intake::HistoryFailure>
HistoryRefusal::fetch_page(const intake::HistoryRequest &) {
    return intake::HistoryFailure::temporarily_unavailable;
}
} // namespace subathon::server::streamelements_history
