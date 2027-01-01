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
// Owner requests use the current signed-in owner. Automatic work keeps its own authority.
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
    // One request of a signed-in owner (#1927), answered before the call returns. `allowed` reads
    // the current right each time. Unavailable before ready and after a stop or an uncertain save.
    struct Owner {
        std::string account;
        std::function<bool()> allowed;
    };
    std::variant<rate_sync::View, rate_sync::Cause> view(const Owner &);
    // `saved`: the store has a step of this change. `cut`: it refused a later one.
    struct Change {
        rate_sync::Reply reply;
        bool saved{}, cut{};
    };
    // The first choice has the defaults. A later one keeps the settings in force.
    Change choose(const Owner &, const std::string &key, std::uint64_t expected);
    Change refresh(const Owner &, const std::string &key, std::uint64_t expected);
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
