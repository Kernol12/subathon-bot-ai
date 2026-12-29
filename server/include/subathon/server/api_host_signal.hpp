// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <subathon/server/api_host.hpp>
namespace subathon::server::api_host {
// Install on Qt main BEFORE framework threads; handler only records/wakes.
class StopSignalBridge final {
  public:
    explicit StopSignalBridge(Host &);
    ~StopSignalBridge();
    Result<StartAccepted> install();
    // Whether SIGINT or SIGTERM has arrived since the last install(), also after the bridge has
    // gone. An internal stop of the Host does not count (#1877).
    static bool signalled() noexcept;
    // For a process that replaces itself: the destructor leaves both handlers in place. They then
    // only note a signal for signalled(), so none is lost until the process sets its own (#1877).
    void keep_handlers() noexcept;
    StopSignalBridge(const StopSignalBridge &) = delete;
    StopSignalBridge &operator=(const StopSignalBridge &) = delete;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace subathon::server::api_host
