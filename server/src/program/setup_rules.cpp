// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_rules.hpp"

#include "public_reply.hpp"
#include "setup_sections.hpp"
#include "setup_trial.hpp"

#include <subathon/server/protected_route.hpp>

namespace subathon::server::program::setup_rules {
api_negotiation::Reply reply(const ServerFileConfiguration &file) {
    auto body = encode_rules(file);
    if (body.size() > setup::maximum_body_bytes)
        return public_reply::failure(503, "unavailable");
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}

// One command, kept until its completion ends.
struct Dispatcher::Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    std::optional<std::uint32_t> bits{}; // a dry run
    milestone::Access access = milestone::Access::unavailable;
    api_negotiation::Reply reply{};
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.dry_run;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.read;
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Read it again from the owned command.
        std::uint32_t bits{};
        if (ports_.bits(input->body, bits))
            return (void)handle.finish();
        op = std::make_shared<Operation>(std::move(handle), std::move(input->command), bits);
    } else if (auto get = protected_route::decode_command(view.bytes)) {
        op = std::make_shared<Operation>(std::move(handle), std::move(*get));
    } else {
        return (void)handle.finish();
    }
    // A refused forward ends the command; the Host then replies or closes (api_host.hpp).
    (void)op->handle.forward(
        [this, op](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            op->access = ports_.owner(context, session, op->command.lookup, [&](const auto &) {
                // One turn: no save can come between the check and the rules.
                const auto *file = ports_.configuration();
                if (!file || !revision_in_force(session, ports_.installation, *file))
                    return milestone::Access::unavailable;
                if (!op->bits)
                    op->reply = reply(*file);
                return milestone::Access::permit;
            });
            session.commit();
            return 1;
        },
        [this, op](SqliteWorkResult work) {
            // Composed only together with its capability.
            const auto answer = milestone::complete(
                work, op->access, ports_.current(), [] { return true; },
                [&] {
                    return op->bits ? setup::try_rules(*ports_.configuration(), *op->bits)
                                    : std::move(op->reply);
                });
            if (answer)
                (void)op->handle.finish(
                    api_host::OwnedReply{protected_route::encode_reply(*answer)});
            else
                (void)op->handle.finish();
        });
}
} // namespace subathon::server::program::setup_rules
