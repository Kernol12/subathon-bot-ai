// SPDX-License-Identifier: GPL-3.0-or-later
// #560 phase T stub (fail closed): the reference.v1 negotiate processor. Phase C implements
// reference-http-v1 §1-§2; until then every request gets the empty status-0 reply, which the
// host writes as a close without output.
#include <subathon/server/reference_http.hpp>

namespace subathon::server::reference_http {

api_negotiation::Reply negotiate(const Profile &, const api_negotiation::Request &) { return {}; }

} // namespace subathon::server::reference_http
