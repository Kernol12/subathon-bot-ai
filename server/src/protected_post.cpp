// SPDX-License-Identifier: GPL-3.0-or-later
// #1463: the protected POST input codec and factory (protected_post.hpp). The factory builds the
// #560 (or, with `auth`, the #1280) transport and then appends the POST routes to it before its
// AUTH routes (detail::add_posts, defined with the transport in api_host_drogon.cpp).
#include "protected_post.hpp"

#include "auth_routes.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace subathon::server::protected_post {
namespace {

// Every count is 4 bytes, big-endian, as in protected_route.cpp.
void put32(std::vector<std::byte> &out, std::size_t value) {
    if (value > std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("protected_post field");
    for (int shift = 24; shift >= 0; shift -= 8)
        out.push_back(std::byte((value >> shift) & 0xff));
}
// The next counted field of `in`, or nullopt when it is short; `in` moves past it.
std::optional<std::span<const std::byte>> take(std::span<const std::byte> &in) {
    if (in.size() < 4)
        return std::nullopt;
    std::size_t size = 0;
    for (std::size_t i = 0; i < 4; ++i)
        size = (size << 8) | std::to_integer<std::size_t>(in[i]);
    in = in.subspan(4);
    if (in.size() < size)
        return std::nullopt;
    const auto field = in.first(size);
    in = in.subspan(size);
    return field;
}

} // namespace

// The counted protected_route::encode_command bytes, then the counted body.
std::vector<std::byte> encode_input(const protected_route::Command &command,
                                    std::span<const std::byte> body) {
    const auto head = protected_route::encode_command(command);
    std::vector<std::byte> out;
    out.reserve(8 + head.size() + body.size());
    put32(out, head.size());
    out.insert(out.end(), head.begin(), head.end());
    put32(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::optional<Input> decode_input(std::span<const std::byte> bytes) try {
    const auto head = take(bytes);
    const auto body = head ? take(bytes) : std::nullopt;
    if (!body || !bytes.empty())
        return std::nullopt;
    auto command = protected_route::decode_command(*head);
    if (!command)
        return std::nullopt;
    return Input{std::move(*command), {body->begin(), body->end()}};
} catch (...) {
    return std::nullopt; // allocation only
}

api_host::Result<std::unique_ptr<api_host::Transport>>
make_drogon_transport(api_host::DrogonOptions options, api_host::ListenersObserver observer,
                      Composition composition) {
    if (std::any_of(composition.posts.begin(), composition.posts.end(),
                    [](const PostRoute &r) { return r.target.empty(); }))
        return api_host::Failure::invalid_options;
    auto built = composition.auth
                     ? auth_routes::make_drogon_transport(
                           std::move(options), std::move(observer),
                           {std::move(composition.base), std::move(composition.auth)})
                     : protected_commands::make_drogon_transport(
                           std::move(options), std::move(observer), std::move(composition.base));
    auto *transport = std::get_if<std::unique_ptr<api_host::Transport>>(&built);
    if (!transport || composition.posts.empty())
        return built;
    if (!detail::add_posts(**transport, std::move(composition.posts), &encode_input))
        return api_host::Failure::unavailable;
    return built;
}

} // namespace subathon::server::protected_post
