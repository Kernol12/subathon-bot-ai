// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// STREAMELEMENTS-004 (#374): a StreamElements history adapter that refuses every call with
// HistoryFailure::temporarily_unavailable, which connector intake shows as `unavailable`
// (advisor decision 374.2 Q6; no new failure value). Nothing is fetched, replayed or
// reconstructed. The intake profile's adapter is streamelements_intake::History (#1078): it
// issues the first-connect cut and refuses import and catch-up (cut for the MVP, #1303) the
// same way. Its own target, because the intake interface uses Qt types; the Astro session
// (streamelements_astro_session.hpp) stays pure.
#include <subathon/server/connector_intake.hpp>

namespace subathon::server::streamelements_history {
class HistoryRefusal final : public connector_intake::ConnectorHistoryAdapter {
  public:
    connector_intake::CutResult observe_cut(const connector_intake::CutRequest &) override;
    std::variant<connector_intake::Page, connector_intake::HistoryFailure>
    fetch_page(const connector_intake::HistoryRequest &) override;
};
} // namespace subathon::server::streamelements_history
