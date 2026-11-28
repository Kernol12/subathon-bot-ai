// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// PRIVATE first-party seam between the Foundation adapter and the SESSION-010 S3
// ingress binding (contract r2 ordering steps 1 and 4). Never installed or exported.
#include <subathon/server/bounded_http.hpp>

namespace subathon::server::bounded_http::ingress {
// IO0, synchronous, noexcept, allocation-free. `slot` is the peer record index
// (0..slots()-1): one ordinary HTTP request scope at a time per slot.
struct Fence {
    void *owner;
    // Once per ordinary HTTP sequence, at Core::request_started: the first positive
    // read, or before_parse for a buffered successor.
    void (*start)(void *, U64 slot, U64 connection, U64 sequence) noexcept;
    // The slot's ordinary peer was removed; no later request uses its scope.
    void (*retired)(void *, U64 slot) noexcept;
};
// Creator thread: the configured peer-record count (immutable after create).
U64 slots(Foundation &) noexcept;
// Creator thread, cold, before listener registration, at most one owner. A null
// owner removes a cold installation (used to unwind a failed composition).
Result<Done> install_fence(Foundation &, Fence) noexcept;

// IO0: retires the raw request (Request::release_raw) and reports the synchronous
// cleanup disposition of that same live peer/sequence. `clean` is false after a
// failed wipe, cancel, stop, disconnect or any other terminal end before drain.
// A stale handle (its slot's incarnation moved on) reports {0,0,false}.
struct Disposition {
    U64 connection{}, sequence{};
    bool clean{};
};
Disposition retire(Request &) noexcept;
} // namespace subathon::server::bounded_http::ingress
