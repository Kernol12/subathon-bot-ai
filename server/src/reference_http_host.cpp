// SPDX-License-Identifier: GPL-3.0-or-later
// API-010 (#560): the typed snapshot read (its unit is make_snapshot_read in
// reference_intake.cpp) and the production dispatcher of the reference GET's
// RouteId::protected_route commands.
#include <subathon/server/reference_http_host.hpp>

#include "public_reply.hpp"

namespace subathon::server::reference_http {
namespace {

api_host::OwnedReply owned(const api_negotiation::Reply &reply) {
    return {protected_route::encode_reply(reply)};
}
// Finishes with `reply`, or without a reply for none or the allocation-failure status 0.
void finish(api_host::CommandHandle &handle, const std::optional<api_negotiation::Reply> &reply) {
    if (reply && reply->status != 0)
        (void)handle.finish(owned(*reply));
    else
        (void)handle.finish();
}

} // namespace

SnapshotRead::SnapshotRead(ReferenceConfigurationSource &configuration,
                           session_clock::HostClock &clock, std::string timer_ref,
                           ReferenceRuntimeLimits limits)
    : configuration_(configuration), clock_(clock), timer_ref_(std::move(timer_ref)),
      limits_(limits) {}

ReferencePreparedWork
SnapshotRead::make_work(const SessionLookupRequest &lookup,
                        std::function<void(SnapshotReadCompletion)> callback) const {
    return make_snapshot_read(
        configuration_, timer_ref_,
        [&clock = clock_](const SqliteWorkContext &context) { return clock.bind(context); },
        limits_, pending_, lookup, std::move(callback));
}

Dispatcher::Dispatcher(bool timer_enabled, std::uint32_t route)
    : timer_enabled_(timer_enabled), route_(route) {}

void Dispatcher::bind(const SnapshotRead &read) noexcept { read_ = &read; }

api_host::OwnedReply Dispatcher::diagnostic(api_host::CommandView) { return {}; }

void Dispatcher::execute(api_host::CommandHandle handle, api_host::CommandView view) {
    std::optional<api_negotiation::Reply> unavailable;
    std::shared_ptr<api_host::CommandHandle> shared;
    try {
        const auto command = view.route == api_host::RouteId::protected_route
                                 ? protected_route::decode_command(view.bytes)
                                 : std::nullopt;
        if (!command || command->route != route_)
            return (void)handle.finish(); // not this route's command: no reply
        unavailable = public_reply::failure(503, "unavailable");
        // RH §2: a disabled capability prevents disclosure, 503 after access and no unit.
        if (!timer_enabled_ || !read_)
            return finish(handle, unavailable);
        shared = std::make_shared<api_host::CommandHandle>(std::move(handle));
        auto work = read_->make_work(command->lookup, [shared](SnapshotReadCompletion c) {
            finish(*shared, snapshot_reply(c));
        });
        // A refused forward ends the command; the Host then replies or closes (api_host.hpp).
        (void)shared->forward(std::move(work.body), std::move(work.completion));
    } catch (...) {
        // The unit could not be prepared (reservation, limits or allocation): 503, or no reply
        // when even that reply could not be built.
        finish(shared ? *shared : handle, unavailable);
    }
}

} // namespace subathon::server::reference_http
