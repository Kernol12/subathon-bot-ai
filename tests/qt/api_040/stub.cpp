// SPDX-License-Identifier: GPL-3.0-or-later
// API-040 tests stage only: inert definitions of the Correction 1 declarations,
// compiled into this test target and never into subathon_api_host. Each operation
// reports success and changes nothing, so every row reaches its own oracle and
// fails there (intended red), not at a link error or an abort. The implementation
// stage deletes this file.
#include <subathon/server/api_host.hpp>
#include <subathon/server/testing/api_host_observers.hpp>

namespace subathon::server::api_host {
struct ConnectionRef::Impl {};
ConnectionRef::ConnectionRef(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}
ConnectionRef::ConnectionRef(const ConnectionRef &) = default;
ConnectionRef &ConnectionRef::operator=(const ConnectionRef &) = default;
ConnectionRef::~ConnectionRef() = default;
Result<Admitted> ConnectionRef::push(OwnedReply) { return Admitted{}; }
Result<Admitted> ConnectionRef::fence(std::optional<CloseFrame>, std::optional<std::uint64_t>,
                                      std::optional<std::span<const std::byte>>) {
    return Admitted{};
}
Result<Admitted> ConnectionRef::arm_wake(std::uint64_t) { return Admitted{}; }
std::optional<ConnectionRef> CommandHandle::connection() const { return ConnectionRef(nullptr); }
Result<Admitted> Ingress::mark_ordered(const PeerLease &, OrderedWake) { return Admitted{}; }
void Ingress::transport_closed(const PeerLease &) noexcept {}
Result<OrderedStep> Ingress::ordered_step(const PeerLease &, NativeAdmission &) {
    return OrderedStep{};
}
Result<WriteGate> Ingress::write_gate(const PeerLease &, const NativeWriteState &) {
    return WriteGate{};
}
Result<Connected> testing::HostAccess::refuse_next_diagnostic_reserve(Host &) {
    return Connected{};
}
} // namespace subathon::server::api_host
