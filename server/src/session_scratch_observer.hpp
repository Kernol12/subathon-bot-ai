// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// PRIVATE first-party test seam (#1127, HC40 C:630; advisor 1127.2 Q4 = A). Never installed or
// exported. It observes the real supplier's transport scratch in prepare_account_session: the
// ONE 32-byte raw token and ONE 60-byte framed buffer (C:482 "Synchronous transport
// preparation"). #1127's own declaration: no existing declaration changes and the E2 erasure
// observer gets no new Region. Uninstalled, production behaviour is unchanged.
#include <cstddef>
#include <cstdint>
#include <span>

namespace subathon::server::session_scratch::testing {
enum class Buffer : std::uint8_t { raw_token, framed }; // 32 and 60 bytes
enum class Phase : std::uint8_t { before_wipe, after_wipe };
struct ScratchObserver {
    void *owner;
    // The calling thread, synchronous borrow only, once per buffer and phase when the scratch
    // unwinds (every return or exception). No payload or pointer retention; it must not install
    // or remove an observer (the installation lock is held).
    void (*visit)(void *, Buffer, Phase, std::span<const std::byte>) noexcept;
};
// Process-wide, at most one. A null owner or visit removes the installed observer. false: one
// is already installed (nothing changes).
bool install_scratch_observer(ScratchObserver) noexcept;
} // namespace subathon::server::session_scratch::testing
