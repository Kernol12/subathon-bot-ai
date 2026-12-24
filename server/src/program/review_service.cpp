// SPDX-License-Identifier: GPL-3.0-or-later
#include "review_service.hpp"

namespace subathon::server::program::review {
std::string body(const Page &) { return {}; }
Result<Page> Service::list(const SessionLookupRequest &, std::optional<std::uint64_t>) {
    return Failure::inert;
}
Result<credit::Preview> Service::preview(const SessionLookupRequest &, credit::Selector,
                                         credit::Intent) {
    return Failure::inert;
}
void Service::decide(const Decide &, std::function<void(Result<Decided>)> done) {
    if (done)
        done(Failure::inert);
}
Result<Resumed> Service::resume(const SessionLookupRequest &, credit::Selector, const std::string &,
                                const std::string &) {
    return Failure::inert;
}
} // namespace subathon::server::program::review
