// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "overlay_grants.hpp"
#include "session_transport.hpp"
#include <subathon/server/api_negotiation.hpp>
#include <subathon/server/bounded_http.hpp>

namespace subathon::server {
namespace api_host {
class Transport;
}
namespace overlay_transport {
struct Route {
    std::string_view target;
    overlay::Projection projection;
    bool label = false; // #1793: with the name of the next milestone
};
inline constexpr std::array routes{
    Route{"/api/v1/overlay/timer", overlay::Projection::timer},
    Route{"/api/v1/overlay/progress", overlay::Projection::progress},
    Route{"/api/v1/overlay/progress-label", overlay::Projection::progress, true}};
using Reply = api_negotiation::Reply;
using Input = std::variant<overlay::Presentation, Reply>;

// IO owner. The provisional result is usable only with a successful ingress guard.
Input prepare(const bounded_http::RequestView &, overlay::Projection, const overlay::Verifier &,
              bool valid_correlation);
Input guarded(Input, const AccountTransportResult &, std::string_view policy_revision);

// Qt owner. Current includes both request lifetime and policy. Done returns false if
// the request has gone away.
using Current = std::function<bool()>;
using Done = std::function<bool(Reply)>;
struct Ports {
    overlay::Verifier &verifier;
    std::function<void(const Route &, overlay::Presentation, Current, Done)> read; // of `routes`
};
bool install(api_host::Transport &, Ports);
} // namespace overlay_transport
namespace program {
class Program;
overlay_transport::Ports overlay_ports(Program &, SqliteReader &, overlay::Verifier &);
} // namespace program
} // namespace subathon::server
