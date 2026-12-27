// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "program.hpp"
#include "rate_sync.hpp"
#include <subathon/server/twitch_authorization.hpp>

namespace subathon::server::program {
struct RatePorts {
    // An independent UTC time and elapsed time, each absent when it is not known.
    std::function<rate_sync::Clock()> clock;
    std::function<std::unique_ptr<twitch::HttpPort>()> http; // Asked once, by ready().
    std::function<std::string()> ref; // A fresh reference for each change, 1-248 bytes.
};
RatePorts production_rate_ports(const Program &);

using RateExchange = std::variant<twitch::HttpResponse, twitch::TransportFailure>;
// What an exchange proves to the rate service.
rate_sync::Completion rate_completion(RateExchange, rate_sync::Clock receipt);

// The automatic exchange rates (#1815, #402 part 2a): the clocks, the one wake and the one HTTPS
// exchange at a time for rate_sync::Service. All of it runs on the Qt thread, except the exchange,
// which has a thread of its own.
//
// Restore on ready before admission. Shut admission before draining. Keep authority for the final
// settlement. Never send after an uncertain save. Every complete reply counts as sent and keeps its
// status, ordered headers and received body size excluding chunk framing, but if any
// Content-Encoding value differs from identity ignoring case, leave decoded_body empty and never
// log the encoded bytes.
//
// Only the server itself asks here. Choosing, asking by hand and viewing are denied until a route
// names its signed-in owner (#402 part 5a).
class RateRunner final : public QObject {
  public:
    using Drain = std::function<void(std::function<void()>)>;
    // The longest time between two looks at the clocks, which finds a changed or returned clock.
    static constexpr std::int64_t observe_ms = 60'000;

    // No traffic and no SQL. The writer and the scheduler outlive the runner.
    RateRunner(const std::string &installation, SqliteWriter &, detail::LiveScheduler &, RatePorts);
    ~RateRunner() override;
    // Once, when the server is ready. Without a stored choice nothing is ever sent.
    void ready();
    // The first sign of a stop: no further request and no further repeat. It may repeat.
    void stop();
    // `next`, but only after an open exchange has ended and its answer had one try to be saved.
    // Without a runner or an exchange at once.
    static Drain drain(const std::unique_ptr<RateRunner> &, Drain next);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace subathon::server::program
