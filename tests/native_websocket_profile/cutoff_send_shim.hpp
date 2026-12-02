// SPDX-License-Identifier: GPL-3.0-or-later
// #1023 cutoff fixture only. See cutoff_send_shim.cpp.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <sys/types.h>

namespace cutoff_shim {
constexpr std::size_t maxScript = 16;
constexpr std::uint64_t holdBound = 1000000; // About a second of retries, below IO_SECONDS.
struct State {
    std::array<long long, maxScript> script{};
    std::size_t length = 0, cursor = 0;
    bool armed = false, hold = false;
    std::uint64_t calls = 0, refusals = 0, hold_refusals = 0;
    std::uint64_t passed = 0; // Bytes the real send accepted since the last arm.
};
// Arm a fresh script and reset all counters. Fixture input errors end the probe.
// hook (if set) runs right after step hookAfter; it may only queue work on the loop.
void arm(const long long *steps, std::size_t length, bool hold, std::size_t hookAfter,
         std::function<void()> hook);
// End hold and any remaining steps; later calls pass through and keep counting.
void release();
State snapshot();
} // namespace cutoff_shim
