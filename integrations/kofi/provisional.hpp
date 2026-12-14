// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "webhook.hpp"

namespace subathon::integrations::kofi {
// Offline only. K3 is unverified, third-party, not confirmed by Ko-fi.
// https://apis.io/asyncapis/ko-fi/ko-fi-asyncapi/ read 2026-12-14, verification.md.
// Borrow the exact scope's configured bytes until verification returns.
// Empty means unavailable. Never derive the lookup scope from the body.
using ExpectedToken = std::function<QByteArrayView(const intake::Scope &)>;
[[nodiscard]] Verify provisional_verifier(ExpectedToken);
} // namespace subathon::integrations::kofi
