// SPDX-License-Identifier: GPL-3.0-or-later
#include "setup_milestones.hpp"

#include "auth_json_scan.hpp"
#include "json_text.hpp"
#include "public_reply.hpp"
#include "setup_trial.hpp"

#include <algorithm>
#include <limits>

namespace subathon::server::program::setup_milestones {
namespace {
using auth_body::BodyCause;

// One change (§3).
struct Request {
    std::string configuration_ref;
    std::int64_t expected_revision{0};
    std::string milestone_ref;
    std::optional<std::int64_t> target_micro_points; // absent: remove
    std::optional<std::string> name;                 // absent: unnamed
};

bool hex(std::string_view text) noexcept {
    return !text.empty() && text.size() % 2 == 0 &&
           text.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}
std::string from_hex(std::string_view text) {
    return QByteArray::fromHex({text.data(), qsizetype(text.size())}).toStdString();
}
std::string to_hex(const std::string &ref) {
    return quote(QByteArray::fromStdString(ref).toHex().toStdString());
}

// The scan with the reference bounds, then the closed schema of §3. Allocates only for `out`.
std::optional<BodyCause> read_body(std::span<const std::byte> bytes, Request *out) {
    using namespace auth_body;
    enum Member { operation, configuration, expected, kind, reference, points, name, all };
    constexpr MemberRule rules[all]{{"operation_id", 1024, 512},
                                    {"configuration_ref", 1024, 512},
                                    {"expected_revision", 1024, 512},
                                    {"kind", 1024, 512},
                                    {"milestone_ref", 1024, 512},
                                    {"target_micro_points", 1024, 512},
                                    {"name", 1024, 512}};
    MemberSlot slots[all];
    RootShape root;
    if (auto cause = scan_body(bytes, rules, slots, root))
        return cause;
    if (!root.object || root.unknown_member)
        return BodyCause::invalid_primitive;
    char text[all][512];
    std::string_view values[all];
    for (std::size_t i = 0; i < all; ++i) {
        const auto &slot = slots[i];
        if (!slot.present || (i == name && slot.kind == ValueKind::null))
            continue; // an absent text is empty, which none of the other members may be
        if (slot.kind != ValueKind::string ||
            !decode_string(bytes.subspan(slot.token_at, slot.token_size),
                           std::as_writable_bytes(std::span(text[i]).first(slot.decoded_size))))
            return BodyCause::invalid_primitive;
        values[i] = {text[i], slot.decoded_size};
    }
    const bool sets = values[kind] == "set";
    const auto revision = overlay::decimal(values[expected]);
    const auto target = overlay::decimal(values[points]);
    if ((!sets && values[kind] != "remove") || slots[points].present != sets ||
        slots[name].present != sets || (sets && (!target || *target == 0)) || !revision ||
        !hex(values[operation]) || !hex(values[configuration]) || !hex(values[reference]))
        return BodyCause::invalid_primitive;
    if (!out)
        return {};
    *out = {from_hex(values[configuration]), *revision, from_hex(values[reference]), target, {}};
    if (sets && slots[name].kind == ValueKind::string)
        out->name.emplace(values[name]);
    return {};
}

const std::string *name_of(const ServerFileMilestones &milestones, const std::string &ref) {
    const auto found = milestones.names.find(ref);
    return found == milestones.names.end() ? nullptr : &found->second;
}

// §2. Empty: more targets or bytes than a reply may have.
std::string encode(const ServerFileConfiguration &file, std::int64_t revision, bool editable) {
    const auto &milestones = file.milestones;
    if (milestones.targets.size() > maximum_saved_milestones)
        return {};
    std::string out = R"({"configuration_ref":)" + to_hex(file.configuration_ref) +
                      R"(,"revision":)" + quote(std::to_string(revision)) + R"(,"editable":)" +
                      (editable ? "true" : "false") + R"(,"track_ref":)" +
                      to_hex(milestones.track_ref) + R"(,"targets":[)";
    const char *comma = "";
    for (const auto &target : milestones.targets) {
        const auto *name = name_of(milestones, target.milestone_ref);
        out += comma;
        out += R"({"milestone_ref":)" + to_hex(target.milestone_ref) +
               R"(,"target_micro_points":)" + quote(std::to_string(target.target_micro_points)) +
               R"(,"name":)" + (name ? quote(*name) : "null") + '}';
        comma = ",";
    }
    out += "]}";
    return out.size() > setup::maximum_body_bytes ? std::string{} : out;
}

// The server file's points: the exact decimal without a zero at the end.
std::string points_text(std::int64_t micro) {
    auto fraction = std::to_string(micro % 1'000'000);
    fraction.insert(0, 6 - fraction.size(), '0');
    fraction.erase(fraction.find_last_not_of('0') + 1);
    return std::to_string(micro / 1'000'000) + (fraction.empty() ? "" : '.' + fraction);
}
// The compact `milestones` value of a server file of revision 3.
QByteArray document(const ServerFileMilestones &milestones) {
    std::string out = R"({"track_ref":)" + quote(milestones.track_ref) + R"(,"targets":[)";
    const char *comma = "";
    for (const auto &target : milestones.targets) {
        out += comma;
        out += R"({"milestone_ref":)" + quote(target.milestone_ref) + R"(,"target_points":)" +
               quote(points_text(target.target_micro_points));
        if (const auto *name = name_of(milestones, target.milestone_ref))
            out += R"(,"name":)" + quote(*name);
        out += '}';
        comma = ",";
    }
    return QByteArray::fromStdString(out + "]}");
}

struct Refusal {
    std::string_view code, place;
};

// Steps 5 to 8 of §3: fills `out`, or returns the first failure.
std::optional<Refusal> build(const ServerFileConfiguration &file, const Request &request,
                             RulesCandidate &out) {
    constexpr Refusal too_large{"resource_limit", "milestones"};
    auto milestones = file.milestones;
    auto &targets = milestones.targets;
    const auto &ref = request.milestone_ref;
    const auto found = std::ranges::find(targets, ref, &core::MilestoneTarget::milestone_ref);
    const auto points = request.target_micro_points;
    if (!QByteArrayView(ref).isValidUtf8() || (!points && found == targets.end()))
        return Refusal{"invalid_value", "milestone_ref"};
    if (request.name && !valid_milestone_name(*request.name))
        return Refusal{"invalid_value", "name"};
    if (found != targets.end())
        targets.erase(found);
    milestones.names.erase(ref);
    if (points) {
        const auto at = std::ranges::lower_bound(targets, *points, {},
                                                 &core::MilestoneTarget::target_micro_points);
        if (at != targets.end() && at->target_micro_points == *points)
            return Refusal{"invalid_value", "target_micro_points"};
        targets.insert(at, {ref, *points});
        if (request.name)
            milestones.names.emplace(ref, *request.name);
    }
    if (targets.size() > maximum_saved_milestones)
        return too_large;
    out.document = document(milestones);
    auto applied = apply_saved_sections(file, {}, {}, out.document);
    auto *settings = std::get_if<ServerFileConfiguration>(&applied);
    // The value is sound and has the track of the file, so only the size can refuse it. The longest
    // revision counts for the read.
    if (!settings || encode(*settings, std::numeric_limits<std::int64_t>::max(), false).empty())
        return too_large;
    out.settings = std::make_unique<const ServerFileConfiguration>(std::move(*settings));
    return {};
}
} // namespace

std::optional<BodyCause> check_body(std::span<const std::byte> body) noexcept {
    return read_body(body, nullptr);
}

// One command, kept until its completion ends.
struct Dispatcher::Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    Request request{}; // of a save
    milestone::Access access = milestone::Access::unavailable;
    RulesSave result = RulesSave::unavailable;
    std::unique_ptr<const ServerFileConfiguration> next{}; // of a staged save
    std::string body{};
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.save;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.read;
}

RulesSave Dispatcher::run(Operation &op, SqliteWorkContext &context,
                          const SqliteWorkSession &session, const std::string &owner) const {
    // One turn: no save can come between the revision and the values.
    const auto *file = ports_.configuration();
    if (!file)
        return RulesSave::unavailable;
    if (op.command.route != routes_.save) {
        const auto revisions = revisions_in_force(session, ports_.installation, *file);
        if (!revisions)
            return RulesSave::unavailable;
        const bool started = SqliteApplicationBundleStore(session).read_state().has_value();
        op.body = encode(*file, revisions->milestones, !started);
        return op.body.empty() ? RulesSave::unavailable : RulesSave::staged;
    }
    const auto &request = op.request;
    const auto prepare = [&](RulesCandidate &out) {
        if (const auto why = build(*file, request, out)) {
            op.body = R"({"accepted":false,"code":)" + quote(why->code) + R"(,"place":)" +
                      quote(why->place) + '}';
            return RulesSave::refused;
        }
        // The reply is ready before the write, like the settings.
        op.body = R"({"accepted":true,"revision":)" +
                  quote(std::to_string(request.expected_revision + 1)) +
                  R"(,"configuration_ref":)" + to_hex(out.settings->configuration_ref) + '}';
        return RulesSave::staged;
    };
    return save_milestones(
        session, ports_.installation, *file,
        {request.configuration_ref, request.expected_revision, owner, ports_.utc(context)}, prepare,
        op.next);
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Decode it again from the owned command.
        Request request;
        if (read_body(input->body, &request))
            return (void)handle.finish();
        op = std::make_shared<Operation>(std::move(handle), std::move(input->command),
                                         std::move(request));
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
                op->result = run(*op, context, session, actor.account_ref);
                return op->result == RulesSave::unavailable ? milestone::Access::unavailable
                                                            : milestone::Access::permit;
            });
            session.commit();
            return 1;
        },
        [this, op](SqliteWorkResult work) {
            // First of all, also when the pin has changed: a committed save is in force.
            ports_.publish(work, std::move(op->next));
            // Composed only together with its capability.
            const auto answer = milestone::complete(
                work, op->access, ports_.current(), [] { return true; },
                [&] {
                    if (op->result == RulesSave::conflict)
                        return public_reply::failure(409, "conflict");
                    return api_negotiation::Reply{
                        200,
                        {public_reply::no_store, public_reply::json, public_reply::nosniff},
                        std::move(op->body)};
                });
            if (answer)
                (void)op->handle.finish(
                    api_host::OwnedReply{protected_route::encode_reply(*answer)});
            else
                (void)op->handle.finish();
        });
}
} // namespace subathon::server::program::setup_milestones
