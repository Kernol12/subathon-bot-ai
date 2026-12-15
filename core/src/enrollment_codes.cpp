// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245) tests commit: declarations only. Each function answers an empty value until
// the code commit implements identity-enrollment-v1.md §4.
#include <subathon/core/enrollment_codes.hpp>

namespace subathon::core::enrollment {
std::optional<Code> fold_code(std::string_view) { return std::nullopt; }
Code code_from_random(std::span<const std::uint8_t, code_length>) { return {}; }
std::string_view selector_of(const Code &) { return {}; }
std::string_view secret_of(const Code &) { return {}; }
} // namespace subathon::core::enrollment
