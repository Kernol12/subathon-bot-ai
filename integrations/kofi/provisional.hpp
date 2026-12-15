// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "webhook.hpp"

namespace subathon::integrations::kofi {
// Offline only. K3, https://ko-fi.com/manage/webhooks (owner-redacted text, 15 Dec 2026).
// Ko-fi sends a plaintext token on every request. The local check is exact.
// Borrow the exact scope's configured bytes until verification returns.
// Empty means unavailable. Never derive the lookup scope from the body.
using ExpectedToken = std::function<QByteArrayView(const intake::Scope &)>;
[[nodiscard]] Verify provisional_verifier(ExpectedToken);
} // namespace subathon::integrations::kofi
