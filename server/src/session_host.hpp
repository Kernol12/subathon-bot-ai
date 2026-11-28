// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "session_ingress.hpp"

#include <QObject>
#include <functional>

namespace subathon::server::session_host {
namespace sp = subathon::server::session_policy;
namespace si = subathon::server::session_ingress;
namespace bh = subathon::server::bounded_http;

using Release = std::function<std::optional<si::Handoff>(bh::Request &)>;
using HandoffSink = std::function<void(si::Handoff)>;

// Called on the Qt owner thread. Both producer references must name the same
// producer of this owner lifetime.
std::unique_ptr<sp::Policy>
compose_policy(QObject &lifetime, sp::Owner owner,
               const std::shared_ptr<sp::ReadinessProducer> &owner_producer,
               const std::shared_ptr<sp::ReadinessProducer> &selected);

struct BindingIdentities {
    sp::Identity foundation, abi, grammar;
};
struct Registry {
    std::vector<sp::Identity> foundations, abis, grammars;
};

// On a failed registration, the caller must dispose of the Foundation before
// destroying an installed binding: the cold callbacks still point at it.
bool install_then_register(bh::Foundation &, std::span<const bh::Route>, si::AdmittedRegistry,
                           std::unique_ptr<si::Binding> &, const std::function<bool()> &);

// Called on the Qt policy owner thread. The drained form represents an empty
// affected-channel set.
sp::Pin publish(sp::Policy &, si::Binding *, const sp::Facts &, const BindingIdentities &,
                const Registry &, sp::Identity acknowledgment, bool drained,
                const std::function<void(const sp::Readiness &)> &);

// The owner must release all strong producer references to revoke readiness
// through the policy's weak reference.
void retire(std::shared_ptr<sp::ReadinessProducer> &, si::Binding *);
// The retire callback must perform the binding's synchronous verified release.
void release(bh::Request &, const Release &, const HandoffSink &);
// Called on the Qt policy owner thread. Returns 200 when it dispatches to the
// supplier and 503 when dispatch is unavailable. Route outcomes belong to the caller.
int execute(sp::Policy &, const si::Handoff &, const std::function<void(const si::Handoff &)> &);

} // namespace subathon::server::session_host
