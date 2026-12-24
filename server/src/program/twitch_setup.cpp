// SPDX-License-Identifier: GPL-3.0-or-later
#include "twitch_setup.hpp"

#include "public_reply.hpp"
#include <QJsonDocument>
#include <QJsonObject>
#include <charconv>
#include <sodium.h>

namespace subathon::server::program::twitch_setup {
namespace {
constexpr std::array applications{"none", "ready", "unreadable", "unknown"};
constexpr std::array links{"none", "linked", "unverified", "uncertain", "link_again"};
constexpr std::array reasons{"rejected", "application_changed", "refresh_uncertain"}; // from 1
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
} // namespace

Application::~Application() {
    sodium_memzero(client_id.data(), client_id.size());
    sodium_memzero(client_secret.data(), client_secret.size());
}

Address::~Address() { sodium_memzero(text.data(), text.size()); }

std::optional<auth_body::BodyCause> decode(std::span<const std::byte> body,
                                           Application &out) noexcept {
    using namespace auth_body;
    // The body has at most 4096 bytes, so every member that is too long is invalid_primitive.
    constexpr MemberRule rules[]{{"expected_revision", 4096, 4096},
                                 {"client_id", 4096, 4096},
                                 {"client_secret", 4096, 4096}};
    MemberSlot slots[3];
    RootShape root;
    if (auto cause = scan_body(body, rules, slots, root))
        return cause;
    std::array<unsigned char, 19> digits;
    const std::span<unsigned char> targets[]{digits, out.client_id, out.client_secret};
    if (!root.object || root.members != std::size(slots))
        return BodyCause::invalid_primitive;
    for (std::size_t i = 0; i < std::size(slots); ++i) {
        const auto &slot = slots[i];
        if (!slot.present || slot.kind != ValueKind::string || slot.decoded_size == 0 ||
            slot.decoded_size > targets[i].size() ||
            !decode_string(body.subspan(slot.token_at, slot.token_size),
                           std::as_writable_bytes(targets[i].first(slot.decoded_size))))
            return BodyCause::invalid_primitive;
    }
    out.client_id_size = slots[1].decoded_size;
    out.client_secret_size = slots[2].decoded_size;
    const auto *first = reinterpret_cast<const char *>(digits.data());
    const auto *last = first + slots[0].decoded_size;
    std::int64_t revision{};
    const auto [end, error] = std::from_chars(first, last, revision);
    if (error != std::errc{} || end != last || *first == '0' || revision < 1)
        return BodyCause::invalid_primitive;
    out.expected_revision = static_cast<std::uint64_t>(revision);
    return {};
}

std::optional<auth_body::BodyCause> check(std::span<const std::byte> body) noexcept {
    Application pair;
    return decode(body, pair);
}

// The attempt and the callback address follow with the code of #1657.
api_negotiation::Reply project(const State &state, const std::optional<std::string> &) {
    const auto text = [](const char *value) { return QJsonValue(QString::fromLatin1(value)); };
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
         QJsonObject{
             {"state", text(links.at(at(state.link)))},
             {"reason", state.reason ? text(reasons.at(at(*state.reason) - 1)) : null},
             {"login", state.login ? QJsonValue(QString::fromStdString(*state.login)) : null}}},
        // Part 1 A knows no attempt, not even one of the console (§4).
        {"attempt", QJsonObject{{"state", "none"}, {"address", null}}},
        {"last_command", last}};
    return {200,
            {public_reply::no_store, public_reply::json, public_reply::nosniff},
            QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString()};
}
} // namespace subathon::server::program::twitch_setup
