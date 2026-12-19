// SPDX-License-Identifier: GPL-3.0-or-later
// #560 phase T stub (fail closed): the snapshot encoder and the completion-to-reply mapping.
// Phase C implements reference-http-v1 §2 and §4 phase 6; until then both give the empty
// status-0 reply (a close without output), never a 200.
#include <subathon/server/reference_http.hpp>

namespace subathon::server::reference_http {

api_negotiation::Reply encode_snapshot(const ReferenceSnapshot &) { return {}; }
std::optional<api_negotiation::Reply> snapshot_reply(const SnapshotReadCompletion &) {
    return api_negotiation::Reply{};
}

} // namespace subathon::server::reference_http
