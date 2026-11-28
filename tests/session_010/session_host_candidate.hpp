// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "session_ingress_candidate.hpp"

#include <QObject>
#include <functional>

namespace session_host_candidate {
namespace sp = subathon::server::session_policy;
namespace si = subathon::server::session_ingress_candidate;
namespace bh = subathon::server::bounded_http;

using Release = std::function<std::optional<si::Handoff>(bh::Request &)>;
using HandoffSink = std::function<void(si::Handoff)>;

// Test-stage seam. Existing S2/S3 components stay live so their independent
// controls run. The Host pairing, identity and currentness gates are absent.
inline std::unique_ptr<sp::Policy>
compose_policy(QObject &, sp::Owner owner, const std::shared_ptr<sp::ReadinessProducer> &,
               const std::shared_ptr<sp::ReadinessProducer> &selected) {
    return sp::Policy::construct(owner, {4, 4, 3}, selected);
}

struct BindingIdentities {
    sp::Identity foundation, abi, grammar;
};
struct Registry {
    std::vector<sp::Identity> foundations, abis, grammars;
};

inline bool install_then_register(bh::Foundation &foundation, std::span<const bh::Route> routes,
                                  si::AdmittedRegistry registry,
                                  std::unique_ptr<si::Binding> &binding,
                                  const std::function<bool()> &register_listeners) {
    binding = si::Binding::install(foundation, routes, std::move(registry));
    return register_listeners() && binding != nullptr;
}

inline sp::Pin publish(sp::Policy &policy, si::Binding *binding, const sp::Facts &facts,
                       const BindingIdentities &, const Registry &, sp::Identity acknowledgment,
                       bool drained,
                       const std::function<void(const sp::Readiness &)> &acknowledge) {
    if (binding)
        binding->suspend();
    const auto attempt = policy.suspend();
    if (!attempt)
        return {};
    const auto pending =
        drained ? policy.validate_exact(*attempt, facts, {{}}) : policy.validate(*attempt, facts);
    if (!pending)
        return {};
    const sp::Readiness ready{*pending,       acknowledgment,      facts.profile,
                              facts.listener, facts.configuration, facts.address};
    acknowledge(ready);
    auto pin = policy.publish(*attempt, ready,
                              drained ? std::optional(sp::Drain{*pending, {}}) : std::nullopt);
    if (binding)
        binding->publish(pin);
    return pin;
}

inline void retire(std::shared_ptr<sp::ReadinessProducer> &producer, si::Binding *) {
    producer.reset();
}

inline void release(bh::Request &request, const Release &retire, const HandoffSink &queue) {
    if (auto handoff = retire(request))
        queue(std::move(*handoff));
}

inline int execute(sp::Policy &, const si::Handoff &handoff,
                   const std::function<void(const si::Handoff &)> &supplier) {
    supplier(handoff);
    return 200;
}
} // namespace session_host_candidate
