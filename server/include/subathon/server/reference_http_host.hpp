// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// API-010 (#560): the Host-bound part of the reference HTTP profile. The typed snapshot read
// (advisor 560.2 Q2 C) and the production dispatcher of RouteId::protected_route commands for
// the reference GET. A test or product composition builds the Host with the Dispatcher, then
// the HostClock and the SnapshotRead, then binds them before Host::start.
#include <functional>
#include <string>
#include <subathon/server/api_host.hpp>
#include <subathon/server/protected_route.hpp>
#include <subathon/server/reference_http.hpp>
#include <subathon/server/session_clock.hpp>

namespace subathon::server::reference_http {

// The GET's one writer unit: in one transaction, resolve the session (require_fresh=false),
// check current `timer.snapshot.read` on slot `timer` bound to `timer_ref`, then read the
// coherent committed head, SAS1 and admitted configuration (the API-011 snapshot unit's checks,
// with a typed refusal). `timer_ref` is the installation's trusted timer binding from the
// composition (in the product, the server file's `timer.timer_ref`); it has no default, and a
// head configuration for another timer answers 503. The session clock is the HostClock bound to
// the running unit. Qt owner only.
class SnapshotRead final {
  public:
    SnapshotRead(ReferenceConfigurationSource &, session_clock::HostClock &, std::string timer_ref,
                 ReferenceRuntimeLimits = {});
    [[nodiscard]] ReferencePreparedWork
    make_work(const SessionLookupRequest &, std::function<void(SnapshotReadCompletion)>) const;

  private:
    ReferenceConfigurationSource &configuration_;
    session_clock::HostClock &clock_;
    std::string timer_ref_;
    ReferenceRuntimeLimits limits_;
    std::shared_ptr<std::atomic<std::uint64_t>> pending_ =
        std::make_shared<std::atomic<std::uint64_t>>(0);
};

// The production dispatcher for the composed reference GET (command route index `route`).
// execute accepts only protected_route commands whose input decodes to that route: with the
// timer capability enabled it forwards one SnapshotRead unit and finishes with snapshot_reply;
// disabled, it answers 503 after access without a unit (RH §2). Anything else ends without
// reply. Diagnostics answer an empty reply. Until bind, every GET answers 503.
class Dispatcher final : public api_host::CommandDispatcher {
  public:
    explicit Dispatcher(bool timer_enabled, std::uint32_t route = 0);
    // Once, on the Qt owner, before Host::start. The read must outlive the Host.
    void bind(const SnapshotRead &) noexcept;
    api_host::OwnedReply diagnostic(api_host::CommandView) override;
    void execute(api_host::CommandHandle, api_host::CommandView) override;

  private:
    bool timer_enabled_;
    std::uint32_t route_;
    const SnapshotRead *read_ = nullptr;
};

} // namespace subathon::server::reference_http
