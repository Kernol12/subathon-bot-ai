// SPDX-License-Identifier: GPL-3.0-or-later
#include "rate_sync.hpp"
#include "frankfurter_ecb.hpp"

namespace subathon::server::rate_sync {
struct Service::Impl {
    QByteArray installation;
    Ports ports;
};

Service::Service(QByteArray installation, Ports ports)
    : impl_(std::make_unique<Impl>(std::move(installation), std::move(ports))) {}
Service::~Service() = default;

// Nothing is implemented yet, and each answer says so.
Reply Service::choose(const Command &, const Settings &, const SettingsLog &) { return {}; }
Reply Service::request_day(const Command &, Day) { return {}; }
std::variant<View, Cause> Service::view(const Ref &) { return Cause::feature_not_implemented; }
Reply Service::restore() { return {}; }
Reply Service::wake() { return {}; }
Reply Service::settle(const Ticket &, const Completion &) { return {}; }
Reply Service::resolve() { return {}; }
} // namespace subathon::server::rate_sync
