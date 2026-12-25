// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// #1688 (http-api-streamelements-setup-v1 §5): who entered or replaced the StreamElements token.
#include <cstdint>
#include <optional>
#include <string_view>

namespace subathon::server {
class SqliteWorkSession;
}
namespace subathon::server::program::streamelements_audit {
// Appends the row of one entry to the security audit. Call it inside the unit that stored the
// token, after the put and before the commit. `account` is empty for the server's console. It
// throws when the row cannot be written, so that the unit rolls the token back too.
void record(const SqliteWorkSession &, std::string_view installation,
            std::optional<std::string_view> account, bool replaced, std::int64_t utc_ms);
} // namespace subathon::server::program::streamelements_audit
