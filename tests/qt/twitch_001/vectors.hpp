// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Records contract "Vectors" (r11): the hex literals as written, and the same records as
// builder fields. The control row checks that both agree.
#include "fixture.hpp"

namespace twitch_test {
inline const char *const v1_hex = "54574101 01 01 0005 6369642d41 0005 7365632d31";
inline const char *const v3_hex =
    "54574101 03 02 01 00 0000000000000003 0000 0000 0000 0000 0000 0000000000000000 0000";
inline const char *const v4_hex = "54574101 03 01 02 00 0000000000000001 0005 6369642d41 0005 "
                                  "752d313030 0006 636173746572 0004 61742d31 "
                                  "0004 72742d31 000001a200380100 0001 0009 636861743a72656164";
inline const char *const v11_hex =
    "54574101 03 01 03 03 0000000000000002 0005 6369642d41 0005 752d313030 0006 "
    "636173746572 0000 0000 0000000000000000 0000";

// Fields in layout order: role, state, reason, generation, client_id, user_id, login,
// access, refresh, expires, scopes.
inline GrantFields v3_fields() { return {2, 1, 0, 3, "", "", "", "", "", 0, {}}; }
inline GrantFields v4_fields() {
    return {1, 2, 0, 1, "cid-A", "u-100", "caster", "at-1", "rt-1", 1795300000000, {"chat:read"}};
}
// V11: the canonical rewrite of V10 (state 03, reason 03, generation 2, identities kept).
inline GrantFields v11_fields() { return {1, 3, 3, 2, "cid-A", "u-100", "caster", "", "", 0, {}}; }
} // namespace twitch_test
