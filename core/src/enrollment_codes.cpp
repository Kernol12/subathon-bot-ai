// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): identity-enrollment-v1.md §4 code formats.
#include <subathon/core/enrollment_codes.hpp>

namespace subathon::core::enrollment {
std::optional<Code> fold_code(std::string_view input) {
    if (input.size() != code_length)
        return std::nullopt;
    Code out{};
    for (std::size_t i = 0; i < code_length; ++i) {
        char c = input[i];
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
        if (code_alphabet.find(c) == std::string_view::npos)
            return std::nullopt;
        out[i] = c;
    }
    return out;
}
Code code_from_random(std::span<const std::uint8_t, code_length> bytes) {
    Code out{};
    for (std::size_t i = 0; i < code_length; ++i)
        out[i] = code_alphabet[bytes[i] & 0x1F];
    return out;
}
std::string_view selector_of(const Code &code) { return {code.data(), selector_length}; }
std::string_view secret_of(const Code &code) {
    return {code.data() + selector_length, secret_length};
}
} // namespace subathon::core::enrollment
