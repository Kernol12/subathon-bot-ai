// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_links.hpp"

#include "public_reply.hpp"

namespace subathon::server::program::overlay_links {
std::optional<auth_body::BodyCause> check_body(std::span<const std::byte>) noexcept { return {}; }

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.issue || input->command.route == routes_.revoke;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.state;
}

// Stub of the tests commit: advertised, answers 503 and writes nothing.
void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView) {
    (void)handle.finish(api_host::OwnedReply{
        protected_route::encode_reply(public_reply::failure(503, "unavailable"))});
}
} // namespace subathon::server::program::overlay_links
