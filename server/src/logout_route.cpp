// SPDX-License-Identifier: GPL-3.0-or-later
// #1463 tests stage: fail-closed stub of the logout route (logout_route.hpp). The dispatcher
// claims no command and answers 503 unavailable without a unit. Phase C replaces it.
#include "logout_route.hpp"

#include "login_body_decoder.hpp"
#include "public_reply.hpp"

namespace subathon::server::logout_route {

protected_post::PostRoute route() {
    return {std::string(target), false, &auth_body::check_logout_body};
}

struct Dispatcher::Impl {
    std::uint32_t route = 0;
    Ports ports;
};

Dispatcher::Dispatcher(std::uint32_t route, Ports ports)
    : impl_(std::make_shared<Impl>(Impl{route, std::move(ports)})) {}

Dispatcher::~Dispatcher() = default;

bool Dispatcher::handles(api_host::CommandView) const { return false; }

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView) {
    (void)handle.finish(api_host::OwnedReply{
        protected_route::encode_reply(public_reply::failure(503, "unavailable"))});
}

} // namespace subathon::server::logout_route
