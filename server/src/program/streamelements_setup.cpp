// SPDX-License-Identifier: GPL-3.0-or-later
#include "streamelements_setup.hpp"

#include "public_reply.hpp"
#include "setup_status.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <charconv>
#include <sodium.h>
#include <subathon/server/combined_permissions.hpp>
#include <subathon/server/sqlite_account_sessions.hpp>
#include <subathon/server/streamelements_astro_session.hpp>

namespace subathon::server::program::streamelements_setup {
namespace {
using namespace auth_body;
using Body = std::span<const std::byte>;
constexpr std::array tokens{"none", "stored", "unreadable", "unknown"};

// Decodes a nonempty string member that fits into `out`.
bool text(Body body, const MemberSlot &slot, std::span<unsigned char> out) noexcept {
    return slot.present && slot.kind == ValueKind::string && slot.decoded_size != 0 &&
           slot.decoded_size <= out.size() &&
           decode_string(body.subspan(slot.token_at, slot.token_size),
                         std::as_writable_bytes(out.first(slot.decoded_size)));
}
bool token(Body body, const MemberSlot &slot, Request &out) noexcept {
    if (!text(body, slot, out.token))
        return false;
    out.token_size = slot.decoded_size;
    return std::ranges::all_of(std::span(out.token).first(out.token_size),
                               [](unsigned char c) { return c >= 0x21 && c <= 0x7e; });
}
bool revision(Body body, const MemberSlot &slot, Request &out) noexcept {
    std::array<unsigned char, 19> digits;
    if (!text(body, slot, digits))
        return false;
    const auto *first = reinterpret_cast<const char *>(digits.data());
    const auto *last = first + slot.decoded_size;
    std::int64_t value{};
    const auto [end, error] = std::from_chars(first, last, value);
    out.expected_revision = static_cast<std::uint64_t>(value);
    return error == std::errc{} && end == last && *first != '0' && value >= 1;
}
// The alphabet of §6.
bool channel(Body body, const MemberSlot &slot, Request &out) noexcept {
    if (!text(body, slot, out.channel))
        return false;
    out.channel_size = slot.decoded_size;
    return std::ranges::all_of(out.confirmed(), [](const char &c) {
        return streamelements_astro_session::showable_channel({&c, 1});
    });
}
} // namespace

Request::~Request() { sodium_memzero(token.data(), token.size()); }

Checked decode(Body body, Request &out) noexcept {
    // The body has at most 4096 bytes, so only the token can be a resource_limit here.
    constexpr MemberRule rules[]{{"expected_revision", 4096, 4096}, {"token", 4096, 2048}};
    MemberSlot slots[2];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    if (!root.object || root.members != 2 || !token(body, slots[1], out) ||
        !revision(body, slots[0], out))
        return BodyCause::invalid_primitive;
    return {};
}
Checked check(Body body) noexcept {
    Request request;
    return decode(body, request);
}

Checked decode(Body body, CheckRequest &out) noexcept {
    // The first three in the order of Kind.
    constexpr MemberRule rules[]{{"token", 4096, 2048},
                                 {"check_id", 4096, 4096},
                                 {"cancel", 4096, 4096},
                                 {"channel_id", 4096, 4096},
                                 {"expected_revision", 4096, 4096}};
    MemberSlot slots[5];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    if (root.object && root.members == 3) {
        out.kind = CheckRequest::Kind::save;
        return token(body, slots[0], out.entry) && channel(body, slots[3], out.entry) &&
                       revision(body, slots[4], out.entry)
                   ? Checked{}
                   : BodyCause::invalid_primitive;
    }
    const auto *single = slots + 3;
    const auto *slot = std::ranges::find(slots, single, true, &MemberSlot::present);
    if (!root.object || root.members != 1 || slot == single)
        return BodyCause::invalid_primitive;
    out.kind = CheckRequest::Kind(slot - slots);
    const bool valid = out.kind == CheckRequest::Kind::begin
                           ? token(body, *slot, out.entry)
                           : slot->decoded_size == out.id.size() && text(body, *slot, out.id) &&
                                 std::ranges::all_of(out.id, [](unsigned char c) {
                                     return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                                 });
    return valid ? Checked{} : BodyCause::invalid_primitive;
}
Checked check_request(Body body) noexcept {
    CheckRequest request;
    return decode(body, request);
}

api_negotiation::Reply project(const State &state) {
    const QJsonObject body{
        {"configured", state.configured},
        {"revision", QString::number(state.revision)},
        {"token", QString::fromLatin1(tokens.at(static_cast<std::size_t>(state.token)))}};
    return {200,
            {public_reply::no_store, public_reply::json, public_reply::nosniff},
            QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString()};
}

Outcome enter(bool pinned, const SqliteWorkSession &session, const SessionLookupRequest &lookup,
              CurrentSessionClock &clock, const Ports &ports, const Request &request) {
    using milestone::Access;
    AccountSessionReadScope scope;
    randombytes_buf(scope.read_scope_ref.data(), scope.read_scope_ref.size());
    SqliteAccountSessionUnit accounts(session, scope);
    Outcome out;
    out.access = milestone::authorize(pinned, lookup, accounts, clock, [&](const auto &actor) {
        const auto trust = combined_permission_graph_trust();
        const auto graph = SqlitePermissionGraphUnit(session, actor.installation_ref, trust).load();
        const auto owner =
            setup::owner(std::get_if<StoredPermissionGraph>(&graph), actor.account_ref);
        if (owner != Access::permit)
            return owner;
        if (!actor.fresh) {
            out.entry = Entry::sign_in;
            return owner;
        }
        const auto now = clock.sample_current();
        const auto *time = std::get_if<SessionClockSample>(&now);
        std::unique_ptr<const ServerFileConfiguration> next; // a token alone changes no setting
        if (time && ports.stage)
            out.entry = ports.stage(session, request, actor.account_ref, time->now_utc_ms, next);
        return owner;
    });
    return out;
}
} // namespace subathon::server::program::streamelements_setup
