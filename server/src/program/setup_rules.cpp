// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_rules.hpp"

#include "json_text.hpp"
#include "public_reply.hpp"
#include "rule_draft.hpp"
#include "setup_trial.hpp"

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
std::string version(const rule_draft::Candidate &candidate) {
    return candidate.version_ref.empty() ? "null" : quote(hex(candidate.version_ref));
}
api_negotiation::Reply accepted(const rule_draft::Candidate &candidate, std::uint32_t bits,
                                std::int64_t revision) {
    auto trial = setup::try_rules(candidate.settings, bits);
    if (trial.status != 200)
        return trial;
    return ok(R"({"accepted":true,"revision":)" + quote(std::to_string(revision)) +
              R"(,"version_ref":)" + version(candidate) + R"(,"trial":)" + trial.body + '}');
}
// §7.2.
api_negotiation::Reply saved(const rule_draft::Candidate &candidate, std::int64_t revision) {
    return ok(R"({"accepted":true,"revision":)" + quote(std::to_string(revision)) +
              R"(,"configuration_ref":)" + quote(hex(candidate.settings.configuration_ref)) +
              R"(,"version_ref":)" + version(candidate) + '}');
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
    bool saves = false;                             // the change is saved, and `reply` is ready
    std::unique_ptr<const ServerFileConfiguration> next{}; // of a staged save before the Start
    std::unique_ptr<const LiveRules> live{};               // of one during the event
    milestone::Access access = milestone::Access::unavailable;
    api_negotiation::Reply reply{};
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.dry_run || input->command.route == routes_.draft ||
               input->command.route == routes_.save;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.read;
}

RulesSave Dispatcher::check(Operation &op, const SqliteWorkSession &session,
                            const std::string &author, const ServerFileConfiguration &file) const {
    const auto &request = *op.draft;
    auto built = rule_draft::build(file, request, op.revision);
    auto *candidate = std::get_if<rule_draft::Candidate>(&built);
    std::optional<rule_draft::Refusal> missing;
    if (!candidate)
        missing = std::get<rule_draft::Refusal>(std::move(built));
    else if ((request.kind == rule_draft::Kind::insert ||
              request.kind == rule_draft::Kind::replace) &&
             !rule_draft::check_rights(session, ports_.installation, author, *candidate,
                                       request.index, missing))
        return RulesSave::unavailable;
    if (missing) {
        op.reply = refused(*missing);
        return RulesSave::refused;
    }
    op.changed.emplace(std::move(*candidate));
    return RulesSave::staged;
}

milestone::Access Dispatcher::change(Operation &op, SqliteWorkContext &context,
                                     const SqliteWorkSession &session,
                                     const std::string &author) const {
    const auto &request = *op.draft;
    auto &program = ports_.program;
    // One turn: no save can come between the check and the rules. A change before the Start never
    // starts from the rules of a live save.
    const auto *file = request.live ? program.rules() : program.configuration();
    if (!file)
        return milestone::Access::unavailable;
    RulesSave result;
    if (op.saves) {
        op.revision = request.expected_revision; // either save has compared it before the check
        const auto prepare = [&](RulesCandidate &out) {
            const auto checked = check(op, session, author, *file);
            if (checked == RulesSave::staged) {
                // The reply is ready before the write, like the settings.
                op.reply = saved(*op.changed, op.revision + 1);
                out = {std::make_unique<const ServerFileConfiguration>(
                           std::move(op.changed->settings)),
                       std::move(op.changed->section)};
                op.changed.reset();
            }
            return checked;
        };
        RulesChange change{request.configuration_ref, request.expected_revision, author, {}};
        if (request.live) {
            result = program.stage_live_rules(session, change, prepare, op.live);
        } else {
            change.utc_ms = ports_.utc(context);
            result = save_rules(session, ports_.installation, *file, change, prepare, op.next);
        }
    } else {
        if (request.live) {
            Program::RulesBase base;
            result = program.check_live_base(session, request.configuration_ref, {}, base);
            op.revision = base.revision;
        } else {
            const auto stored = revisions_in_force(session, ports_.installation, *file);
            if (!stored)
                return milestone::Access::unavailable;
            op.revision = stored->rules;
            result =
                refused_base(session, *file, request.configuration_ref, op.revision, op.revision)
                    .value_or(RulesSave::staged);
        }
        if (result == RulesSave::staged)
            result = check(op, session, author, *file);
    }
    if (result == RulesSave::conflict)
        op.reply = public_reply::failure(409, "conflict");
    return result == RulesSave::unavailable ? milestone::Access::unavailable
                                            : milestone::Access::permit;
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Read it again from the owned command.
        std::uint32_t bits{};
        rule_draft::Request draft;
        const bool saves = input->command.route == routes_.save,
                   changes = saves || input->command.route == routes_.draft;
        if (changes ? rule_draft::decode(input->body, saves, draft)
                    : ports_.bits(input->body, bits))
            return (void)handle.finish();
        op = std::make_shared<Operation>(std::move(handle), std::move(input->command));
        op->saves = saves;
        if (changes)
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
                if (op->draft)
                    return change(*op, context, session, actor.account_ref);
                // One turn: no save can come between the check and the rules.
                if (!ports_.program.rules_revision(session))
                    return milestone::Access::unavailable;
                if (!op->bits)
                    op->reply = reply(*ports_.program.rules());
                return milestone::Access::permit;
            });
            session.commit();
            return 1;
        },
        [this, op](SqliteWorkResult work) {
            // First of all, also when the pin has changed: a committed save is in force.
            ports_.program.publish_live_rules(work, std::move(op->live));
            ports_.program.publish(work, std::move(op->next));
            // Composed only together with its capability.
            const auto answer = milestone::complete(
                work, op->access, ports_.current(), [] { return true; },
                [&] {
                    if (op->changed)
                        return accepted(*op->changed, op->draft->bits, op->revision);
                    return op->bits ? setup::try_rules(*ports_.program.rules(), *op->bits)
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
