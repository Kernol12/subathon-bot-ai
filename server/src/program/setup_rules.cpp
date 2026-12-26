// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_rules.hpp"

#include "json_text.hpp"
#include "public_reply.hpp"
#include "rule_draft.hpp"
#include "setup_sections.hpp"
#include "setup_trial.hpp"

#include <limits>
#include <subathon/server/protected_route.hpp>

namespace subathon::server::program::setup_rules {
namespace {

api_negotiation::Reply ok(std::string body) {
    if (body.size() > setup::maximum_body_bytes)
        return public_reply::failure(503, "unavailable");
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}
std::string hex(const std::string &ref) {
    return QByteArray::fromStdString(ref).toHex().toStdString();
}
// §6.3: codes, places and details are the server's own words.
api_negotiation::Reply refused(const rule_draft::Refusal &why) {
    return ok(R"({"accepted":false,"code":)" + quote(why.code) + R"(,"place":)" + quote(why.place) +
              R"(,"detail":)" + (why.detail.empty() ? "null" : quote(why.detail)) + '}');
}
api_negotiation::Reply accepted(const rule_draft::Candidate &candidate, std::uint32_t bits,
                                std::int64_t revision) {
    auto trial = setup::try_rules(candidate.settings, bits);
    if (trial.status != 200)
        return trial;
    const auto &version = candidate.version_ref;
    return ok(R"({"accepted":true,"revision":)" + quote(std::to_string(revision)) +
              R"(,"version_ref":)" + (version.empty() ? "null" : quote(hex(version))) +
              R"(,"trial":)" + trial.body + '}');
}
} // namespace

api_negotiation::Reply reply(const ServerFileConfiguration &file) { return ok(encode_rules(file)); }

// One command, kept until its completion ends.
struct Dispatcher::Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    std::optional<std::uint32_t> bits{};            // a dry run
    std::optional<rule_draft::Request> draft{};     // one change, and with it either
    std::optional<rule_draft::Candidate> changed{}; // the settings to run, or `reply`
    std::int64_t revision = 0;                      // of the saved rules that `changed` starts from
    milestone::Access access = milestone::Access::unavailable;
    api_negotiation::Reply reply{};
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.dry_run || input->command.route == routes_.draft;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.read;
}

milestone::Access Dispatcher::change(Operation &op, const SqliteWorkSession &session,
                                     const std::string &author,
                                     const ServerFileConfiguration &file) const {
    const auto &request = *op.draft;
    if (SqliteApplicationBundleStore(session).read_state() ||
        hex(file.configuration_ref) != request.configuration_ref) {
        op.reply = public_reply::failure(409, "conflict");
        return milestone::Access::permit;
    }
    if (op.revision == std::numeric_limits<std::int64_t>::max()) // no revision is left (§6.4)
        return milestone::Access::unavailable;
    auto built = rule_draft::build(file, request, op.revision);
    auto *candidate = std::get_if<rule_draft::Candidate>(&built);
    std::optional<rule_draft::Refusal> missing;
    if (!candidate)
        missing = std::get<rule_draft::Refusal>(std::move(built));
    else if ((request.kind == rule_draft::Kind::insert ||
              request.kind == rule_draft::Kind::replace) &&
             !rule_draft::check_rights(session, ports_.installation, author, *candidate,
                                       request.index, missing))
        return milestone::Access::unavailable;
    if (missing)
        op.reply = refused(*missing);
    else
        op.changed.emplace(std::move(*candidate));
    return milestone::Access::permit;
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Read it again from the owned command.
        std::uint32_t bits{};
        rule_draft::Request draft;
        const bool drafts = input->command.route == routes_.draft;
        if (drafts ? rule_draft::decode(input->body, draft) : ports_.bits(input->body, bits))
            return (void)handle.finish();
        op = std::make_shared<Operation>(std::move(handle), std::move(input->command));
        if (drafts)
            op->draft = std::move(draft);
        else
            op->bits = bits;
    } else if (auto get = protected_route::decode_command(view.bytes)) {
        op = std::make_shared<Operation>(std::move(handle), std::move(*get));
    } else {
        return (void)handle.finish();
    }
    // A refused forward ends the command; the Host then replies or closes (api_host.hpp).
    (void)op->handle.forward(
        [this, op](SqliteWorkContext context) -> QVariant {
            auto session = context.begin();
            op->access = ports_.owner(context, session, op->command.lookup, [&](const auto &actor) {
                // One turn: no save can come between the check and the rules.
                const auto *file = ports_.configuration();
                const auto saved =
                    file ? revisions_in_force(session, ports_.installation, *file) : std::nullopt;
                if (!saved)
                    return milestone::Access::unavailable;
                op->revision = saved->rules;
                if (op->draft)
                    return change(*op, session, actor.account_ref, *file);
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
                    if (op->changed)
                        return accepted(*op->changed, op->draft->bits, op->revision);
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
