// SPDX-License-Identifier: GPL-3.0-or-later
// SESSION-016 (#730) tests PR2a, R14 and V730P1-5: API Host::start() on a given store, in its own
// translation unit so support/api_host_fixture.hpp stays apart from the storage_021 fixture.
#include "../support/api_host_fixture.hpp"

namespace session_016 {
// Starts the API host on `path` with `limits` (the caller's recognizing profile; the rig's
// pending_batches is kept so the host's options stay valid) and requires the refused activation of
// api_host.cpp:1053-1070: the v10 inspection completes with unavailable, then
// operation_refused/unavailable, with no activation. Throws std::exception otherwise.
void require_api_host_refuses(const QString &path, const subathon::server::StorageLimits &limits) {
    using namespace api_host_fixture;
    using K = hooks::EventKind;
    Rig r("fresh", [&](auto &o) {
        const auto pending = o.writer_limits.pending_batches;
        o.store_path = path.toStdString();
        o.writer_limits = limits;
        o.writer_limits.pending_batches = std::max(limits.pending_batches, pending);
    });
    r.start(false);
    r.refused_activation();
    const auto inspection = r.log->matching(K::inspection_completed);
    const auto refused = r.log->matching(K::operation_refused);
    require(inspection.size() == 1 && inspection.front().refusal == host::Failure::unavailable &&
                refused.size() == 1 && refused.front().refusal == host::Failure::unavailable &&
                r.log->count(K::activated) == 0 && !r.instance->inspect().storage_active,
            "R14: Host::start() refuses with operation_refused/unavailable, no activation");
    r.stop();
}
} // namespace session_016
