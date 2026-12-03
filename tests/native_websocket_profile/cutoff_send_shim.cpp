// SPDX-License-Identifier: GPL-3.0-or-later
// #1023 cutoff fixture only: a scripted short-write seam for the profile's ::send.
// Linked into native_websocket_cutoff_probe with -Wl,--wrap=send, so it rewrites only
// the statically linked first-party profile objects; SDK DSOs and native44 are untouched.
// Unarmed, every call passes straight to the real send. Armed, each call consumes one
// script step: a cap k >= 1 hands at most k bytes to the kernel, -1 refuses with EAGAIN
// and zero bytes; an optional hook runs right after one chosen step. The hook either
// queues work on the IO loop or, for sync_clock (V1023-I1), stores a new time in the
// fixture's manual clock synchronously; it never calls the Profile. After the script,
// "hold" refuses with EAGAIN (bounded, see below) and otherwise calls pass through.
// All calls run on the single IO loop thread.
#include "cutoff_send_shim.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>

extern "C" ssize_t __real_send(int, const void *, size_t, int);

namespace cutoff_shim {
namespace {
State state{};
std::size_t hookAfter = maxScript;
std::function<void()> hook;
} // namespace

void arm(const long long *steps, std::size_t length, bool hold, std::size_t after,
         std::function<void()> afterHook) {
    if (length > maxScript)
        std::_Exit(98);
    state = State{};
    for (std::size_t i = 0; i < length; ++i) {
        if (steps[i] == 0 || steps[i] < -1)
            std::_Exit(98); // Fixture input error: 0 and < -1 are not script steps.
        state.script[i] = steps[i];
    }
    state.length = length;
    state.armed = true;
    state.hold = hold;
    hookAfter = after;
    hook = std::move(afterHook);
}

void afterStep(std::size_t index) {
    if (index == hookAfter && hook) {
        try {
            hook();
        } catch (...) {
            std::_Exit(97); // Fixture allocation failure, never native evidence.
        }
    }
}

void release() {
    state.hold = false;
    state.cursor = state.length;
}

State snapshot() { return state; }
} // namespace cutoff_shim

extern "C" ssize_t __wrap_send(int fd, const void *data, size_t size, int flags) {
    using namespace cutoff_shim;
    if (!state.armed)
        return __real_send(fd, data, size, flags);
    ++state.calls;
    if (state.cursor < state.length) {
        const auto index = state.cursor++;
        const auto step = state.script[index];
        if (step < 0) {
            ++state.refusals;
            afterStep(index);
            errno = EAGAIN;
            return -1;
        }
        const auto result = __real_send(fd, data, std::min<size_t>(size, static_cast<size_t>(step)),
                                        flags);
        const auto error = errno;
        if (result > 0)
            state.passed += static_cast<std::uint64_t>(result);
        afterStep(index);
        errno = error;
        return result;
    } else if (state.hold) {
        // The hold's busy loop (advisor 1023.11 Q3; used by E18, E12 and C5-try_send):
        // level-triggered writability retries here. Exceeding the bound ends the probe,
        // which fails the row explicitly.
        if (++state.hold_refusals > holdBound)
            std::_Exit(96);
        errno = EAGAIN;
        return -1;
    }
    const auto result = __real_send(fd, data, size, flags);
    if (result > 0)
        state.passed += static_cast<std::uint64_t>(result);
    return result;
}
