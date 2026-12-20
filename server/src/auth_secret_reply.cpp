// SPDX-License-Identifier: GPL-3.0-or-later
// EG A1 (owner, 1280.5): the secret reply carrier (auth_secret_reply.hpp). No heap, no string,
// no logging: each writer composes the body in the fixed buffer and wipes it before it refuses.
#include "auth_secret_reply.hpp"

#include <algorithm>
#include <string_view>

namespace subathon::server::auth_reply {
namespace {
// Appends `text` at `at` in `body`; the callers' sizes are fixed, so it never overflows.
void put(std::array<std::byte, SecretReply::capacity> &body, std::size_t &at,
         std::string_view text) noexcept {
    for (const char c : text)
        body[at++] = static_cast<std::byte>(c);
}
void put_span(std::array<std::byte, SecretReply::capacity> &body, std::size_t &at,
              std::span<const char> text) noexcept {
    put(body, at, std::string_view(text.data(), text.size()));
}
bool lower_hex(char c) noexcept { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
// The Crockford base-32 alphabet in upper case (no I, L, O or U), as OS §3 gives the codes.
bool crockford(char c) noexcept {
    return (c >= '0' && c <= '9') ||
           (c >= 'A' && c <= 'Z' && c != 'I' && c != 'L' && c != 'O' && c != 'U');
}
constexpr std::size_t code_symbols = 26, code_count = 8;
} // namespace

SecretReply::~SecretReply() { wipe(); }

std::span<const std::byte> SecretReply::bytes() const noexcept {
    return std::span<const std::byte>(body_.data(), size_);
}

std::size_t SecretReply::size() const noexcept { return size_; }

void SecretReply::wipe() noexcept {
    volatile std::byte *p = body_.data();
    for (std::size_t i = 0; i < capacity; ++i)
        p[i] = std::byte{0};
    size_ = 0;
}

bool write_login_result(SecretReply &reply, std::span<const char, 64> token_hex) noexcept {
    reply.wipe();
    if (!std::all_of(token_hex.begin(), token_hex.end(), lower_hex))
        return false;
    std::size_t at = 0;
    put(reply.body_, at, R"({"session_token":")");
    put_span(reply.body_, at, token_hex);
    put(reply.body_, at, R"("})");
    reply.size_ = at; // login_body_bytes
    return true;
}

bool write_owner_setup_result(SecretReply &reply, std::span<const char> codes) noexcept {
    reply.wipe();
    if (codes.size() != code_symbols * code_count ||
        !std::all_of(codes.begin(), codes.end(), crockford))
        return false;
    std::size_t at = 0;
    put(reply.body_, at, R"({"recovery_codes":[)");
    for (std::size_t i = 0; i < code_count; ++i) {
        put(reply.body_, at, i ? R"(,")" : R"(")");
        put_span(reply.body_, at, codes.subspan(i * code_symbols, code_symbols));
        put(reply.body_, at, R"(")");
    }
    put(reply.body_, at, "]}");
    reply.size_ = at; // owner_setup_body_bytes
    return true;
}

} // namespace subathon::server::auth_reply
