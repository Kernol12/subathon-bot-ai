// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "overlay_grants.hpp"

#ifdef SUBATHON_OVERLAY_READ_PROBE
namespace subathon::server::program::testing {
// Owner thread only, in the opt-in host build. No request bytes or digest.
// A check returning true takes its reply. Otherwise run the real verifier.
struct OverlayProbe {
    std::function<bool(overlay::Projection, overlay::Reply)> check;
    std::function<void()> timer_pending; // after submitting the asynchronous observation
    unsigned observations = 0;           // increment on entry to either observation
    unsigned answers = 0;                // increment on delivery to a live request
};
inline thread_local OverlayProbe overlay_probe;
} // namespace subathon::server::program::testing
#endif
