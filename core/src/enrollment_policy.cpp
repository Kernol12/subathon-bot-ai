// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): identity-enrollment-v1.md §5 (owner decision DM).
#include <subathon/core/enrollment_policy.hpp>

namespace subathon::core::enrollment {
namespace {
constexpr std::size_t min_username = 3, max_username = 32;
constexpr std::size_t min_password_characters = 8, max_password_bytes = 1024;
bool letter_or_digit(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
} // namespace

std::optional<std::string> username_key(std::string_view input) {
    if (input.size() < min_username || input.size() > max_username)
        return std::nullopt;
    std::string key(input);
    for (std::size_t i = 0; i < key.size(); ++i) {
        char &c = key[i];
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a'); // U2: ASCII capitals only
        if (!letter_or_digit(c) && (i == 0 || (c != '.' && c != '_' && c != '-')))
            return std::nullopt;
    }
    return key;
}

bool password_acceptable(std::span<const std::byte> password) {
    if (password.size() > max_password_bytes)
        return false;
    std::size_t characters = 0;
    for (const std::byte b : password) {
        const auto v = std::to_integer<unsigned>(b);
        if (v < 0x80 || v > 0xBF) // not a UTF-8 continuation byte
            ++characters;
    }
    return characters >= min_password_characters;
}
} // namespace subathon::core::enrollment
