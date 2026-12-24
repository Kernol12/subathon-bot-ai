// SPDX-License-Identifier: GPL-3.0-or-later
#include "session_host.hpp"

#include <QThread>
#include <algorithm>
#include <ranges>

namespace subathon::server::session_host {
namespace {
bool admitted(std::span<const sp::Identity> entries, sp::Identity installed,
              sp::Identity requested) {
    return installed != 0 && requested == installed && std::ranges::count(entries, installed) == 1;
}
} // namespace

std::unique_ptr<sp::Policy>
compose_policy(QObject &lifetime, sp::Owner owner,
               const std::shared_ptr<sp::ReadinessProducer> &owner_producer,
               const std::shared_ptr<sp::ReadinessProducer> &selected) {
    if (QThread::currentThread() != lifetime.thread() || !owner_producer ||
        owner_producer != selected || owner_producer.owner_before(selected) ||
        selected.owner_before(owner_producer))
        return {};
    // Route entries: the binding's facts list the host's whole route table (#264: the four
    // internal routes, the public and the protected routes), so the budget is the foundation's
    // fixed route table of 128 (bounded-http-foundation §4 metadata row).
    return sp::Policy::construct(owner, {128, 4, 3}, owner_producer);
}

bool install_then_register(bh::Foundation &foundation, std::span<const bh::Route> routes,
                           si::AdmittedRegistry registry, std::unique_ptr<si::Binding> &binding,
                           const std::function<bool()> &register_listeners) {
    if (binding || !register_listeners)
        return false;
    binding = si::Binding::install(foundation, routes, std::move(registry));
    return binding && register_listeners();
}

sp::Pin publish(sp::Policy &policy, si::Binding *binding, const sp::Facts &facts,
                const BindingIdentities &installed, const Registry &registry,
                sp::Identity acknowledgment, bool drained,
                const std::function<void(const sp::Readiness &)> &acknowledge) {
    if (binding)
        binding->suspend();
    const auto attempt = policy.suspend();
    if (!attempt)
        return {};
    if (!acknowledge || !admitted(registry.foundations, installed.foundation, facts.foundation) ||
        !admitted(registry.abis, installed.abi, facts.native_abi) ||
        !admitted(registry.grammars, installed.grammar, facts.forwarding_grammar)) {
        policy.abandon(*attempt);
        return {};
    }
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

void retire(std::shared_ptr<sp::ReadinessProducer> &producer, si::Binding *binding) {
    if (binding)
        binding->suspend();
    producer.reset();
}

void release(bh::Request &request, const Release &retire, const HandoffSink &queue) {
    if (auto handoff = retire(request))
        queue(std::move(*handoff));
}

int execute(sp::Policy &policy, const si::Handoff &handoff,
            const std::function<void(const si::Handoff &)> &supplier) {
    if (!supplier || !policy.is_current(handoff.provenance.pin))
        return 503;
    supplier(handoff);
    return 200;
}
} // namespace subathon::server::session_host
