// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "host.hpp"
#include <variant>

namespace subathon::server::program {

// #1497. Without --deployment the Host stays on ephemeral loopback with network AUTH off.
// Otherwise the service supplies one private, immutable snapshot for the admitted edge
// lifetime. The operator owns identity assignment, launch gating and peer isolation.
struct Launch {
    QStringList arguments; // Program and provider consoles receive the same remaining pairs
    std::string installation;
    Deployment deployment;

    bool matches(const std::optional<api_host::ListenerEndpoints> &observed) const;
};

// Before Program::start. A refusal is the sole diagnostic, with no input echoed.
std::variant<Launch, const char *> split_launch(const QStringList &arguments);
// After the store acknowledges the installation and before Host activation.
std::optional<Deployment> bind_deployment(const Program::Bound &bound, const Launch &launch);

} // namespace subathon::server::program
