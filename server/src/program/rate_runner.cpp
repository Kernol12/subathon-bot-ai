// SPDX-License-Identifier: GPL-3.0-or-later
#include "rate_runner.hpp"

namespace subathon::server::program {
// Not implemented yet (#1815): nothing is asked for.
struct RateRunner::Impl {};

RatePorts production_rate_ports(const Program &) { return {}; }
rate_sync::Completion rate_completion(RateExchange, rate_sync::Clock) { return {}; }

RateRunner::RateRunner(const std::string &, SqliteWriter &, detail::LiveScheduler &, RatePorts) {}
RateRunner::~RateRunner() = default;
void RateRunner::ready() {}
void RateRunner::stop() {}
RateRunner::Drain RateRunner::drain(const std::unique_ptr<RateRunner> &, Drain next) {
    return next;
}
} // namespace subathon::server::program
