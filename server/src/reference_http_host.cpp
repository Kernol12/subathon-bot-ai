// SPDX-License-Identifier: GPL-3.0-or-later
// #560 phase T stub (fail closed): the snapshot read unit and the protected_route dispatcher.
// Phase C moves SnapshotRead::make_work next to the reference intake helpers and implements the
// dispatcher; until then no unit is made and every command ends with an empty reply.
#include <subathon/server/reference_http_host.hpp>

namespace subathon::server::reference_http {

SnapshotRead::SnapshotRead(ReferenceConfigurationSource &configuration,
                           session_clock::HostClock &clock, ReferenceRuntimeLimits limits)
    : configuration_(configuration), clock_(clock), limits_(limits) {}

ReferencePreparedWork SnapshotRead::make_work(const SessionLookupRequest &,
                                              std::function<void(SnapshotReadCompletion)>) const {
    return {};
}

Dispatcher::Dispatcher(bool timer_enabled, std::uint32_t route)
    : timer_enabled_(timer_enabled), route_(route) {}

void Dispatcher::bind(const SnapshotRead &read) noexcept { read_ = &read; }

api_host::OwnedReply Dispatcher::diagnostic(api_host::CommandView) { return {}; }

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView) {
    (void)handle.finish(api_host::OwnedReply{});
}

} // namespace subathon::server::reference_http
