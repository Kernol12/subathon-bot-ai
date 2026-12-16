// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245) setup and recovery code formats, docs/contracts/identity-enrollment-v1.md
// §4 (V1-V5). Pure rules only: randomness and digests are the server's (V1, V2).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace subathon::core::enrollment {

// V1-V3: the Crockford base32 alphabet A and the code lengths.
inline constexpr std::string_view code_alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
inline constexpr std::size_t code_length = 26;
inline constexpr std::size_t selector_length = 6;
inline constexpr std::size_t secret_length = 20;
using Code = std::array<char, code_length>;

// V5: folds ASCII lower case to upper case. Answers nullopt unless the input has exactly 26
// symbols of A after folding: no separator and no other symbol mapping.
std::optional<Code> fold_code(std::string_view input);
// V1/V3: symbol i is A[bytes[i] & 0x1F]; 256 is a multiple of 32, so a uniform random byte
// gives a uniform symbol. The caller supplies 26 bytes from the random source.
Code code_from_random(std::span<const std::uint8_t, code_length> bytes);
// V3: a recovery code's selector (first 6 symbols) and secret (last 20 symbols).
std::string_view selector_of(const Code &code);
std::string_view secret_of(const Code &code);

} // namespace subathon::core::enrollment
