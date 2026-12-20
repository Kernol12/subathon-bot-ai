// SPDX-License-Identifier: GPL-3.0-or-later
// #1467 phase T: fail-closed stubs for the production Host composition (host.hpp).
#include "host.hpp"

namespace subathon::server::program {

struct Serving::Impl {
    Deployment deployment;
};

Serving::Serving(Deployment d) : impl_(std::make_unique<Impl>(Impl{std::move(d)})) {}
Serving::~Serving() = default;

void Serving::start(const Program::Bound &, std::function<void(Serve, std::string)> done) {
    done(Serve::refused, "unimplemented");
}

void Serving::stop(std::function<void()> drained) { drained(); }

const api_host::Host *Serving::host() const { return nullptr; }

std::optional<api_host::ListenerEndpoints> Serving::endpoints() const { return std::nullopt; }

std::vector<std::string> Serving::advertised() const { return {}; }

} // namespace subathon::server::program
