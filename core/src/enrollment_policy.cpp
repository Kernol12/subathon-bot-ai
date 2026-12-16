// SPDX-License-Identifier: GPL-3.0-or-later
// ACCESS-001 (#245): identity-enrollment-v1.md §5. Fail-closed stub for the recorded red.
#include <subathon/core/enrollment_policy.hpp>

namespace subathon::core::enrollment {
std::optional<std::string> username_key(std::string_view) { return std::nullopt; }
bool password_acceptable(std::span<const std::byte>) { return false; }
} // namespace subathon::core::enrollment
