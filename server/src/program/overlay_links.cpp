// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay_links.hpp"

#include "overlay_console.hpp"
#include "public_reply.hpp"

#include <QScopeGuard>
#include <sodium.h>

namespace subathon::server::program::overlay_links {
namespace {
using auth_body::BodyCause;
using overlay::Change, overlay::Projection;
using View = std::string_view;

struct Body {
    Projection overlay{};
    std::array<char, 256> operation; // the decoded command id
    std::size_t operation_size = 0;
    std::int64_t expected = 0;
};

View name(Projection p) { return p == Projection::timer ? "timer" : "progress"; }

// The scan with the reference bounds, then the closed schema of §2.
std::optional<BodyCause> read_body(std::span<const std::byte> bytes, Body &out) noexcept {
    using namespace auth_body;
    constexpr MemberRule rules[]{
        {"overlay", 1024, 512}, {"operation_id", 1024, 512}, {"expected_revision", 1024, 512}};
    MemberSlot slots[3];
    RootShape root;
    if (auto cause = scan_body(bytes, rules, slots, root))
        return cause;
    if (!root.object || root.members != 3)
        return BodyCause::invalid_primitive;
    char text[3][512];
    View values[3];
    for (std::size_t i = 0; i < 3; ++i) {
        const auto &slot = slots[i];
        if (!slot.present || slot.kind != ValueKind::string ||
            !decode_string(bytes.subspan(slot.token_at, slot.token_size),
                           std::as_writable_bytes(std::span(text[i]).first(slot.decoded_size))))
            return BodyCause::invalid_primitive;
        values[i] = {text[i], slot.decoded_size};
    }
    const auto [overlay, id, expected] = values;
    const auto generation = overlay::decimal(expected);
    if ((overlay != name(Projection::timer) && overlay != name(Projection::progress)) ||
        id.empty() || id.size() % 2 || id.find_first_not_of("0123456789abcdef") != View::npos ||
        !generation ||
        sodium_hex2bin(reinterpret_cast<unsigned char *>(out.operation.data()),
                       out.operation.size(), id.data(), id.size(), nullptr, &out.operation_size,
                       nullptr) != 0)
        return BodyCause::invalid_primitive;
    out.overlay = overlay == name(Projection::timer) ? Projection::timer : Projection::progress;
    out.expected = *generation;
    return {};
}

std::string quoted(View name, View value) {
    return '"' + std::string(name) + R"(":")" + std::string(value) + '"';
}

std::string encode(Projection p, const overlay::Link &link) {
    const View state = link.state == overlay::State::none     ? "none"
                       : link.state == overlay::State::active ? "active"
                                                              : "revoked";
    return '{' + quoted("overlay", name(p)) + ',' + quoted("state", state) + ',' +
           quoted("generation", std::to_string(link.generation)) + ',' +
           (link.changed_utc_ms ? quoted("changed_utc_ms", std::to_string(*link.changed_utc_ms))
                                : R"("changed_utc_ms":null)") +
           '}';
}

api_negotiation::Reply ok(std::string body) {
    return {
        200, {public_reply::no_store, public_reply::json, public_reply::nosniff}, std::move(body)};
}
} // namespace

std::optional<BodyCause> check_body(std::span<const std::byte> bytes) noexcept {
    Body body;
    return read_body(bytes, body);
}

// One command, kept until its completion ends. It holds the only raw copy of a new token.
struct Dispatcher::Operation {
    api_host::CommandHandle handle;
    protected_route::Command command;
    overlay::Action action{};
    milestone::Access access = milestone::Access::unavailable;
    Change change = Change::unavailable;
    overlay::Bytes raw{};
    overlay::Link timer{}, progress{};

    Operation(api_host::CommandHandle h, protected_route::Command c)
        : handle(std::move(h)), command(std::move(c)) {}
    ~Operation() { sodium_memzero(raw.data(), raw.size()); }
};

bool Dispatcher::handles(api_host::CommandView view) const {
    if (view.route != api_host::RouteId::protected_route)
        return false;
    if (const auto input = protected_post::decode_input(view.bytes))
        return input->command.route == routes_.issue || input->command.route == routes_.revoke;
    const auto get = protected_route::decode_command(view.bytes);
    return get && get->route == routes_.state;
}

// Inside the unit, for the current owner only.
Change Dispatcher::run(Operation &op, SqliteWorkContext &context,
                       const SqliteWorkSession &session) const {
    if (op.command.route == routes_.revoke)
        return ports_.grants->revoke(context, session, op.action);
    if (op.command.route == routes_.issue)
        return overlay::valid_origin(ports_.origin)
                   ? ports_.grants->issue(context, session, op.action, op.raw)
                   : Change::unavailable;
    const auto timer = ports_.grants->link(session, Projection::timer);
    const auto progress = ports_.grants->link(session, Projection::progress);
    if (!timer || !progress)
        return Change::unavailable;
    op.timer = *timer;
    op.progress = *progress;
    return Change::unchanged;
}

// After the known commit.
api_negotiation::Reply Dispatcher::reply(const Operation &op) const {
    if (op.change == Change::conflict)
        return public_reply::failure(409, "conflict");
    if (op.command.route == routes_.state)
        return ok(R"({"overlays":[)" + encode(Projection::timer, op.timer) + ',' +
                  encode(Projection::progress, op.progress) + "]}");
    const bool written = op.change == Change::written;
    auto body = '{' + quoted("overlay", name(op.action.projection)) + ',' +
                quoted("generation", std::to_string(op.action.expected + written)) + ',';
    if (op.command.route == routes_.revoke)
        return ok(body + quoted("disposition", written ? "revoked" : "unchanged") + '}');
    char token[69];
    const auto wipe = qScopeGuard([&] { sodium_memzero(token, sizeof token); });
    overlay::write_token(op.raw, token);
    const auto parts = overlay::link_parts(ports_.origin, op.action.projection, {token, 68});
    body += R"("link":")";
    // Reserved first, so that no growth leaves a copy of the token behind.
    body.reserve(body.size() + parts[0].size() + parts[1].size() + parts[2].size() + 2);
    for (const auto part : parts)
        body += part;
    body += "\"}";
    return ok(std::move(body));
}

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::shared_ptr<Operation> op;
    if (auto input = protected_post::decode_input(view.bytes)) {
        // The transport accepted this body already. Decode it again from the owned command.
        Body body;
        if (read_body(input->body, body))
            return (void)handle.finish();
        op = std::make_shared<Operation>(std::move(handle), std::move(input->command));
        op->action = {
            body.overlay, {}, {body.operation.data(), body.operation_size}, body.expected};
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
                op->action.account = actor.account_ref;
                op->change = run(*op, context, session);
                return milestone::Access::permit;
            });
            if (op->access == milestone::Access::permit && op->change == Change::unavailable)
                session.rollback();
            else
                session.commit();
            return 1;
        },
        [this, op](SqliteWorkResult work) {
            // Composed only together with its capability.
            auto answer = milestone::complete(
                work, op->access, ports_.current(), [] { return true; },
                [&] { return reply(*op); });
            if (!answer)
                return (void)op->handle.finish();
            (void)op->handle.finish(api_host::OwnedReply{protected_route::encode_reply(*answer)});
            sodium_memzero(answer->body.data(), answer->body.size());
        });
}
} // namespace subathon::server::program::overlay_links
