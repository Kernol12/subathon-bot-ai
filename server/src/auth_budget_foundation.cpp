// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-012 (#606): the producer step in the transport's IO0 request callback
// (auth_budget.hpp). Its own object file: only a transport that links a bounded-HTTP
// foundation (take_first_read) pulls it from the static auth library.
#include "api_host_auth.hpp"

namespace subathon::server::api_host::auth {
void attach_foundation_first_read(AuthPeer &token, bounded_http::Request &request) noexcept {
    const auto taken = bounded_http::take_first_read(request);
    const auto *r = std::get_if<bounded_http::FirstRead>(&taken);
    // No value (unavailable, wrong_thread, NI): an attach without A, so D stays unknown and
    // a second step on the same token still counts as the second attach.
    AuthHost::attach_first_read(token, r ? FirstRead{r->listener, r->connection, r->sequence,
                                                     r->anchor.nanoseconds,
                                                     r->request_deadline.nanoseconds}
                                         : FirstRead{});
}
} // namespace subathon::server::api_host::auth
