// SPDX-License-Identifier: GPL-3.0-or-later
// #1463 tests stage: fail-closed stubs of the protected POST declarations (protected_post.hpp).
// The factory composes the #560/#1280 transport without the POST routes, so a POST request is
// refused before any command; the codec produces and accepts nothing. Phase C replaces them.
#include "protected_post.hpp"

#include "auth_routes.hpp"

namespace subathon::server::protected_post {

std::vector<std::byte> encode_input(const protected_route::Command &, std::span<const std::byte>) {
    return {};
}

std::optional<Input> decode_input(std::span<const std::byte>) { return std::nullopt; }

api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition composition) {
    if (composition.auth)
        return auth_routes::make_drogon_transport(
            std::move(options), std::move(observer),
            {std::move(composition.base), std::move(composition.auth)});
    return protected_commands::make_drogon_transport(std::move(options), std::move(observer),
                                                     std::move(composition.base));
}

} // namespace subathon::server::protected_post
