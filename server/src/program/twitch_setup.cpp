// SPDX-License-Identifier: GPL-3.0-or-later
#include "twitch_setup.hpp"

#include "public_reply.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <charconv>
#include <sodium.h>

namespace subathon::server::program::twitch_setup {
namespace {
constexpr std::array applications{"none", "ready", "unreadable", "unknown"};
constexpr std::array links{"none", "linked", "unverified", "uncertain", "link_again"};
constexpr std::array reasons{"rejected", "application_changed", "refresh_uncertain"}; // from 1
constexpr std::array attempts{"none", "waiting", "expired"};
constexpr std::array kinds{"application", "start", "complete"};
constexpr std::array refusals{"denied",
                              "resource_limit",
                              "invalid_input",
                              "callback_unconfigured",
                              "application_missing",
                              "unknown_state",
                              "attempt_expired",
                              "authorization_not_completed",
                              "stale_application",
                              "transport",
                              "clock_unavailable",
                              "provider_unclassified",
                              "client_mismatch",
                              "account_changed",
                              "bot_is_broadcaster",
                              "scope_mismatch",
                              "grant_unavailable",
                              "credential_unreadable",
                              "store_failed"};
template <class E> std::size_t at(E value) { return static_cast<std::size_t>(value); }

using namespace auth_body;
using Body = std::span<const std::byte>;
// Decodes a nonempty string member that fits into `out`.
bool text(Body body, const MemberSlot &slot, std::span<unsigned char> out) noexcept {
    return slot.present && slot.kind == ValueKind::string && slot.decoded_size != 0 &&
           slot.decoded_size <= out.size() &&
           decode_string(body.subspan(slot.token_at, slot.token_size),
                         std::as_writable_bytes(out.first(slot.decoded_size)));
}
bool revision(Body body, const MemberSlot &slot, std::uint64_t &out) noexcept {
    std::array<unsigned char, 19> digits;
    if (!text(body, slot, digits))
        return false;
    const auto *first = reinterpret_cast<const char *>(digits.data());
    const auto *last = first + slot.decoded_size;
    std::int64_t value{};
    const auto [end, error] = std::from_chars(first, last, value);
    out = static_cast<std::uint64_t>(value);
    return error == std::errc{} && end == last && *first != '0' && value >= 1;
}
// The body has at most 4096 bytes, so a member under this rule is never a resource_limit.
constexpr MemberRule unbounded(std::string_view name) { return {name, 4096, 4096}; }
} // namespace

Application::~Application() {
    sodium_memzero(client_id.data(), client_id.size());
    sodium_memzero(client_secret.data(), client_secret.size());
}

Complete::~Complete() { sodium_memzero(address.data(), address.size()); }
Address::~Address() { sodium_memzero(text.data(), text.size()); }

Checked decode(Body body, Application &out) noexcept {
    constexpr MemberRule rules[]{unbounded("expected_revision"), unbounded("client_id"),
                                 unbounded("client_secret")};
    MemberSlot slots[3];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    if (!root.object || root.members != 3 || !revision(body, slots[0], out.expected_revision) ||
        !text(body, slots[1], out.client_id) || !text(body, slots[2], out.client_secret))
        return BodyCause::invalid_primitive;
    out.client_id_size = slots[1].decoded_size;
    out.client_secret_size = slots[2].decoded_size;
    return {};
}

Checked decode(Body body, Start &out) noexcept {
    constexpr MemberRule rules[]{unbounded("expected_revision"), unbounded("replace_account")};
    MemberSlot slots[2];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    if (!root.object || root.members != 2 || !revision(body, slots[0], out.expected_revision) ||
        !slots[1].present || slots[1].kind != ValueKind::boolean)
        return BodyCause::invalid_primitive;
    out.replace_account = slots[1].truth;
    return {};
}

Checked decode(Body body, Complete &out) noexcept {
    constexpr MemberRule rules[]{unbounded("expected_revision"), {"address", 4096, 2048}};
    MemberSlot slots[2];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    if (!root.object || root.members != 2 || !revision(body, slots[0], out.expected_revision) ||
        !text(body, slots[1], out.address))
        return BodyCause::invalid_primitive;
    out.address_size = slots[1].decoded_size;
    const auto address = std::span(out.address).first(out.address_size);
    return std::ranges::find(address, '?') == address.end() ? Checked(BodyCause::invalid_primitive)
                                                            : Checked();
}

Checked decode(Kind kind, Body body, Request &out) noexcept {
    if (kind == Kind::start)
        out.emplace<Start>();
    else if (kind == Kind::complete)
        out.emplace<Complete>();
    else
        out.emplace<Application>();
    return std::visit([&](auto &request) { return decode(body, request); }, out);
}

api_negotiation::Reply project(const State &state, const std::optional<std::string> &callback) {
    const auto text = [](const char *value) { return QJsonValue(QString::fromLatin1(value)); };
    const auto given = [](const std::string &value) {
        return QJsonValue(QString::fromStdString(value));
    };
    const QJsonValue null;
    QJsonValue last;
    bool checking = false;
    if (const auto &command = state.command) {
        checking = command->running && command->kind == Kind::application;
        last = QJsonObject{
            {"kind", text(kinds.at(at(command->kind)))},
            {"state", text(command->running ? "running" : "done")},
            {"refusal", command->refusal ? text(refusals.at(at(*command->refusal))) : null}};
    }
    const QJsonObject body{
        {"revision", QString::number(state.revision)},
        {"application", text(checking ? "checking" : applications.at(at(state.application)))},
        {"link",
         QJsonObject{{"state", text(links.at(at(state.link)))},
                     {"reason", state.reason ? text(reasons.at(at(*state.reason) - 1)) : null},
                     {"login", state.login ? given(*state.login) : null}}},
        {"attempt", QJsonObject{{"state", text(attempts.at(at(state.attempt)))},
                                {"address", state.address ? given(state.address->text) : null}}},
        {"callback_address", callback ? given(*callback) : null},
        {"last_command", last}};
    return {200,
            {public_reply::no_store, public_reply::json, public_reply::nosniff},
            QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString()};
}
} // namespace subathon::server::program::twitch_setup
