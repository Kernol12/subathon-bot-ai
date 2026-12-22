// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_transport.hpp"
#include "public_reply.hpp"

namespace subathon::server::overlay_transport {
namespace {
using public_reply::failure;
using public_reply::same_ascii;

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t");
    if (first == text.npos)
        return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}
} // namespace

Input prepare(const bounded_http::RequestView &v, overlay::Projection projection,
              const overlay::Verifier &verifier, bool valid_correlation) {
    const auto *arena = reinterpret_cast<const char *>(v.arena.data());
    auto size = v.method.size() + v.escaped_target.size() + 12 + 2;
    std::string_view authorization;
    unsigned count = 0;
    bool invalid = !v.body.empty();
    for (const auto &f : v.fields) {
        size += std::size_t(f.name_size) + f.value_size + 4;
        const std::string_view name(arena + f.name, f.name_size);
        if (same_ascii(name, "authorization")) {
            ++count;
            authorization = trim({arena + f.value, f.value_size});
        }
        if (same_ascii(name, "content-type") || same_ascii(name, "range") ||
            same_ascii(name.substr(0, 3), "if-"))
            invalid = true;
    }
    if (size > 4096)
        return failure(431, "resource_limit");
    if (v.body.size() > 4096)
        return failure(413, "resource_limit");
    if (size + v.body.size() > 4096)
        return failure(431, "resource_limit");
    if (invalid || !valid_correlation)
        return failure(400, "invalid_primitive");
    if (count != 1 || !same_ascii(authorization.substr(0, 7), "bearer "))
        return failure(403, "not_authorized");
    authorization.remove_prefix(7);
    while (authorization.starts_with(' '))
        authorization.remove_prefix(1);
    const auto prepared = verifier.prepare(projection, authorization);
    if (const auto *saved = std::get_if<overlay::Presentation>(&prepared))
        return *saved;
    return std::get<overlay::Answer>(prepared) == overlay::Answer::deny
               ? failure(403, "not_authorized")
               : failure(503, "unavailable");
}

Input guarded(Input input, const AccountTransportResult &result, std::string_view revision) {
    if (const auto *guard = std::get_if<BrowserSignInGuard>(&result);
        guard && guard->policy_revision_ref == revision)
        return input;
    using Error = AccountTransportFailure;
    const auto *error = std::get_if<Error>(&result);
    if (!error || *error == Error::invalid_limits || *error == Error::ingress_unavailable ||
        *error == Error::crypto_unavailable)
        return failure(503, "unavailable");
    // Envelope limits precede syntax, which in turn precedes representation and authorization.
    const auto *refusal = std::get_if<Reply>(&input);
    if (refusal && (refusal->status == 431 || refusal->status == 413))
        return input;
    if (*error == Error::resource_limit)
        return failure(431, "resource_limit");
    if (*error == Error::invalid_syntax || (refusal && refusal->status == 400))
        return failure(400, "invalid_primitive");
    return failure(403, "not_authorized");
}
} // namespace subathon::server::overlay_transport
